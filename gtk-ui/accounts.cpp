#include "accounts.hpp"

#include "account_context.hpp"
#include "app.hpp"
#include "audio_route.hpp"
#include "calls.hpp"
#include "contrail_version.h"
#include "live_location.hpp"
#include "main_window.hpp"
#include "network.hpp"
#include "notifications.hpp"
#include "td/message_text.hpp"
#include "td/request_errors.hpp"
#include "td/scenario.hpp"
#include "td/strings.hpp"
#include "test_hooks.hpp"

#include <algorithm>

namespace Contrail {
namespace {

namespace api = Td::api;

// As long as a toast stays up.
constexpr auto kErrorRepeat = 5 * G_USEC_PER_SEC;

std::unique_ptr<Td::Transport> MakeTransport() {
#ifdef CONTRAIL_TEST_HOOKS
  if (ScenarioMode()) return Td::MakeScenarioTransport();
#endif
  return Td::MakeTdTransport();
}

// The scenario's calls have sound and pictures of their own.
CallBackend::Factory MediaFactory() {
#ifdef CONTRAIL_TEST_HOOKS
  if (ScenarioMode()) return Calls::MakeScenarioMedia;
#endif
  return Calls::StartMedia;
}

Td::SessionConfig::KeyResolver MakeKeyResolver() {
#ifdef CONTRAIL_TEST_HOOKS
  if (ScenarioMode()) {
    if (g_strcmp0(g_getenv("CONTRAIL_SCENARIO"), "db-error") == 0) {
      return [](bool, std::function<void(Td::DatabaseKey)> done) {
        done(Td::DatabaseKey{Td::DatabaseKey::State::Ready, std::string(32, '\x42')});
      };
    }
    return {};
  }
#endif
  return [](bool fresh, std::function<void(Td::DatabaseKey)> done) {
    Td::ResolveDatabaseKey(std::move(done), fresh);
  };
}

}  // namespace

// --- Account -----------------------------------------------------------------------

Account::Account(Accounts &owner, int slot, const std::string &language)
    : _owner(owner), _slot(slot), _display(AccountDisplayOf(slot)) {
  _session = std::make_unique<Td::Session>(
      MakeTransport(), Td::SessionConfig{Td::AccountDirectory(slot), language, kContrailVersion, MakeKeyResolver()});
  // From the first update on: TDLib sends what it knows about chats only once, so the store lives with the client.
  _store = std::make_unique<Td::Store>(_session->client(), [this](const api::message &message) {
    return Td::MessagePreview(message, *_store);
  });
  _context = std::make_unique<AccountContext>(slot, *_store);
  _network = std::make_unique<NetworkWatch>(_session->client());
  _live = std::make_unique<LiveLocations>();
  _live->setStore(_store.get());
  _callBackend = std::make_unique<CallBackend>(_session->client(), MediaFactory());
  _callBackend->setCanStart([this] {
    const auto other = _owner.activeCall();
    return !other || other == _call.get();
  });
  _callBackend->setChanged([this] { callChanged(); });
  // Errors of requests that nothing else handles, and of messages that failed to go (the message shows that it
  // failed, this says why): a toast in the window, with this account's name when another one is shown.
  _session->client().setErrorHandler([this](api::error &error) { _owner.requestFailed(*this, error); });
  // The tray icon's badge: chats with unread messages that aren't muted, as Telegram Desktop counts them.
  _session->client().subscribe([this](api::Update &update) {
    if (update.get_id() == api::updateMessageSendFailed::ID) {
      if (const auto &error = static_cast<api::updateMessageSendFailed &>(update).error_) {
        _owner.requestFailed(*this, *error);
      }
      return;
    }
    if (update.get_id() != api::updateUnreadChatCount::ID) return;
    auto &data = static_cast<api::updateUnreadChatCount &>(update);
    if (!data.chat_list_ || data.chat_list_->get_id() != api::chatListMain::ID) return;
    _unreadUnmuted = data.unread_unmuted_count_;
    _owner.unreadChanged();
  }, _lifetime);
  _session->setClosedHandler([this](bool lost) { _owner.closed(*this, lost); });
  _session->setDatabaseErrorHandler([this](Td::DatabaseError error) { databaseFailed(error); });
  _session->setAuthorizationHandler([this](api::AuthorizationState &state) { authorization(state); });
}

Account::~Account() = default;

void Account::retryDatabaseOpen() {
  _databaseError.reset();
  _session->retryOpen();
}

void Account::databaseFailed(Td::DatabaseError error) {
  _databaseError = error;
  g_warning("accounts: slot %d database error (%d)", _slot, int(error));
  if (_owner.active() == this) _owner.window().showDatabaseError(error);
}

CallView &Account::callView() {
  if (!_call) _call = std::make_unique<CallView>(_owner.window(), *_store, *_callBackend, *_owner._audio);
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
  _databaseError.reset();
  _state = state.get_id();
  _ready = _state == api::authorizationStateReady::ID;
  if (_ready) {
    _everReady = true;
    // Notifications of every account, shown or not.
    if (!_notifier) _notifier = std::make_unique<Notifier>(*_store, _owner.window(), _slot);
    cacheDisplay();
  } else {
    _context->asyncLifetime.reset();
    _notifier = nullptr;
  }
  if (_owner.active() == this) _owner.window().authorization(state);
  _owner.window().refreshAccountIdentity();
  _owner.unreadChanged();
}

// Who the account is, for the lists of accounts before its client has told the store (and after it is gone).
void Account::cacheDisplay() {
  _session->client().request<api::user>(api::make_object<api::getMe>(), _lifetime, [this](api::user &me) {
    // The same Telegram account twice: the one just added goes, the one there was is shown (UX-085).
    if (_added) {
      for (const auto &other : _owner.all()) {
        if (other.get() != this && other->display().user == me.id_ && other->display().phone == me.phone_number_) {
          _owner.duplicate(*this, *other);
          return;
        }
      }
    }
    _display.slot = _slot;
    _display.user = me.id_;
    _display.name = me.first_name_ + (me.last_name_.empty() ? "" : " " + me.last_name_);
    _display.phone = me.phone_number_;
    _display.username = me.usernames_ && !me.usernames_->active_usernames_.empty()
        ? me.usernames_->active_usernames_.front() : std::string();
    SetAccountDisplay(_display);
    _owner.window().refreshAccountIdentity();
  }, [](api::error &) {});
}

// --- Accounts ----------------------------------------------------------------------

Accounts::Accounts(MainWindow &window, std::string language)
    : _window(window), _language(std::move(language))
    , _audio(std::make_unique<AudioRoute>(nullptr, Td::DataDirectory() + "/call-volumes.ini")) {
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

bool Accounts::multipleReady() const {
  return std::ranges::count_if(_accounts, [](const auto &account) { return account->ready(); }) >= 2;
}

bool Accounts::canCancelLogin() const {
  return _active && !_active->everReady() && !_active->databaseError() && _accounts.size() > 1;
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
  // Said rather than nothing happening (the entry points are hidden at the limit; the debug command isn't).
  if (!canAdd()) {
    ShowToast(Tr("contrail_accounts_limit"));
    return false;
  }
  if (_active && !_active->everReady()) {
    ShowToast(Tr("contrail_accounts_finish_login"));
    return false;
  }
  later([this] {
    const auto origin = _window._accountActionLifetime.token();
    const auto prompted = _window.confirmAccountSwitch([this, origin, alive = std::weak_ptr(_alive)] {
      if (!alive.expired()) later([this, origin] { if (!origin.expired()) addNow(); });
    });
    if (!prompted) addNow();
  });
  return true;
}

void Accounts::addNow() {
  if (!canAdd() || (_active && !_active->everReady())) return;
  const auto slot = AddAccountSlot();
  if (!slot) return;
  _window.discardAccountRecording();
  _previousSlot = activeSlot();
  auto &account = start(slot);
  account._added = true;
  if (_active) copyProxies(*_active, account);
  activate(account);
  g_message("accounts: slot %d added", slot);
}

// A new client knows no proxy, and where Telegram is blocked it can't even ask for the phone number without one: it
// starts with the proxies of the account it was added from, the one in use used. Its own from then on: TDLib keeps
// them per client. TDLib holds these back until the client has its parameters.
void Accounts::copyProxies(Account &from, Account &to) {
  from.session().client().request<api::addedProxies>(
      api::make_object<api::getProxies>(), to._lifetime,
      [&to](api::addedProxies &proxies) {
        for (auto &added : proxies.proxies_) {
          if (!added || !added->proxy_) continue;
          to.session().client().send(
              api::make_object<api::addProxy>(std::move(added->proxy_), added->is_enabled_, added->comment_));
        }
      },
      [](api::error &) {});
}

void Accounts::switchTo(int slot, std::function<void()> activated) {
  const auto account = bySlot(slot);
  if (!account) return;
  const auto target = account->_lifetime.token();
  later([this, slot, target, activated = std::move(activated)] {
    if (target.expired()) return;
    if (slot == activeSlot()) {
      if (activated && !_window._confirmingAccountSwitch) activated();
      return;
    }
    const auto origin = _window._accountActionLifetime.token();
    const auto switchNow = [this, slot, origin, target, activated] {
      if (target.expired() || origin.expired()) return;
      _window.discardAccountRecording();
      // A sign-in left for another account is given up, as with Cancel: no empty row stays in the menu (UX-085).
      const auto abandoned = _active && !_active->everReady() ? _active->slot() : 0;
      _previousSlot = activeSlot();
      activate(*bySlot(slot));
      if (const auto left = abandoned ? bySlot(abandoned) : nullptr) {
        g_message("accounts: the sign-in to slot %d is given up for slot %d", abandoned, slot);
        left->session().destroy();
      }
      if (activated) activated();
    };
    const auto prompted = _window.confirmAccountSwitch([this, switchNow, alive = std::weak_ptr(_alive)] {
      if (!alive.expired()) later(switchNow);
    });
    if (!prompted) switchNow();
  });
}

void Accounts::cancelLogin() {
  if (!canCancelLogin()) return;
  g_message("accounts: the sign-in to slot %d is given up", _active->slot());
  _active->session().destroy();
}

void Accounts::logOut(int slot) {
  if (const auto account = bySlot(slot)) account->session().logOut();
}

bool Accounts::inCall(int slot) const {
  const auto account = bySlot(slot);
  return account && account->_call && account->_callBackend->active();
}

void Accounts::duplicate(Account &account, const Account &existing) {
  g_message("accounts: slot %d is the user of slot %d, signed out again", account.slot(), existing.slot());
  ShowToast(Tr("contrail_accounts_duplicate"));
  account._added = false;
  _duplicateSlot = account.slot();
  _previousSlot = existing.slot();
  account.session().logOut();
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
    if (lost) {
      _window.showSessionLost();
    } else if (std::exchange(_duplicateSlot, 0) == slot) {
      // Said when it was found out.
    } else if (wasActive && !only && _active && _active->everReady()) {
      // Which account is shown now, after logging out of the one that was (UX-085).
      ShowToast(Tr("contrail_accounts_logged_out_now",
                   {{"account", _active->display().name.empty() ? _active->name() : _active->display().name}}));
    }
  });
}

void Accounts::requestFailed(const Account &account, const api::error &error) {
  g_message("accounts: slot %d request error %d: %s", account.slot(), int(error.code_),
            Td::LoggedErrorText(error.message_).c_str());
  auto text = Td::RequestErrorText(error.code_, error.message_);
  if (text.empty()) return;
  if (const auto name = account.name(); &account != _active && !name.empty()) text = name + ": " + text;
  // The same error again while its toast is still up (an album, taps in a row) is the same toast.
  const auto now = g_get_monotonic_time();
  if (text == _lastError && now - _lastErrorTime < kErrorRepeat) return;
  _lastError = text;
  _lastErrorTime = now;
  _window.showToast(text);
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
    if (account->databaseError()) return "database-error";
    if (!account->ready()) return "signing-in";
    if (account->store().transferring()) return "files";
    if (account->notifier() && account->notifier()->busy()) return "notifying";
  }
  return nullptr;
}

bool Accounts::attachmentDrafts() const {
  return std::ranges::any_of(_accounts, [](const auto &account) { return !account->context().attachDrafts.empty(); });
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
