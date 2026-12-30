// The accounts signed in on this device (up to kAccountsMax), each with a TDLib client of its own running all the
// time, as the phone apps do: notifications and the unread badge come from every one, the window shows the active
// one. What an account owns beyond its client is only what the background needs (the store, the notifier, the
// network watch): every extra TDLib client already costs memory.
#pragma once

#include "local_state.hpp"
#include "td/client.hpp"
#include "td/session.hpp"
#include "td/store.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Contrail {

class Accounts;
struct AccountContext;
class AudioRoute;
class CallBackend;
class CallView;
class LiveLocations;
class MainWindow;
class NetworkWatch;
class Notifier;

class Account final {
 public:
  Account(Accounts &owner, int slot, const std::string &language);
  ~Account();
  Account(const Account &) = delete;
  Account &operator=(const Account &) = delete;

  [[nodiscard]] int slot() const { return _slot; }
  [[nodiscard]] Td::Session &session() { return *_session; }
  [[nodiscard]] Td::Store &store() { return *_store; }
  [[nodiscard]] AccountContext &context() { return *_context; }
  [[nodiscard]] LiveLocations &liveLocations() { return *_live; }
  [[nodiscard]] CallView &callView();
  [[nodiscard]] Notifier *notifier() const { return _notifier.get(); }
  [[nodiscard]] NetworkWatch *networkWatch() const { return _network.get(); }
  // Signed in now (authorizationStateReady).
  [[nodiscard]] bool ready() const { return _ready; }
  // Was signed in at some point: a slot that never was is a sign-in given up, and goes without a trace.
  [[nodiscard]] bool everReady() const { return _everReady; }
  // Opening the TDLib database failed (wrong/missing key or locked keyring).
  [[nodiscard]] std::optional<Td::DatabaseError> databaseError() const { return _databaseError; }
  void retryDatabaseOpen();
  // The id of the last authorization state (0 before the first).
  [[nodiscard]] std::int32_t state() const { return _state; }
  // Chats with unread messages that notify, as the tray icon's badge counts them; none while not signed in.
  [[nodiscard]] int unreadUnmuted() const { return _ready ? _unreadUnmuted : 0; }
  // The name of the account's user: from the store, or what was cached in the state file.
  [[nodiscard]] std::string name() const;
  [[nodiscard]] const AccountDisplay &display() const { return _display; }

 private:
  friend class Accounts;
  void authorization(Td::api::AuthorizationState &state);
  void databaseFailed(Td::DatabaseError error);
  void cacheDisplay();
  void callChanged();

  Accounts &_owner;
  const int _slot;
  std::unique_ptr<Td::Session> _session;
  std::unique_ptr<Td::Store> _store;
  std::unique_ptr<AccountContext> _context;
  std::unique_ptr<Notifier> _notifier;  // While signed in, with or without the window.
  std::unique_ptr<NetworkWatch> _network;
  std::unique_ptr<LiveLocations> _live;
  std::unique_ptr<CallBackend> _callBackend;
  std::unique_ptr<CallView> _call;
  Td::Lifetime _lifetime;
  AccountDisplay _display;
  std::optional<Td::DatabaseError> _databaseError;
  std::int32_t _state = 0;
  int _unreadUnmuted = 0;
  bool _ready = false;
  bool _everReady = false;
  bool _added = false;  // Added in this run: the same user as another account is signed out again.
};

class Accounts final {
 public:
  Accounts(MainWindow &window, std::string language);
  ~Accounts();
  Accounts(const Accounts &) = delete;
  Accounts &operator=(const Accounts &) = delete;

  [[nodiscard]] MainWindow &window() const { return _window; }
  [[nodiscard]] Account *active() const { return _active; }
  [[nodiscard]] AccountContext *activeContext() const { return _active ? &_active->context() : nullptr; }
  [[nodiscard]] int activeSlot() const { return _active ? _active->slot() : 0; }
  [[nodiscard]] const std::vector<std::unique_ptr<Account>> &all() const { return _accounts; }
  [[nodiscard]] bool multipleReady() const;
  [[nodiscard]] Account *bySlot(int slot) const;
  [[nodiscard]] bool canAdd() const { return int(_accounts.size()) < kAccountsMax; }
  // Only an account the user hasn't signed in to can be given up, and not the only one.
  [[nodiscard]] bool canCancelLogin() const;

  // A new slot, started and made active: the window shows its login. False at kAccountsMax, or while the active
  // account is still signing in.
  bool add();
  // The window shows this account from now on: the views are built again on its store (already filled).
  void switchTo(int slot, std::function<void()> activated = {});
  // The active account's sign-in given up: its slot goes, the account before it comes back.
  void cancelLogin();
  // Telegram ends this account's session; its slot goes once TDLib has closed (the only account signs in again).
  void logOut(int slot);
  // The account has a call going on: logging out of it ends the call.
  [[nodiscard]] bool inCall(int slot) const;
  // Unread chats that notify, over every account.
  [[nodiscard]] int unreadTotal() const;
  void notificationSettingsChanged();
  [[nodiscard]] CallView *activeCall() const;
  // Something of an account keeps the process from starting again in the background (MainWindow::restartBlocker).
  [[nodiscard]] const char *restartBlocker() const;
  // Files prepared to send and parked with their chats (AccountContext::attachDrafts), which live only in memory.
  [[nodiscard]] bool attachmentDrafts() const;
  // Every account's notifications on the screen, for the process that starts in this one's place.
  [[nodiscard]] std::string handOverNotifications();
  // "accounts: count=2 active=1 [1:"Vlad" ready=1 unread=10] ..." into the log.
  void debugState() const;

 private:
  friend class Account;
  void closed(Account &account, bool lost);
  void requestFailed(const Account &account, const Td::api::error &error);
  void unreadChanged();
  Account &start(int slot);
  void activate(Account &account);
  void addNow();
  void copyProxies(Account &from, Account &to);
  void duplicate(Account &account, const Account &existing);
  void later(std::function<void()> callback);

  MainWindow &_window;
  const std::string _language;
  // Where calls are heard, one for every account's: from the start on, to put back what a call left behind when
  // the program ended in it. Outlives the accounts' call windows, which end their call on it.
  std::unique_ptr<AudioRoute> _audio;
  std::vector<std::unique_ptr<Account>> _accounts;
  Account *_active = nullptr;
  int _previousSlot = 0;  // The account shown before the active one: where a given-up sign-in leads back.
  int _duplicateSlot = 0;  // Signed out as the same user as another account: said already, no second toast.
  std::string _lastError;  // The last error's toast, and when it was shown.
  std::int64_t _lastErrorTime = 0;
  const std::shared_ptr<char> _alive = std::make_shared<char>();
};

}  // namespace Contrail
