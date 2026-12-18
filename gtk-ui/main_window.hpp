#pragma once

#include "account_context.hpp"
#include "app.hpp"
#include "forward.hpp"
#include "memory_pressure.hpp"
#include "td/client.hpp"
#include "td/store.hpp"

#include <functional>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace Contrail {

namespace Td {
enum class DatabaseError;
}  // namespace Td

class Account;
class Accounts;
class AudioPlayer;
class VoiceRecorder;
class CallView;
class ChatList;
class ChatView;
class DevicesView;
class LoginView;
class MemoryGuard;
class MainWindow;
class NetworkWatch;
class Notifier;
class PrivacyView;
class ProxyView;
class SettingsView;
class TrayIcon;
class TopicList;

// A reply or confirmation may only affect the account attachment that started it.
class AccountAction final {
 public:
  [[nodiscard]] const AccountContext &context() const { return *_context; }
  void send(Td::FunctionPtr function, Td::Client::Handler handler = {}) const;

  template <typename Result, typename Done>
  void request(Td::FunctionPtr function, Done done, std::function<void(Td::api::error &)> failed = {}) const {
    send(std::move(function), [context = _context, done = std::move(done), failed = std::move(failed)]
        (Td::ObjectPtr object) {
      if (!object) return;
      if (object->get_id() == Result::ID) {
        done(static_cast<Result &>(*object));
      } else if (object->get_id() == Td::api::error::ID) {
        auto &error = static_cast<Td::api::error &>(*object);
        if (failed) failed(error);
        else context->client().reportError(error);
      }
    });
  }

 private:
  friend class MainWindow;
  [[nodiscard]] bool current() const;
  const MainWindow *_window = nullptr;
  const AccountContext *_context = nullptr;
  std::weak_ptr<void> _account;
  std::weak_ptr<void> _attachment;
  std::optional<std::weak_ptr<void>> _link;
};

// The application's window: a spinner while TDLib starts, the login, then the chats.
class MainWindow final {
 public:
  explicit MainWindow(GtkApplication *application);
  ~MainWindow();

  [[nodiscard]] GtkWidget *widget() const { return _window; }  // Null while the app runs without its window.
  void present();
  void showToast(const std::string &text, const std::string &button = {}, std::function<void()> clicked = {});

  // Shows this account from now on: its store is the account's, filled since its client started. The views of the
  // account before go.
  void attach(Account &account, const std::string &language);
  // Lets go of the account before it is destroyed.
  void detach();
  // The active account's authorization state (Account::authorization); the first one after attach says whether a
  // login is needed.
  void authorization(Td::api::AuthorizationState &state);
  // Telegram ended the session: says why instead of just showing the login again.
  void showSessionLost();
  // Opening the TDLib database failed: says why and offers a retry without deleting data.
  void showDatabaseError(Td::DatabaseError error);
  // The accounts of the program (Accounts tells the window about itself); the window shows `slot` from now on.
  void setAccounts(Accounts *accounts) { _accounts = accounts; }
  [[nodiscard]] Accounts *accounts() const { return _accounts; }
  void openAccountChat(int slot, Td::ChatId chat, std::int32_t topic, std::int64_t message);
  void showAccount(int slot);

  // On a phone the chat goes over the list. `showAt`: a message to show instead of the last place. A group with
  // topics opens its list of topics instead, or the topic of `showAt`.
  void openChat(Td::ChatId chat, std::int64_t showAt = 0);
  void openChat(const AccountContext &context, Td::ChatId chat, std::int64_t showAt = 0);
  // A topic is a chat of its own; its group's topics go in the sidebar, so that Back on a phone leads to them.
  void openTopic(Td::ChatId chat, std::int32_t topic, std::int64_t showAt = 0);
  void openTopic(const AccountContext &context, Td::ChatId chat, std::int32_t topic, std::int64_t showAt = 0);
  // The list of topics over the chat list.
  void openForum(Td::ChatId chat);
  // The group stopped being a forum: its topics and an open topic of it go.
  void closeForum(Td::ChatId chat);
  void closeChat();
  void closeChatSoon();
  void openArchive();
  // A hashtag tapped in a message: the chat list searches for it (on a phone it comes over the chat).
  void searchChats(const std::string &query);
  [[nodiscard]] Td::ChatId currentChat() const;
  [[nodiscard]] std::int32_t currentTopic() const;  // 0 unless a topic is open.
  // The chat page is on the screen (on a phone, rather than the list).
  [[nodiscard]] bool contentShown() const { return _split && adw_navigation_split_view_get_show_content(_split); }
  [[nodiscard]] TopicList *topicList() const { return _topics.get(); }
  [[nodiscard]] Td::Store *store() const { return _store; }
  [[nodiscard]] AccountContext *accountContext() const;
  [[nodiscard]] std::string activeAccountName() const;
  void refreshAccountIdentity();
  [[nodiscard]] AccountAction accountAction() const;
  [[nodiscard]] AccountAction startLinkAction();
  // Voice messages and music: one player for the account, made with the first bar of one. Null without a store.
  [[nodiscard]] AudioPlayer *player();
  // The voice message being recorded: it goes on with its chat closed. Null without a store.
  [[nodiscard]] VoiceRecorder *recorder();
  [[nodiscard]] ChatView *chatView() const { return _chat.get(); }
  void showMediaPage(GtkWidget *page);
  void hideMediaPage(GtkWidget *page);
  [[nodiscard]] ChatList *chatList(bool archive = false) const { return archive ? _archive.get() : _chatList.get(); }

  // Messages to forward: the chats to choose from, then they wait in the chosen chat (or topic) until sent there.
  void showForwardPicker(ForwardDraft draft);
  void forwardPickerClosed();
  [[nodiscard]] ForwardPicker *forwardPicker() const { return _forwardPicker.get(); }
  // Null when nothing waits there. An empty draft takes away what waited.
  [[nodiscard]] const ForwardDraft *forwardDraft(Td::ChatId chat, std::int32_t topic) const;
  void setForwardDraft(Td::ChatId chat, std::int32_t topic, ForwardDraft draft);

  // Section calls: the call survives navigation between chats.
  void startCall(Td::UserId user, bool video = false);
  void setCallStatus(const std::string &text);
  void debugCall(const std::string &action, const std::string &argument);
  // The chat's card, the contacts in the sidebar, "About" (dialogs.cpp).
  void openProfile(Td::ChatId chat);
  void openContacts();
  void showAbout();
  // A page of the sidebar by its tag, if it is there.
  [[nodiscard]] AdwNavigationPage *sidebarPage(const char *tag) const;
  // Settings and the app in the background (settings.cpp, tray.cpp, memory_guard.cpp).
  void openSettings();
  [[nodiscard]] SettingsView *settingsView() const { return _settings.get(); }
  // The proxies, over the settings; while signing in, over the login.
  void openProxy();
  [[nodiscard]] ProxyView *proxyView() const;
  void openPrivacy();
  [[nodiscard]] PrivacyView *privacyView() const;
  void openDevices();
  [[nodiscard]] DevicesView *devicesView() const;
  // "Run in the background" was turned on or off: the tray icon, and whether closing the window quits.
  void backgroundChanged();
  // The window goes and its interface with it; TDLib, notifications and calls stay. Opening the app builds it
  // again on the same chat. While signing in the window is only hidden: what was typed there would be lost.
  void closeToBackground();
  // This process was started again by the one before it (RestartWithoutWindow): no window until it is opened.
  // `chat`: the place it comes back to, as SavedChat writes it.
  void startWithoutWindow(const std::string &chat);
  // bg-restart: the check of the restart in the background, at once. "bg: restart=..." into the log.
  void debugRestart();
  [[nodiscard]] const char *restartBlocker() const;  // Null when nothing keeps the process from starting again.
  [[nodiscard]] bool isActive() const;
  [[nodiscard]] TrayIcon *tray() const { return _tray.get(); }
  // The active account's (Account owns them, with or without the window).
  [[nodiscard]] Notifier *notifier() const;
  [[nodiscard]] NetworkWatch *networkWatch() const;
  [[nodiscard]] MemoryGuard &memoryGuard() const { return *_memoryGuard; }
  void releaseMemory(MemoryLevel level);
  void updateTray();

  void debugLogin(const std::string &step, const std::string &value);
  void debugRetryDatabase();
  void debugOpenChat(int index);
  void debugOpenTopic(int index);
  void debugBack();

 private:
  friend class Accounts;
  [[nodiscard]] bool confirmAccountSwitch(std::function<void()> confirmed);
  void discardAccountRecording();
  void stringsReady();
  void showLogin(Td::api::AuthorizationState &state);
  void buildDatabaseError();
  // A link that waits for the chats, if it is a proxy's: the login takes it at once, as it may need it to connect.
  void offerLinkToLogin();
  void showChats();
  void buildChats();
  void clearChats();
  void setCurrent(Td::ChatId chat, std::int32_t topic);
  // A new login dies within minutes if nobody confirms it on another device.
  void warnAboutConfirmation();
  void dropForwardPicker();
  void buildWindow();
  void clearViews();
  void retireChat(std::unique_ptr<ChatView> chat);
  void releaseWindow();
  void saveAccountPlace();
  void restoreChat();
  void scheduleRestart(int seconds);
  void restartIfIdle();

  GtkWidget *_window = nullptr;
  AdwToastOverlay *_toasts = nullptr;
  GtkStack *_stack = nullptr;
  GtkStack *_surface = nullptr;  // The normal pages or the fullscreen media page.
  bool _wasFullscreen = false;
  AdwNavigationSplitView *_split = nullptr;
  AdwNavigationView *_sidebarNav = nullptr;
  AdwNavigationPage *_contentPage = nullptr;
  GtkWidget *_placeholder = nullptr;
  Accounts *_accounts = nullptr;
  Account *_account = nullptr;  // The one shown.
  Td::Session *_session = nullptr;  // Its session and store.
  Td::Store *_store = nullptr;
  std::unique_ptr<AudioPlayer> _player;  // Goes with the views: it downloads with the account's store.
  GtkWidget *_callBar = nullptr;
  std::string _callStatus;
  std::unique_ptr<ChatList> _chatList;
  std::unique_ptr<ChatList> _archive;
  std::unique_ptr<TopicList> _topics;
  std::unique_ptr<ChatView> _chat;
  std::deque<std::unique_ptr<ChatView>> _retiredChats;
  guint _teardownSource = 0;
  std::unique_ptr<ForwardPicker> _forwardPicker;
  guint _forwardPickerSource = 0;
  Td::Lifetime _sessionLifetime;
  Td::Lifetime _accountActionLifetime;
  Td::Lifetime _linkLifetime;
  bool _confirmingAccountSwitch = false;
  std::string _language;
  guint _stringsTimeout = 0;
  bool _stringsAsked = false;
  bool _stringsReady = false;  // Pages are built with their text: nothing is shown before the strings.
  std::unique_ptr<LoginView> _login;
  AdwStatusPage *_dbErrorPage = nullptr;
  GtkWidget *_dbErrorRetry = nullptr;
  bool _loginShown = false;  // This client went through the login: it isn't confirmed yet.

  // The app in the background.
  GtkApplication *_application = nullptr;
  std::unique_ptr<SettingsView> _settings;
  std::unique_ptr<PrivacyView> _privacy;
  std::unique_ptr<DevicesView> _devices;
  std::unique_ptr<ProxyView> _proxy;
  std::unique_ptr<TrayIcon> _tray;
  std::unique_ptr<MemoryGuard> _memoryGuard;
  std::optional<SavedChat> _notificationChat;  // A tap that switched accounts waits for its sidebar.
  bool _authorized = false;  // The chats can be shown: the window built again shows them at once.
  bool _held = false;  // The app holds itself without a window (g_application_hold).
  guint _restartTimer = 0;  // The process starts again without the GPU's driver once idle in the background.

 public:
  // A tg:// or t.me link given to the program (the desktop entry, another app): opened once the chats are there.
  void openLinkWhenReady(const std::string &link);

 private:
  std::string _pendingLink;
};

}  // namespace Contrail
