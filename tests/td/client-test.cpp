// The client, strings and login rules on a scripted transport: no network, no account.
#include "td/client.hpp"
#include "td/login_errors.hpp"
#include "td/request_errors.hpp"
#include "td/session.hpp"
#include "td/strings.hpp"

#include <td/telegram/Client.h>

#include <glib.h>

#include <chrono>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace Contrail {
namespace {

namespace api = Td::api;

class ScriptedTransport final : public Td::Transport {
 public:
  struct State {
    Sink sink;
    std::vector<std::pair<std::uint64_t, std::int32_t>> sent;
  };

  explicit ScriptedTransport(State &state) : _state(state) {}
  void start(Sink sink) override { _state.sink = std::move(sink); }
  void send(std::uint64_t id, Td::FunctionPtr function) override { _state.sent.emplace_back(id, function->get_id()); }

 private:
  State &_state;
};

Td::ObjectPtr Text(const char *value) {
  return api::make_object<api::text>(value);
}

void AnswerReachesItsRequest() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto lifetime = Td::Lifetime();
  auto first = std::string();
  auto second = std::string();
  client.request<api::text>(api::make_object<api::getCountryCode>(), lifetime, [&](api::text &text) { first = text.text_; });
  client.request<api::text>(api::make_object<api::getCountryCode>(), lifetime, [&](api::text &text) { second = text.text_; });
  g_assert_cmpuint(state.sent.size(), ==, 2);
  state.sink(state.sent[1].first, Text("second"));
  state.sink(state.sent[0].first, Text("first"));
  g_assert_cmpstr(first.c_str(), ==, "first");
  g_assert_cmpstr(second.c_str(), ==, "second");
}

void AnswerAfterTheViewClosedIsDropped() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto called = false;
  {
    auto lifetime = Td::Lifetime();
    client.request<api::text>(api::make_object<api::getCountryCode>(), lifetime, [&](api::text &) { called = true; });
  }
  state.sink(state.sent[0].first, Text("late"));
  g_assert_false(called);
}

void ResetDropsWhatWasAskedBefore() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto lifetime = Td::Lifetime();
  auto called = false;
  client.request<api::text>(api::make_object<api::getCountryCode>(), lifetime, [&](api::text &) { called = true; });
  lifetime.reset();
  state.sink(state.sent[0].first, Text("late"));
  g_assert_false(called);
}

void ErrorsGoToTheirHandler() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto lifetime = Td::Lifetime();
  auto specific = 0;
  auto general = std::string();
  client.setErrorHandler([&](api::error &error) { general = error.message_; });
  client.request<api::text>(api::make_object<api::getCountryCode>(), lifetime, [](api::text &) { g_assert_not_reached(); },
                            [&](api::error &error) { specific = error.code_; });
  client.request<api::text>(api::make_object<api::getCountryCode>(), lifetime, [](api::text &) { g_assert_not_reached(); });
  state.sink(state.sent[0].first, api::make_object<api::error>(400, "A"));
  state.sink(state.sent[1].first, api::make_object<api::error>(420, "FLOOD_WAIT_30"));
  g_assert_cmpint(specific, ==, 400);
  g_assert_cmpstr(general.c_str(), ==, "FLOOD_WAIT_30");
  g_assert_cmpint(Td::FloodWaitSeconds(general), ==, 30);
  g_assert_cmpint(Td::FloodWaitSeconds("PHONE_CODE_INVALID"), ==, 0);
  g_assert_cmpint(Td::FloodWaitSeconds("Too Many Requests: retry after 125"), ==, 125);
  g_assert_cmpint(Td::FloodWaitSeconds("FLOOD_WAIT_99999999999999999999"), ==, 14 * 24 * 3600);
  g_assert_cmpint(Td::FloodWaitSeconds("FLOOD_WAIT_-5"), ==, 0);
}

// An action nothing waits for (a message sent, deleted, forwarded): its error still reaches the handler, even
// with no view left to take the answer; its success says nothing.
void ActionsWithoutAnswerTellTheirErrors() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto told = std::vector<std::string>();
  client.setErrorHandler([&](api::error &error) { told.push_back(error.message_); });
  client.perform(api::make_object<api::getCountryCode>());
  client.perform(api::make_object<api::getCountryCode>());
  g_assert_cmpuint(state.sent.size(), ==, 2);
  state.sink(state.sent[0].first, Text("fine"));
  state.sink(state.sent[1].first, api::make_object<api::error>(400, "CHAT_WRITE_FORBIDDEN"));
  g_assert_cmpuint(told.size(), ==, 1);
  g_assert_cmpstr(told[0].c_str(), ==, "CHAT_WRITE_FORBIDDEN");
  // A request with no failure callback of its own and an answer of the wrong type: told too, nothing hangs.
  auto lifetime = Td::Lifetime();
  client.request<api::text>(api::make_object<api::getCountryCode>(), lifetime, [](api::text &) { g_assert_not_reached(); });
  state.sink(state.sent[2].first, api::make_object<api::ok>());
  g_assert_cmpuint(told.size(), ==, 2);
  g_assert_true(told[1] == "Unexpected answer " + std::to_string(api::ok::ID));
}

void RequestErrorTexts() {
  using Td::RequestErrorText;
  // In variables: g_assert_cmpstr would keep the pointer of a temporary past its end.
  const auto flood = RequestErrorText(429, "Too Many Requests: retry after 125");
  const auto seconds = RequestErrorText(420, "FLOOD_WAIT_30");
  const auto hours = RequestErrorText(429, "Too Many Requests: retry after 7200");
  const auto plain = RequestErrorText(429, "Too Many Requests");
  const auto timeout = RequestErrorText(500, "Request timeout exceeded");
  const auto other = RequestErrorText(400, "CHAT_WRITE_FORBIDDEN");
  g_assert_cmpstr(flood.c_str(), ==, "Too many tries. Please try again later. (3 minutes)");
  g_assert_cmpstr(seconds.c_str(), ==, "Too many tries. Please try again later. (30 seconds)");
  g_assert_cmpstr(hours.c_str(), ==, "Too many tries. Please try again later. (2 hours)");
  g_assert_cmpstr(plain.c_str(), ==, "Too many tries. Please try again later.");
  g_assert_cmpstr(timeout.c_str(), ==, "Connecting...");
  g_assert_cmpstr(other.c_str(), ==, "CHAT_WRITE_FORBIDDEN");
  // Nothing to tell: the client closing, the session gone, what Telegram asks not to show, an edit to the same.
  g_assert_true(RequestErrorText(500, "Request aborted").empty());
  g_assert_true(RequestErrorText(401, "Unauthorized").empty());
  g_assert_true(RequestErrorText(406, "UPDATE_APP_TO_LOGIN").empty());
  g_assert_true(RequestErrorText(400, "MESSAGE_NOT_MODIFIED").empty());
}

// What goes to the log of an error: Telegram's codes and TDLib's texts, without what the user gave them.
void LoggedErrorTexts() {
  const auto cases = std::vector<std::pair<std::string, std::string>>{
      {"CHAT_WRITE_FORBIDDEN", "CHAT_WRITE_FORBIDDEN"},
      {"Can't find end of a URL at byte offset 5", "Can't find end of a URL at byte offset 5"},
      {"URL 'https://example.org/it's?a=b' is invalid: Wrong port", "URL '...' is invalid: Wrong port"},
      {"Character '_' is reserved and must be escaped with the preceding '\\'",
       "Character '...' is reserved and must be escaped with the preceding '...'"},
      {"Date \"12.13\" has wrong length", "Date \"...\" has wrong length"},
      {"URL 'unfinished", "URL '..."},
  };
  for (const auto &[message, logged] : cases) {
    const auto result = Td::LoggedErrorText(message);
    g_assert_cmpstr(result.c_str(), ==, logged.c_str());
  }
}

void UpdatesFollowTheirSubscribers() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto seen = 0;
  auto lifetime = std::make_unique<Td::Lifetime>();
  client.subscribe([&](api::Update &) { ++seen; }, *lifetime);
  const auto update = [&] {
    state.sink(0, api::make_object<api::updateAuthorizationState>(api::make_object<api::authorizationStateReady>()));
  };
  update();
  g_assert_cmpint(seen, ==, 1);
  lifetime = nullptr;
  update();
  g_assert_cmpint(seen, ==, 1);
}

void SessionAsksForTheParametersAndTellsALoss() {
  auto state = ScriptedTransport::State();
  auto session = Td::Session(std::make_unique<ScriptedTransport>(state),
                             {g_get_tmp_dir() + std::string("/contrail-client-test"), "ru", "test"});
  auto closed = -1;
  session.setClosedHandler([&](bool lost) { closed = lost; });
  const auto authorization = [&](auto state2) {
    state.sink(0, api::make_object<api::updateAuthorizationState>(std::move(state2)));
  };
  authorization(api::make_object<api::authorizationStateWaitTdlibParameters>());
  g_assert_cmpint(state.sent.back().second, ==, api::setTdlibParameters::ID);
  authorization(api::make_object<api::authorizationStateLoggingOut>());
  authorization(api::make_object<api::authorizationStateClosed>());
  g_assert_cmpint(closed, ==, 1);
}

void LoggingOutOnPurposeIsNotALoss() {
  auto state = ScriptedTransport::State();
  auto session = Td::Session(std::make_unique<ScriptedTransport>(state), {"", "en", "test"});
  auto closed = -1;
  session.setClosedHandler([&](bool lost) { closed = lost; });
  session.logOut();
  state.sink(0, api::make_object<api::updateAuthorizationState>(api::make_object<api::authorizationStateLoggingOut>()));
  state.sink(0, api::make_object<api::updateAuthorizationState>(api::make_object<api::authorizationStateClosed>()));
  g_assert_cmpint(closed, ==, 0);
}

void PluralRules() {
  // kShift: 1 one, 3 few, 4 many, 5 other.
  g_assert_cmpint(PluralForm("en", 1), ==, 1);
  g_assert_cmpint(PluralForm("en", 2), ==, 5);
  g_assert_cmpint(PluralForm("ru", 1), ==, 1);
  g_assert_cmpint(PluralForm("ru", 21), ==, 1);
  g_assert_cmpint(PluralForm("ru", 3), ==, 3);
  g_assert_cmpint(PluralForm("ru", 11), ==, 4);
  g_assert_cmpint(PluralForm("ru", 25), ==, 4);
  g_assert_cmpint(PluralForm("uk", 2), ==, 3);
  g_assert_cmpint(PluralForm("pl", 5), ==, 4);
  g_assert_cmpint(PluralForm("ar", 0), ==, 0);
  g_assert_cmpint(PluralForm("pt-br", 1), ==, 1);
  g_assert_cmpint(PluralForm("ja", 1), ==, 5);
}

void BuiltInStrings() {
  // In variables: g_assert_cmpstr would keep the pointer of a temporary past its end.
  const auto plain = Tr("lng_cancel");
  const auto unknown = Tr("lng_no_such_key_at_all");
  const auto formatted = Tr("lng_signin_hint", {{"password_hint", "cat"}});
  g_assert_cmpstr(plain.c_str(), ==, "Cancel");
  g_assert_cmpstr(unknown.c_str(), ==, "lng_no_such_key_at_all");
  g_assert_cmpstr(formatted.c_str(), ==, "Hint: cat");
  // Contrail's own, in English until a language is set.
  const auto own = Tr("contrail_call_proxy_bypassed");
  g_assert_cmpstr(own.c_str(), ==, "Through Telegram's servers, not the proxy");
}

// The update bar's Telegram keys beside Contrail's own words: in the language chosen before its pack came (offline
// with no pack cached it never does), the pack's own words once it came. Changes the language: after the rest.
void PackOrOwnStrings() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto lifetime = Td::Lifetime();
  auto done = false;
  LoadStrings(client, lifetime, "ru", [&] { done = true; });
  g_assert_cmpuint(state.sent.size(), ==, 1);
  const auto ready = Tr("lng_settings_update_ready");
  const auto own = Tr("contrail_update_failed");
  const auto other = Tr("lng_cancel");
  g_assert_cmpstr(ready.c_str(), ==, "Новая версия готова");
  g_assert_cmpstr(own.c_str(), ==, "Не удалось обновить");
  g_assert_cmpstr(other.c_str(), ==, "Cancel");
  auto strings = std::vector<api::object_ptr<api::languagePackString>>();
  strings.push_back(api::make_object<api::languagePackString>(
      "lng_settings_update_ready", api::make_object<api::languagePackStringValueOrdinary>("Из пакета")));
  state.sink(state.sent[0].first, api::make_object<api::languagePackStrings>(std::move(strings)));
  g_assert_true(done);
  const auto packed = Tr("lng_settings_update_ready");
  const auto unpacked = Tr("lng_settings_restart_now");
  g_assert_cmpstr(packed.c_str(), ==, "Из пакета");
  g_assert_cmpstr(unpacked.c_str(), ==, "Перезапустить");
}

void LoginErrors() {
  using Td::ClassifyLoginError;
  using Td::LoginError;
  g_assert_true(ClassifyLoginError(400, "PHONE_CODE_INVALID") == LoginError::BadCode);
  g_assert_true(ClassifyLoginError(400, "PHONE_CODE_EXPIRED") == LoginError::ExpiredCode);
  g_assert_true(ClassifyLoginError(400, "PASSWORD_HASH_INVALID") == LoginError::BadPassword);
  g_assert_true(ClassifyLoginError(400, "PHONE_NUMBER_INVALID") == LoginError::BadPhone);
  g_assert_true(ClassifyLoginError(400, "PHONE_NUMBER_BANNED") == LoginError::BannedPhone);
  g_assert_true(ClassifyLoginError(429, "Too Many Requests: retry after 60") == LoginError::Flood);
  g_assert_true(ClassifyLoginError(500, "Something") == LoginError::Other);
}

// TDLib's own transport goes in bounded time: the close it sends ends the receiving thread, which the
// destructor waits for (with a deadline, td/client.cpp). A client that never closes is left behind instead
// (tests/worker-thread.cpp has that case).
void TdTransportClosesQuickly() {
  td::ClientManager::execute(api::make_object<api::setLogVerbosityLevel>(1));
  auto updates = 0;
  auto transport = Td::MakeTdTransport();
  transport->start([&](std::uint64_t, Td::ObjectPtr) { ++updates; });
  // TDLib asks for its parameters first: the client is up and idle.
  auto late = false;
  const auto guard = g_timeout_add_seconds(10, +[](gpointer data) -> gboolean {
    *static_cast<bool *>(data) = true;
    return G_SOURCE_REMOVE;
  }, &late);
  while (!updates && !late) g_main_context_iteration(nullptr, TRUE);
  g_assert_cmpint(updates, >, 0);
  g_source_remove(guard);
  const auto start = std::chrono::steady_clock::now();
  transport = nullptr;
  const auto took = std::chrono::steady_clock::now() - start;
  g_test_message("TDLib transport closed in %lld ms",
                 static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
  g_assert_cmpint(std::chrono::duration_cast<std::chrono::milliseconds>(took).count(), <, 5000);
}

}  // namespace
}  // namespace Contrail

int main(int argc, char **argv) {
  using namespace Contrail;
  g_test_init(&argc, &argv, nullptr);
  g_test_add_func("/client/answers", AnswerReachesItsRequest);
  g_test_add_func("/client/closed-view", AnswerAfterTheViewClosedIsDropped);
  g_test_add_func("/client/reset", ResetDropsWhatWasAskedBefore);
  g_test_add_func("/client/errors", ErrorsGoToTheirHandler);
  g_test_add_func("/client/actions", ActionsWithoutAnswerTellTheirErrors);
  g_test_add_func("/client/error-texts", RequestErrorTexts);
  g_test_add_func("/client/logged-error-texts", LoggedErrorTexts);
  g_test_add_func("/client/updates", UpdatesFollowTheirSubscribers);
  g_test_add_func("/session/lost", SessionAsksForTheParametersAndTellsALoss);
  g_test_add_func("/session/logout", LoggingOutOnPurposeIsNotALoss);
  g_test_add_func("/strings/plurals", PluralRules);
  g_test_add_func("/strings/built-in", BuiltInStrings);
  g_test_add_func("/login/errors", LoginErrors);
  g_test_add_func("/transport/close", TdTransportClosesQuickly);
  g_test_add_func("/strings/pack-or-own", PackOrOwnStrings);
  return g_test_run();
}
