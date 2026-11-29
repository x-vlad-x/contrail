#include "accounts.hpp"

#include "calls.hpp"
#include "contrail_version.h"
#include "live_location.hpp"
#include "main_window.hpp"
#include "network.hpp"
#include "notifications.hpp"
#include "td/message_text.hpp"
#include "td/scenario.hpp"

#include <algorithm>

namespace Contrail {
namespace {

namespace api = Td::api;

std::unique_ptr<Td::Transport> MakeTransport() {
  return g_getenv("CONTRAIL_SCENARIO") ? Td::MakeScenarioTransport() : Td::MakeTdTransport();
}

}  // namespace

// --- Account -----------------------------------------------------------------------

Account::Account(Accounts &owner, int slot, const std::string &language)
    : _owner(owner), _slot(slot), _display(AccountDisplayOf(slot)) {
  _session = std::make_unique<Td::Session>(
      MakeTransport(), Td::SessionConfig{Td::AccountDirectory(slot), language, kContrailVersion});
  // From the first update on: TDLib sends what it knows about chats only once, so the store lives with the client.
  _store = std::make_unique<Td::Store>(_session->client(), [this](const api::message &message) {
    return Td::MessagePreview(message, *_store);
  });
  _network = std::make_unique<NetworkWatch>(_session->client());
  _live = std::make_unique<LiveLocations>();
  _live->setStore(_store.get());
  _callBackend = std::make_unique<CallBackend>(_session->client(),
      g_getenv("CONTRAIL_SCENARIO") ? Calls::MakeScenarioMedia : Calls::StartMedia);
  _callBackend->setCanStart([this] {
    const auto other = _owner.activeCall();
    return !other || other == _call.get();
  });
  _callBackend->setChanged([this] { callChanged(); });
  // The tray icon's badge: chats with unread messages that aren't muted, as Telegram Desktop counts them.
  _session->client().subscribe([this](api::Update &update) {
    if (update.get_id() != api::updateUnreadChatCount::ID) return;
    auto &data = static_cast<api::updateUnreadChatCount &>(update);
    if (!data.chat_list_ || data.chat_list_->get_id() != api::chatListMain::ID) return;
    _unreadUnmuted = data.unread_unmuted_count_;
    _owner.unreadChanged();
  }, _lifetime);
  _session->setClosedHandler([this](bool lost) { _owner.closed(*this, lost); });
  _session->setAuthorizationHandler([this](api::AuthorizationState &state) { authorization(state); });
}

Account::~Account() = default;

CallView &Account::callView() {
  if (!_call) _call = std::make_unique<CallView>(_owner.window(), *_store, *_callBackend);
  return *_call;
}

void Account::callChanged() {
  if (_call || _callBackend->active() || _callBackend->snapshot().stage == CallBackend::Stage::Failed) {
    callView().refresh();
  }
}

std::string Account::name() const {
  if (const auto user = _store->user(_store->selfId())) return Td::DisplayName(*user);
  return _display.name;
}

void Account::authorization(api::AuthorizationState &state) {
  _state = state.get_id();
  _ready = _state == api::authorizationStateReady::ID;
  if (_ready) {
    _everReady = true;
    // Notifications of every account, shown or not.
    if (!_notifier) _notifier = std::make_unique<Notifier>(*_store, _owner.window(), _slot);
    cacheDisplay();
  } else {
    _notifier = nullptr;
  }
  if (_owner.active() == this) _owner.window().authorization(state);
  _owner.unreadChanged();
}

// Who the account is, for the lists of accounts before its client has told the store (and after it is gone).
void Account::cacheDisplay() {
  _session->client().request<api::user>(api::make_object<api::getMe>(), _lifetime, [this](api::user &me) {
    _display.slot = _slot;
    _display.user = me.id_;
    _display.name = me.first_name_ + (me.last_name_.empty() ? "" : " " + me.last_name_);
    _display.phone = me.phone_number_;
    _display.username = me.usernames_ && !me.usernames_->active_usernames_.empty()
        ? me.usernames_->active_usernames_.front() : std::string();
    SetAccountDisplay(_display);
  }, [](api::error &) {});
}

// --- Accounts ----------------------------------------------------------------------

Accounts::Accounts(MainWindow &window, std::string language) : _window(window), _language(std::move(language)) {
  _window.setAccounts(this);
  for (const auto slot : AccountSlots()) start(slot);
  activate(*bySlot(ActiveAccountSlot()));
}

Accounts::~Accounts() {
  _window.detach();
  _window.setAccounts(nullptr);
}

Account *Accounts::bySlot(int slot) const {
  for (const auto &account : _accounts) {
    if (account->slot() == slot) return account.get();
  }
  return nullptr;
}

bool Accounts::canCancelLogin() const {
  return _active && !_active->everReady() && _accounts.size() > 1;
}

Account &Accounts::start(int slot) {
  _accounts.push_back(std::make_unique<Account>(*this, slot, _language));
  return *_accounts.back();
}

void Accounts::activate(Account &account) {
  if (_active == &account) return;
  // Telegram shows only the account in front as online.
  if (_active) _active->session().setOnline(false);
  _active = &account;
  SetActiveAccountSlot(account.slot());
  _window.attach(account, _language);
  if (_window.isActive()) account.session().setOnline(true);
}

bool Accounts::add() {
  if (!canAdd() || (_active && !_active->everReady())) return false;
  const auto slot = AddAccountSlot();
  if (!slot) return false;
  _previousSlot = activeSlot();
  activate(start(slot));
  g_message("accounts: slot %d added", slot);
  return true;
}

void Accounts::switchTo(int slot) {
  const auto account = bySlot(slot);
  if (!account || account == _active) return;
  _previousSlot = activeSlot();
  activate(*account);
}

void Accounts::cancelLogin() {
  if (!canCancelLogin()) return;
  g_message("accounts: the sign-in to slot %d is given up", _active->slot());
  _active->session().destroy();
}

void Accounts::logOut(int slot) {
  if (const auto account = bySlot(slot)) account->session().logOut();
}

// TDLib has closed the client, from inside its own call: the account goes from the main loop. Its slot goes with it,
// unless it was the only one: that one signs in again, as the program always did.
void Accounts::closed(Account &account, bool lost) {
  const auto slot = account.slot();
  later([this, slot, lost] {
    const auto it = std::ranges::find_if(_accounts, [slot](const auto &account) { return account->slot() == slot; });
    if (it == _accounts.end()) return;
    const auto wasActive = _active == it->get();
    const auto only = _accounts.size() == 1;
    if (wasActive) {
      _window.detach();
      _active = nullptr;
    }
    _accounts.erase(it);
    if (!activeCall()) _window.setCallStatus({});
    if (only) ClearAccountDisplay(slot);
    else RemoveAccountSlot(slot);
    g_message("accounts: slot %d closed%s, %zu left", slot, lost ? " (lost)" : "", _accounts.size());
    if (_accounts.empty()) start(slot);
    if (!_active) {
      const auto previous = bySlot(_previousSlot);
      activate(previous ? *previous : *_accounts.front());
    }
    _previousSlot = 0;
    _window.updateTray();
    if (lost) _window.showSessionLost();
  });
}

void Accounts::unreadChanged() {
  _window.updateTray();
}

int Accounts::unreadTotal() const {
  auto total = 0;
  for (const auto &account : _accounts) total += account->unreadUnmuted();
  return total;
}

void Accounts::notificationSettingsChanged() {
  for (const auto &account : _accounts) {
    if (const auto notifier = account->notifier()) notifier->settingsChanged();
  }
}

CallView *Accounts::activeCall() const {
  for (const auto &account : _accounts) {
    if (account->_call && account->_callBackend->active()) return account->_call.get();
  }
  return nullptr;
}

const char *Accounts::restartBlocker() const {
  for (const auto &account : _accounts) {
    if (!account->ready()) return "signing-in";
    if (account->store().transferring()) return "files";
    if (account->notifier() && account->notifier()->busy()) return "notifying";
  }
  return nullptr;
}

std::string Accounts::handOverNotifications() {
  auto result = std::string();
  for (const auto &account : _accounts) {
    if (!account->notifier()) continue;
    const auto list = account->notifier()->handOver();
    if (list.empty()) continue;
    if (!result.empty()) result += ',';
    result += list;
  }
  return result;
}

void Accounts::debugState() const {
  auto list = std::string();
  for (const auto &account : _accounts) {
    list += " [" + std::to_string(account->slot()) + ":\"" + account->name() + "\" ready=" + std::to_string(int(account->ready()))
        + " unread=" + std::to_string(account->unreadUnmuted()) + "]";
  }
  g_message("accounts: count=%zu active=%d%s", _accounts.size(), activeSlot(), list.c_str());
}

void Accounts::later(std::function<void()> callback) {
  struct Later {
    std::weak_ptr<char> alive;
    std::function<void()> callback;
  };
  g_idle_add_once(+[](gpointer data) {
    auto *later = static_cast<Later *>(data);
    if (!later->alive.expired()) later->callback();
    delete later;
  }, new Later{_alive, std::move(callback)});
}

}  // namespace Contrail
