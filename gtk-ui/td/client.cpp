#include "td/client.hpp"
#include "debug_perf.hpp"
#include "media/worker_thread.hpp"
#include "scroll_helpers.hpp"
#include "td/request_errors.hpp"

#include <td/telegram/Client.h>

#include <glib.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <optional>
#include <tuple>

namespace Contrail::Td {
namespace {

// Long enough not to matter: the thread leaves receive() as soon as anything arrives.
constexpr auto kReceiveTimeout = 3600.;
// One pass over the queue gives the main loop back after this long, so that a burst of updates can't hold up drawing.
constexpr auto kDispatchMicroseconds = gint64(4000);
constexpr auto kInteractiveDispatchMicroseconds = gint64(2500);
constexpr auto kCoalesceLookahead = 16;
// For the transport's own requests. TDLib ignores a request with id 0, and the Client's ids count up from 1.
constexpr auto kInternalRequest = ~std::uint64_t(0);
// How long the main thread waits for TDLib to close a client. TDLib keeps its databases safe if the program ends
// before that; a hang here would leave the program running without a window.
constexpr auto kCloseTimeout = std::chrono::seconds(15);

using UpdateKey = std::tuple<int, std::int64_t, std::int64_t>;

std::optional<UpdateKey> ReplaceableUpdate(const ObjectPtr &object) {
  const auto type = object->get_id();
  switch (type) {
    case api::updateFile::ID:
      return UpdateKey(type, static_cast<const api::updateFile &>(*object).file_->id_, 0);
    case api::updateUserStatus::ID:
      return UpdateKey(type, static_cast<const api::updateUserStatus &>(*object).user_id_, 0);
    case api::updateMessageInteractionInfo::ID: {
      const auto &info = static_cast<const api::updateMessageInteractionInfo &>(*object);
      return UpdateKey(type, info.chat_id_, info.message_id_);
    }
    default: return std::nullopt;
  }
}

class TdTransport final : public Transport {
 public:
  ~TdTransport() override {
    // The thread leaves on authorizationStateClosed; a close sent here wakes it if nothing closed the client yet.
    _manager->send(_client, kInternalRequest, api::make_object<api::close>());
    // A thread that doesn't get there in time is left to end by itself: it owns the manager and the queue.
    _thread.release(kCloseTimeout, "TDLib's thread");
    auto lock = std::lock_guard(_shared->mutex);
    _shared->sink = nullptr;
    _shared->queue.clear();
  }

  void start(Sink sink) override {
    _shared->sink = std::move(sink);
    _client = _manager->create_client_id();
    // A client only starts working after its first request.
    _manager->send(_client, kInternalRequest, api::make_object<api::getOption>("version"));
    _thread = WorkerThread([manager = _manager, shared = _shared] { Receive(*manager, shared); });
  }

  void send(std::uint64_t id, FunctionPtr function) override { _manager->send(_client, id, std::move(function)); }

 private:
  struct Item {
    std::uint64_t id = 0;
    ObjectPtr object;
  };
  // Outlives the transport while an idle callback is queued.
  struct Shared {
    std::mutex mutex;
    std::deque<Item> queue;
    bool scheduled = false;
    Sink sink;
  };

  // On the thread. It uses only what it owns, so it may outlive the transport (see the destructor).
  static void Receive(td::ClientManager &manager, const std::shared_ptr<Shared> &shared) {
    while (true) {
      auto response = manager.receive(kReceiveTimeout);
      if (!response.object) continue;
      const auto closed = response.object->get_id() == api::updateAuthorizationState::ID
          && static_cast<api::updateAuthorizationState &>(*response.object).authorization_state_->get_id()
              == api::authorizationStateClosed::ID;
      Post(shared, response.request_id, std::move(response.object));
      if (closed) return;
    }
  }

  static void Post(const std::shared_ptr<Shared> &shared, std::uint64_t id, ObjectPtr object) {
    auto lock = std::lock_guard(shared->mutex);
    // The transport is gone and this thread was left behind: nobody takes what it receives any more.
    if (!shared->sink) return;
    shared->queue.push_back({id, std::move(object)});
    if (shared->scheduled) return;
    shared->scheduled = true;
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, &Dispatch, new std::shared_ptr<Shared>(shared),
                    [](gpointer data) { delete static_cast<std::shared_ptr<Shared> *>(data); });
  }

  static void Coalesce(Item &item, std::deque<Item> &queue) {
    if (item.id) return;
    const auto key = ReplaceableUpdate(item.object);
    if (!key) return;
    // A reply, lifecycle update or change to message order is a barrier. Never move a state
    // update across it, and keep the first position for each key in a run of state updates.
    auto i = queue.begin();
    for (auto checked = 0; checked < kCoalesceLookahead && i != queue.end(); ++checked) {
      if (i->id) break;
      const auto next = ReplaceableUpdate(i->object);
      if (!next) break;
      if (next == key) {
        item.object = std::move(i->object);
        i = queue.erase(i);
      } else {
        ++i;
      }
    }
  }

  static gboolean Dispatch(gpointer data) {
    const auto shared = *static_cast<std::shared_ptr<Shared> *>(data);
    const auto start = g_get_monotonic_time();
    const auto interactive = !activeTouches.empty() || ListMoving();
    const auto deadline = start + (interactive ? kInteractiveDispatchMicroseconds : kDispatchMicroseconds);
    const auto debug = DebugPerfEnabled();
    unsigned items = 0;
    auto result = G_SOURCE_REMOVE;
    while (true) {
      auto item = Item();
      auto sink = Sink();
      {
        auto lock = std::lock_guard(shared->mutex);
        if (shared->queue.empty() || !shared->sink) {
          shared->scheduled = false;
          break;
        }
        item = std::move(shared->queue.front());
        shared->queue.pop_front();
        Coalesce(item, shared->queue);
        sink = shared->sink;
      }
      sink(item.id, std::move(item.object));
      if (debug) ++items;
      if (g_get_monotonic_time() >= deadline) {
        result = G_SOURCE_CONTINUE;
        break;
      }
    }
    if (debug && items) RecordDebugWork("Dispatch", start, items);
    return result;
  }

  std::shared_ptr<td::ClientManager> _manager = std::make_shared<td::ClientManager>();
  td::ClientManager::ClientId _client = 0;
  std::shared_ptr<Shared> _shared = std::make_shared<Shared>();
  WorkerThread _thread;
};

}  // namespace

std::unique_ptr<Transport> MakeTdTransport() {
  return std::make_unique<TdTransport>();
}

Client::Client(std::unique_ptr<Transport> transport) : _transport(std::move(transport)) {
  _transport->start([this](std::uint64_t id, ObjectPtr object) { received(id, std::move(object)); });
}

void Client::send(FunctionPtr function, Handler handler, const Lifetime &lifetime) {
  const auto id = _nextId++;
  _pending.emplace(id, Pending{std::move(handler), lifetime.token(), true});
  _transport->send(id, std::move(function));
}

void Client::send(FunctionPtr function, Handler handler) {
  const auto id = _nextId++;
  if (handler) _pending.emplace(id, Pending{std::move(handler), {}, false});
  _transport->send(id, std::move(function));
}

void Client::subscribe(UpdateHandler handler, const Lifetime &lifetime) {
  _subscribers.push_back({std::move(handler), lifetime.token()});
}

void Client::reportError(api::error &error) {
  if (_errorHandler) _errorHandler(error);
  else g_warning("TDLib error %d: %s", int(error.code_), LoggedErrorText(error.message_).c_str());
}

void Client::received(std::uint64_t id, ObjectPtr object) {
  if (id) {
    const auto it = _pending.find(id);
    if (it == _pending.end()) return;
    auto pending = std::move(it->second);
    _pending.erase(it);
    if (pending.handler && (!pending.tracked || !pending.token.expired())) pending.handler(std::move(object));
    return;
  }
  if (!object) return;
  auto &update = static_cast<api::Update &>(*object);
  // A handler can subscribe or end a lifetime while this runs: only those present now see this update.
  const auto count = _subscribers.size();
  for (auto i = std::size_t(0); i < count; ++i) {
    if (_subscribers[i].token.expired()) continue;
    const auto handler = _subscribers[i].handler;
    handler(update);
  }
  std::erase_if(_subscribers, [](const Subscriber &subscriber) { return subscriber.token.expired(); });
}

int FloodWaitSeconds(const std::string &message) {
  // As long as TDLib itself waits at most.
  constexpr auto kLongest = 14 * 24 * 3600;
  for (const std::string_view prefix : {"FLOOD_WAIT_", "Too Many Requests: retry after "}) {
    if (message.starts_with(prefix)) {
      return int(std::clamp(std::strtol(message.c_str() + prefix.size(), nullptr, 10), 0L, long(kLongest)));
    }
  }
  return 0;
}

}  // namespace Contrail::Td
