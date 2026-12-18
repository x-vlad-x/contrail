#include "main_window.hpp"

#include "accounts.hpp"
#include "scroll_helpers.hpp"
#include "calls.hpp"
#include "test_hooks.hpp"

#include "chat_list.hpp"
#include "chat_view.hpp"
#include "contrail_app.h"
#include "debug_perf.hpp"
#include "dialogs.hpp"
#include "devices.hpp"
#include "live_location.hpp"
#include "local_state.hpp"
#include "login.hpp"
#include "memory_guard.hpp"
#include "media/audio_player.hpp"
#include "media/voice_recorder.hpp"
#include "memory_trim.hpp"
#include "network.hpp"
#include "notifications.hpp"
#include "privacy.hpp"
#include "proxy.hpp"
#include "settings.hpp"
#include "td/message_text.hpp"
#include "td/session.hpp"
#include "td/strings.hpp"
#include "text.hpp"
#include "topic_list.hpp"
#include "tray.hpp"
#include "userpics.hpp"

namespace Contrail {
namespace {

namespace api = Td::api;

// The first start without a network gets no language pack: the built-in English comes up after this long.
constexpr auto kStringsTimeoutMs = 4000;
// Gives memory back once the start is over (see showChats).
constexpr auto kTrimAfterStartMs = 8000;
// The window closed this long ago, the process starts again without the GPU's driver (scheduleRestart); while
// something keeps it from that, it looks again this often.
constexpr auto kRestartAfterSeconds = 60;
constexpr auto kRestartRetrySeconds = 60;

GtkWidget *MakeLoadingPage() {
  auto *page = adw_toolbar_view_new();
  adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(page), adw_header_bar_new());
  auto *spinner = adw_spinner_new();
  gtk_widget_set_size_request(spinner, 48, 48);
  gtk_widget_set_valign(spinner, GTK_ALIGN_CENTER);
  adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(page), spinner);
  return page;
}

// Going back from a chat changed things above its history, and GTK styled all of it again in the first frame of the
// slide (FLX1s+, 2026-12-03, gdb on gtk_css_static_style_new_compute and gtk_css_node_set_state):
// - libadwaita keeps the input shield of a navigation view above its pages and moves it to the end on every switch,
//   taking the chat page off the end (some 590 styles);
// - a tap on the list leaves the focus there, libadwaita moves it into the chat page on the way in and back out on the
//   way back, and the page and everything above it lose :focus-within (the history and the list again, 40 ms).
// Once shown, while the history is still mostly empty rows, the page goes under the shield itself and lets a focus
// that came with a tap go; going back then moves nothing. The focus stays when it is shown (keyboard). The shield is
// the one sibling that isn't a page, named "widget"; the view draws its pages in its own order, not the children's.
void PrepareShownPage(AdwNavigationPage *page) {
  g_idle_add_once(+[](gpointer data) {
    auto *page = static_cast<GtkWidget *>(data);
    auto *view = gtk_widget_get_parent(page);
    auto *shield = gtk_widget_get_prev_sibling(page);
    if (view && ADW_IS_NAVIGATION_VIEW(view) && !gtk_widget_get_next_sibling(page) && gtk_widget_get_child_visible(page)
        && shield && !ADW_IS_NAVIGATION_PAGE(shield) && std::string_view(gtk_widget_get_css_name(shield)) == "widget") {
      gtk_widget_insert_before(page, view, shield);
    }
    auto *root = gtk_widget_get_root(page);
    auto *focus = root ? gtk_root_get_focus(root) : nullptr;
    if (GTK_IS_WINDOW(root) && !gtk_window_get_focus_visible(GTK_WINDOW(root)) && focus
        && gtk_widget_is_ancestor(focus, page) && !GTK_IS_EDITABLE(focus) && !GTK_IS_TEXT_VIEW(focus)) {
      gtk_root_set_focus(root, nullptr);
    }
    g_object_unref(page);
  }, g_object_ref(page));
}

void AlertInWindow(GtkWidget *window, const std::string &heading, const std::string &body) {
  auto *dialog = adw_alert_dialog_new(heading.c_str(), body.c_str());
  adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "ok", Tr("lng_box_ok").c_str());
  adw_dialog_present(ADW_DIALOG(dialog), window);
}

}  // namespace

bool AccountAction::current() const {
  const auto window = GetApp().window;
  if (!_context || window != _window || !window) return false;
  if (_account.expired() || _attachment.expired() || window->accountContext() != _context) {
    // Short enough for a phone: a toast's title stays on one line and is cut off past ~290 lp.
    window->showToast(Tr("contrail_account_changed_canceled"));
    return false;
  }
  return !_link || !_link->expired();
}

void AccountAction::send(Td::FunctionPtr function, Td::Client::Handler handler) const {
  if (!current()) return;
  if (!handler) {
    _context->client().send(std::move(function));
    return;
  }
  _context->client().send(std::move(function), [action = *this, handler = std::move(handler)](Td::ObjectPtr object) {
    if (action.current()) handler(std::move(object));
  });
}

AccountAction MainWindow::accountAction() const {
  auto action = AccountAction();
  action._window = this;
  action._context = _authorized ? accountContext() : nullptr;
  if (action._context) action._account = action._context->asyncLifetime.token();
  action._attachment = _accountActionLifetime.token();
  return action;
}

AccountAction MainWindow::startLinkAction() {
  _linkLifetime.reset();
  auto action = accountAction();
  action._link = _linkLifetime.token();
  return action;
}

MainWindow::MainWindow(GtkApplication *application)
    : _application(application),
      _memoryGuard(std::make_unique<MemoryGuard>([this](MemoryLevel level) { releaseMemory(level); })) {
  buildWindow();
  backgroundChanged();
}

void MainWindow::buildWindow() {
  _window = adw_application_window_new(_application);
  AttachDebugFrameProbe(_window);
  // GTK destroys it itself when it is closed to quit.
  g_object_add_weak_pointer(G_OBJECT(_window), reinterpret_cast<gpointer *>(&_window));
  // Every press, motion and release passes here before the widgets under the finger: see TrackTap.
  auto *taps = gtk_event_controller_legacy_new();
  gtk_event_controller_set_propagation_phase(taps, GTK_PHASE_CAPTURE);
  g_signal_connect(taps, "event", G_CALLBACK(+[](GtkEventControllerLegacy *, GdkEvent *event, gpointer) -> gboolean {
    TrackTap(event);
    return FALSE;
  }), nullptr);
  gtk_widget_add_controller(_window, taps);
  gtk_window_set_title(GTK_WINDOW(_window), kAppName);
  gtk_window_set_default_size(GTK_WINDOW(_window), 900, 700);
  gtk_widget_set_size_request(_window, 320, 294);

  _toasts = ADW_TOAST_OVERLAY(adw_toast_overlay_new());
  _stack = GTK_STACK(gtk_stack_new());
  gtk_stack_set_transition_type(_stack, GTK_STACK_TRANSITION_TYPE_CROSSFADE);
  // Section calls: a persistent button above all pages returns to the call.
  auto *pages = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  _callBar = adw_banner_new("");
  g_object_add_weak_pointer(G_OBJECT(_callBar), reinterpret_cast<gpointer *>(&_callBar));
  adw_banner_set_use_markup(ADW_BANNER(_callBar), FALSE);
  Connect<void(AdwBanner *)>(_callBar, "button-clicked", [this](AdwBanner *) {
    if (auto *call = _accounts ? _accounts->activeCall() : nullptr) call->present();
  });
  gtk_box_append(GTK_BOX(pages), _callBar);
  gtk_widget_set_vexpand(GTK_WIDGET(_stack), TRUE);
  gtk_box_append(GTK_BOX(pages), GTK_WIDGET(_stack));
  _surface = GTK_STACK(gtk_stack_new());
  gtk_stack_add_named(_surface, pages, "main");
  adw_toast_overlay_set_child(_toasts, GTK_WIDGET(_surface));
  adw_application_window_set_content(ADW_APPLICATION_WINDOW(_window), GTK_WIDGET(_toasts));
  gtk_stack_add_named(_stack, MakeLoadingPage(), "loading");
  buildChats();

  // Section calls: closing the chat window must leave an ongoing call alive.
  Connect<gboolean(GtkWindow *)>(_window, "close-request", [this](GtkWindow *) -> gboolean {
    if (!_accounts || !_accounts->activeCall() || Settings().background) return FALSE;
    gtk_widget_set_visible(_window, FALSE);
    return TRUE;
  });

  // Telegram shows the account as online while the window is in front, and only then.
  // The window itself, not _window: this comes while a window going to the background is destroyed too.
  Connect<void(GObject *, GParamSpec *)>(_window, "notify::is-active", [this](GObject *window, GParamSpec *) {
    const auto active = gtk_window_is_active(GTK_WINDOW(window));
    if (_session) _session->setOnline(active);
    // Out of sight it may stay for days: let it hold no more than it uses.
    if (!active) TrimMemorySoon();
    _memoryGuard->setForeground(active);
  });
  // Closing the window quits, TDLib closes its database and the process exits; or, when the app runs in the
  // background, releases the interface: messages, notifications and calls keep coming.
  Connect<gboolean(GtkWindow *)>(_window, "close-request", [this](GtkWindow *) -> gboolean {
    if (!Settings().background) return FALSE;
    // Not while GTK is handling the window's own signal.
    g_idle_add_once(+[](gpointer data) { static_cast<MainWindow *>(data)->closeToBackground(); }, this);
    return TRUE;
  });
  if (auto *call = _accounts ? _accounts->activeCall() : nullptr) call->setParentWindow(GTK_WINDOW(_window));
  setCallStatus(_callStatus);
  _memoryGuard->setForeground(true);
}

// A sidebar with the chat list and a content pane with the open chat. Collapses into one column on a phone.
void MainWindow::buildChats() {
  _split = ADW_NAVIGATION_SPLIT_VIEW(adw_navigation_split_view_new());
  adw_navigation_split_view_set_min_sidebar_width(_split, 300);
  adw_navigation_split_view_set_max_sidebar_width(_split, 400);
  _sidebarNav = ADW_NAVIGATION_VIEW(adw_navigation_view_new());
  // On quitting the window can go before the chats it shows: then they have nowhere to be removed from.
  g_object_add_weak_pointer(G_OBJECT(_sidebarNav), reinterpret_cast<gpointer *>(&_sidebarNav));
  adw_navigation_split_view_set_sidebar(_split, adw_navigation_page_new(GTK_WIDGET(_sidebarNav), "Contrail"));

  auto *placeholderView = adw_toolbar_view_new();
  auto *header = adw_header_bar_new();
  adw_header_bar_set_show_title(ADW_HEADER_BAR(header), FALSE);
  adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(placeholderView), header);
  auto *status = adw_status_page_new();
  adw_status_page_set_icon_name(ADW_STATUS_PAGE(status), "contrail-chats-symbolic");
  adw_status_page_set_title(ADW_STATUS_PAGE(status), Tr("lng_willbe_history").c_str());
  adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(placeholderView), status);
  _placeholder = placeholderView;
  // The page releases its child when a chat replaces it. Keep the empty view alive for Back.
  g_object_ref_sink(_placeholder);
  _contentPage = ADW_NAVIGATION_PAGE(adw_navigation_page_new(_placeholder, "Contrail"));
  adw_navigation_split_view_set_content(_split, _contentPage);
  gtk_stack_add_named(_stack, GTK_WIDGET(_split), "chats");

  auto *breakpoint = adw_breakpoint_new(adw_breakpoint_condition_parse("max-width: 600sp"));
  GValue collapsed = G_VALUE_INIT;
  g_value_init(&collapsed, G_TYPE_BOOLEAN);
  g_value_set_boolean(&collapsed, TRUE);
  adw_breakpoint_add_setter(breakpoint, G_OBJECT(_split), "collapsed", &collapsed);
  g_value_unset(&collapsed);
  adw_application_window_add_breakpoint(ADW_APPLICATION_WINDOW(_window), breakpoint);

  // Keep the chat's surfaces until the navigation animation finishes.
  Connect<void(GObject *, GParamSpec *)>(_split, "notify::show-content", [this](GObject *, GParamSpec *) {
    if (!_chat || !adw_navigation_split_view_get_collapsed(_split)) return;
    const auto leaving = !adw_navigation_split_view_get_show_content(_split);
    // Under the fullscreen viewer the page goes without an animation, and its "hidden" never comes.
    const auto animated = gtk_widget_get_mapped(GTK_WIDGET(_contentPage));
    _chat->setLeavingHistory(leaving);
    if (leaving && !animated) closeChatSoon();
  });
  Connect<void(AdwNavigationPage *)>(_contentPage, "hidden", [this](AdwNavigationPage *) {
    if (!adw_navigation_split_view_get_collapsed(_split) || adw_navigation_split_view_get_show_content(_split)) return;
    // The list page goes last right after this, and the chat page, now first, would be styled again in full in the
    // next frame (some 500 styles on the FLX1s+). A hidden widget isn't styled; closeChatSoon() shows it if it stays.
    if (_chat) gtk_widget_set_visible(_chat->widget(), FALSE);
    closeChatSoon();
  });
  Connect<void(AdwNavigationPage *)>(_contentPage, "shown", [](AdwNavigationPage *page) { PrepareShownPage(page); });
}

MainWindow::~MainWindow() {
  if (_stringsTimeout) g_source_remove(_stringsTimeout);
  if (_restartTimer) g_source_remove(_restartTimer);
  _tray = nullptr;
  clearChats();
  if (_callBar) g_object_remove_weak_pointer(G_OBJECT(_callBar), reinterpret_cast<gpointer *>(&_callBar));
  if (_sidebarNav) g_object_remove_weak_pointer(G_OBJECT(_sidebarNav), reinterpret_cast<gpointer *>(&_sidebarNav));
  if (_window) g_object_remove_weak_pointer(G_OBJECT(_window), reinterpret_cast<gpointer *>(&_window));
  if (_placeholder) g_object_unref(_placeholder);
}

void MainWindow::clearChats() {
  clearViews();
  _authorized = false;
  _notificationChat = std::nullopt;
  _player = nullptr;
  _store = nullptr;
}

// What shows the account goes; the store and what waits to be forwarded stay.
void MainWindow::clearViews() {
  // The retired views still refer to the current store. Finish their destruction before changing accounts.
  if (_teardownSource) g_source_remove(std::exchange(_teardownSource, 0));
  _retiredChats.clear();
  dropForwardPicker();
  // Quitting, GTK may have destroyed the window and its pages already.
  auto current = std::move(_chat);
  if (current && _window) adw_navigation_page_set_child(_contentPage, _placeholder);
  current.reset();
  // On a phone the next account starts at its chat list, not at the empty "select a chat" page (UX-088): its own
  // chat, if it had one open, comes back after this.
  if (_split && adw_navigation_split_view_get_collapsed(_split)) adw_navigation_split_view_set_show_content(_split, FALSE);
  // The stack emptied at once, without the animation of going back: a page in the stack (the chat list at its
  // bottom too) is only removed once it has been popped.
  if (_sidebarNav && _chatList) {
    adw_navigation_view_replace(_sidebarNav, nullptr, 0);
    adw_navigation_view_remove(_sidebarNav, _chatList->page());
  }
  _proxy = nullptr;
  _devices = nullptr;
  _privacy = nullptr;
  _settings = nullptr;
  _topics = nullptr;
  _archive = nullptr;
  _chatList = nullptr;
}

VoiceRecorder *MainWindow::recorder() {
  const auto context = accountContext();
  if (!context) return nullptr;
  if (!context->recorder) {
    context->recorder = std::make_unique<VoiceRecorder>(context->store);
    context->recorder->setSendFailed([] { ShowToast(Tr("lng_record_audio_problem")); });
  }
  return context->recorder.get();
}

AccountContext *MainWindow::accountContext() const {
  return _account ? &_account->context() : nullptr;
}

std::string MainWindow::activeAccountName() const {
  return _account && _accounts && _accounts->multipleReady() ? _account->name() : std::string();
}

void MainWindow::refreshAccountIdentity() {
  if (_chatList) _chatList->connectionChanged();
  if (_archive) _archive->connectionChanged();
  if (_chat) _chat->refreshAccountIdentity();
}

AudioPlayer *MainWindow::player() {
  if (!_player && _store) _player = std::make_unique<AudioPlayer>(*_store);
  return _player.get();
}

void MainWindow::present() {
  if (_restartTimer) {
    g_source_remove(_restartTimer);
    _restartTimer = 0;
  }
  if (!_window) {
    buildWindow();
    // Otherwise the window waits for the next state: a session that ended in the background starts again.
    if (_authorized) {
      showChats();
    } else if (_account && _account->databaseError()) {
      showDatabaseError(*_account->databaseError());
    }
  }
  gtk_window_present(GTK_WINDOW(_window));
}

void MainWindow::showToast(const std::string &text, const std::string &button, std::function<void()> clicked) {
  if (DebugMode()) g_message("toast: %s", text.c_str());
  if (!_toasts) return;
  auto *toast = adw_toast_new(text.c_str());
  // Errors from the server and bots' answers are plain text.
  adw_toast_set_use_markup(toast, FALSE);
  if (clicked) {
    adw_toast_set_button_label(toast, button.c_str());
    Connect<void(AdwToast *)>(toast, "button-clicked", [clicked = std::move(clicked)](AdwToast *) { clicked(); });
  }
  adw_toast_overlay_add_toast(_toasts, toast);
}

void MainWindow::searchChats(const std::string &query) {
  if (!_chatList || !_sidebarNav) return;
  adw_navigation_split_view_set_show_content(_split, FALSE);
  // As Back would: the archive or a group's topics go first.
  adw_navigation_view_pop_to_page(_sidebarNav, _chatList->page());
  _chatList->startSearch(query);
}

void MainWindow::detach() {
  if (_chatList) saveAccountPlace();
  _accountActionLifetime.reset();
  _confirmingAccountSwitch = false;
  if (_account) _pendingLink.clear();
  if (_stringsTimeout) g_source_remove(std::exchange(_stringsTimeout, 0));
  if (_window) {
    auto *dialogs = adw_application_window_get_dialogs(ADW_APPLICATION_WINDOW(_window));
    for (auto index = g_list_model_get_n_items(dialogs); index > 0; --index) {
      if (auto *dialog = static_cast<AdwDialog *>(g_list_model_get_item(dialogs, index - 1))) {
        adw_dialog_force_close(dialog);
        g_object_unref(dialog);
      }
    }
    g_object_unref(dialogs);
  }
  if (_login && _stack) gtk_stack_remove(_stack, _login->widget());
  _login = nullptr;
  clearChats();
  ReleaseAvatars();
  _sessionLifetime.reset();
  _session = nullptr;
  _store = nullptr;
  _account = nullptr;
}

void MainWindow::attach(Account &account, const std::string &language) {
  detach();
  _account = &account;
  _session = &account.session();
  _store = &account.store();
  // The card of a person calls too, as in 0.3.1.
  SetProfileCallHandler([this](Td::UserId user, bool video) { startCall(user, video); });
  _language = language;
  _stringsAsked = false;
  _stringsReady = false;
  _loginShown = false;
  _login = nullptr;
  if (_stack) gtk_stack_set_visible_child_name(_stack, "loading");
  if (account.databaseError()) {
    showDatabaseError(*account.databaseError());
    return;
  }
  // An account that has been running: its state won't come by itself.
  if (account.state()) {
    _session->client().send(api::make_object<api::getAuthorizationState>(),
                            [this](Td::ObjectPtr object) {
                              if (object && object->get_id() != api::error::ID) {
                                authorization(static_cast<api::AuthorizationState &>(*object));
                              }
                            },
                            _sessionLifetime);
  }
}

void MainWindow::showAccount(int slot) {
  if (_accounts) _accounts->switchTo(slot);
}

void MainWindow::openAccountChat(int slot, Td::ChatId chat, std::int32_t topic, std::int64_t message) {
  if (!_accounts) return;
  _accounts->switchTo(slot, [this, chat, topic, message] {
    if (!_chatList || !_authorized) {
      _notificationChat = SavedChat{chat, topic, message};
    } else if (topic) {
      openTopic(chat, topic, message);
    } else {
      openChat(chat, message);
    }
  });
}

bool MainWindow::confirmAccountSwitch(std::function<void()> confirmed) {
  if (_confirmingAccountSwitch) return true;
  const auto context = accountContext();
  if (!context || !context->recorder || !context->recorder->active()) return false;
  present();
  if (!_window) return true;
  const auto title = Tr("contrail_discard_voice_title");
  const auto body = Tr("contrail_discard_voice_body");
  auto *dialog = ADW_ALERT_DIALOG(adw_alert_dialog_new(title.c_str(), body.c_str()));
  adw_alert_dialog_add_responses(dialog, "cancel", Tr("lng_cancel").c_str(),
                               "discard", Tr("lng_box_delete").c_str(), nullptr);
  adw_alert_dialog_set_response_appearance(dialog, "discard", ADW_RESPONSE_DESTRUCTIVE);
  adw_alert_dialog_set_default_response(dialog, "cancel");
  adw_alert_dialog_set_close_response(dialog, "cancel");
  const auto attachment = _accountActionLifetime.token();
  _confirmingAccountSwitch = true;
  Connect<void(AdwDialog *)>(dialog, "closed", [this, attachment](AdwDialog *) {
    if (!attachment.expired()) _confirmingAccountSwitch = false;
  });
  Connect<void(AdwAlertDialog *, const char *)>(dialog, "response",
      [attachment, confirmed = std::move(confirmed)](AdwAlertDialog *, const char *response) {
    if (!attachment.expired() && g_strcmp0(response, "discard") == 0) confirmed();
  });
  adw_dialog_present(ADW_DIALOG(dialog), _window);
  return true;
}

void MainWindow::discardAccountRecording() {
  if (const auto context = accountContext(); context && context->recorder && context->recorder->active()) {
    context->recorder->finish(false);
  }
}

Notifier *MainWindow::notifier() const {
  return _account ? _account->notifier() : nullptr;
}

NetworkWatch *MainWindow::networkWatch() const {
  return _account ? _account->networkWatch() : nullptr;
}

void MainWindow::stringsReady() {
  if (_stringsTimeout) {
    g_source_remove(_stringsTimeout);
    _stringsTimeout = 0;
  }
  if (_stringsReady) return;
  _stringsReady = true;
  // The state that came in the meantime waited for this.
  _session->client().send(api::make_object<api::getAuthorizationState>(),
                          [this](Td::ObjectPtr object) {
                            if (object && object->get_id() != api::error::ID) {
                              authorization(static_cast<api::AuthorizationState &>(*object));
                            }
                          },
                          _sessionLifetime);
}

void MainWindow::authorization(api::AuthorizationState &state) {
  // The first state after the parameters: TDLib knows the language pack's options now.
  if (!_stringsAsked) {
    _stringsAsked = true;
    LoadStrings(_session->client(), _sessionLifetime, _language, [this] { stringsReady(); });
    if (!_stringsReady) {
      _stringsTimeout = g_timeout_add_once(kStringsTimeoutMs, +[](gpointer data) {
        auto *window = static_cast<MainWindow *>(data);
        window->_stringsTimeout = 0;
        window->stringsReady();
      }, this);
    }
  }
  if (!_stringsReady) return;
  if (_authorized && state.get_id() != api::authorizationStateReady::ID) _accountActionLifetime.reset();
  _authorized = state.get_id() == api::authorizationStateReady::ID;
  // Started again in the background: the chat the window comes back to is known before the chats are loaded.
  if (_authorized && !_window) {
    const auto &saved = accountContext()->saved;
    if (saved && !_store->chat(saved->chat)) _session->client().send(api::make_object<api::getChat>(saved->chat));
  }
  if (!_window) {
    // Without the window only signing in again needs it back: Telegram ended the session in the background.
    if (_authorized || state.get_id() == api::authorizationStateLoggingOut::ID
        || state.get_id() == api::authorizationStateClosing::ID || state.get_id() == api::authorizationStateClosed::ID) {
      return;
    }
    buildWindow();
    gtk_window_present(GTK_WINDOW(_window));
  }
  switch (state.get_id()) {
    case api::authorizationStateWaitPhoneNumber::ID:
    case api::authorizationStateWaitCode::ID:
    case api::authorizationStateWaitEmailAddress::ID:
    case api::authorizationStateWaitEmailCode::ID:
    case api::authorizationStateWaitPassword::ID:
    case api::authorizationStateWaitRegistration::ID:
    case api::authorizationStateWaitPremiumPurchase::ID:
      showLogin(state);
      break;
    case api::authorizationStateReady::ID:
      ForgetSignedInBeforeTdlib();
      showChats();
      break;
    case api::authorizationStateLoggingOut::ID:
    case api::authorizationStateClosing::ID:
    case api::authorizationStateClosed::ID:
      gtk_stack_set_visible_child_name(_stack, "loading");
      break;
    default: break;
  }
}

void MainWindow::showLogin(api::AuthorizationState &state) {
  if (!_login) {
    _login = std::make_unique<LoginView>(*_session, *_store);
    // Another account added: the sign-in can be given up for the one before.
    if (_accounts && _accounts->canCancelLogin()) _login->setCancel([this] { _accounts->cancelLogin(); });
    if (auto *old = gtk_stack_get_child_by_name(_stack, "login")) gtk_stack_remove(_stack, old);
    gtk_stack_add_named(_stack, _login->widget(), "login");
  }
  _loginShown = true;
  _login->show(state);
  gtk_stack_set_visible_child_name(_stack, "login");
  offerLinkToLogin();
}

void MainWindow::offerLinkToLogin() {
  if (!_login || !_session || _pendingLink.empty()) return;
  auto link = std::exchange(_pendingLink, std::string());
  // TDLib reads links before the sign-in too.
  _session->client().send(api::make_object<api::getInternalLinkType>(link), [this, link](Td::ObjectPtr object) {
    if (object && object->get_id() == api::internalLinkTypeProxy::ID && _login) {
      _login->confirmProxy(std::move(static_cast<api::internalLinkTypeProxy &>(*object).proxy_));
    } else if (_authorized && _chatList) {
      openLinkWhenReady(link);
    } else if (_pendingLink.empty()) {
      _pendingLink = link;
    }
  }, _sessionLifetime);
}

void MainWindow::showChats() {
  const auto first = !_chatList;
  if (first) {
    _chatList = std::make_unique<ChatList>(*_store, Td::ListKind::Main, *this);
    adw_navigation_view_add(_sidebarNav, _chatList->page());
    _store->loadMore(Td::ListKind::Main);
    // Starting, TDLib reads its database and frees most of what it read: 14 MiB on the phone. The first page of
    // chats is there within seconds; this waits for the rest of the start to be over.
    TrimMemorySoon(kTrimAfterStartMs);
  }
  gtk_stack_set_visible_child_name(_stack, "chats");
  if (_login) {
    gtk_stack_remove(_stack, _login->widget());
    _login = nullptr;
  }
  if (_loginShown) {
    _loginShown = false;
    warnAboutConfirmation();
  }
  if (!_pendingLink.empty()) openLinkWhenReady(std::exchange(_pendingLink, std::string()));
  if (auto link = std::exchange(accountContext()->pendingLink, {}); !link.empty()) OpenTelegramLink(link);
  if (const auto chat = std::exchange(_notificationChat, std::nullopt)) {
    openAccountChat(_accounts->activeSlot(), chat->chat, chat->topic, chat->message);
  } else if (first) {
    restoreChat();
  }
}

void MainWindow::setCurrent(Td::ChatId chat, std::int32_t topic) {
  // The chat list marks the group of an open topic.
  if (_chatList) _chatList->setCurrent(chat);
  if (_archive) _archive->setCurrent(chat);
  if (_topics) _topics->setCurrent(_topics->chat() == chat ? topic : 0);
}

Td::ChatId MainWindow::currentChat() const {
  return _chat ? _chat->chat() : 0;
}

std::int32_t MainWindow::currentTopic() const {
  return _chat ? _chat->topic() : 0;
}

void MainWindow::openChat(const AccountContext &context, Td::ChatId chat, std::int64_t showAt) {
  if (&context == accountContext()) openChat(chat, showAt);
}

void MainWindow::openTopic(const AccountContext &context, Td::ChatId chat, std::int32_t topic, std::int64_t showAt) {
  if (&context == accountContext()) openTopic(chat, topic, showAt);
}

void MainWindow::openChat(Td::ChatId chat, std::int64_t showAt) {
  if (!_store || !_window) return;
  const auto known = _store->chat(chat);
  if (!known) return;
  if (known->forum) {
    // Messages of a group with topics are written and read in their topics.
    if (!showAt) {
      openForum(chat);
      return;
    }
    _store->client().request<api::message>(
        api::make_object<api::getMessage>(chat, showAt), _sessionLifetime,
        [this, chat, showAt](api::message &message) {
          if (const auto topic = Td::MessageTopic(message)) openTopic(chat, topic, showAt);
          else openForum(chat);
        },
        [this, chat](api::error &) { openForum(chat); });
    return;
  }
  if (_chat && _chat->chat() == chat && !_chat->topic()) {
    if (showAt) _chat->showAt(showAt);
  } else {
    auto old = std::move(_chat);
    _chat = std::make_unique<ChatView>(*_store, chat, *this, showAt);
    adw_navigation_page_set_child(_contentPage, _chat->widget());
    adw_navigation_page_set_title(_contentPage, known->title.c_str());
    retireChat(std::move(old));
  }
  setCurrent(chat, 0);
  adw_navigation_split_view_set_show_content(_split, TRUE);
}

void MainWindow::openTopic(Td::ChatId chat, std::int32_t topic, std::int64_t showAt) {
  if (!_store || !_window || !_store->chat(chat) || !topic) return;
  // A topic opened from a link or a message elsewhere: Back on a phone leads to the other topics.
  if (!_topics || _topics->chat() != chat) openForum(chat);
  if (_chat && _chat->chat() == chat && _chat->topic() == topic) {
    if (showAt) _chat->showAt(showAt);
  } else {
    auto old = std::move(_chat);
    _chat = std::make_unique<ChatView>(*_store, chat, *this, showAt, topic);
    adw_navigation_page_set_child(_contentPage, _chat->widget());
    const auto known = _store->topic(chat, topic);
    adw_navigation_page_set_title(_contentPage, known ? known->row.title.c_str() : _store->chat(chat)->title.c_str());
    retireChat(std::move(old));
  }
  setCurrent(chat, topic);
  adw_navigation_split_view_set_show_content(_split, TRUE);
}

void MainWindow::openForum(Td::ChatId chat) {
  if (!_store || !_chatList || !_window) return;
  adw_navigation_split_view_set_show_content(_split, FALSE);
  if (_topics && _topics->chat() == chat) {
    if (adw_navigation_view_find_page(_sidebarNav, "forum")) {
      adw_navigation_view_pop_to_page(_sidebarNav, _topics->page());
    } else {
      adw_navigation_view_push(_sidebarNav, _topics->page());
    }
    return;
  }
  if (_topics) {
    // Another group's topics: these take their place.
    if (adw_navigation_view_find_page(_sidebarNav, "forum")) {
      adw_navigation_view_pop_to_page(_sidebarNav, _topics->page());
      adw_navigation_view_pop(_sidebarNav);
    }
    _topics = nullptr;
  }
  _topics = std::make_unique<TopicList>(*_store, chat, *this);
  _topics->setCurrent(currentChat() == chat ? currentTopic() : 0);
  adw_navigation_view_push(_sidebarNav, _topics->page());
  // Back from the topics: they go, unless they come back at once (a topic of the same group opened).
  Connect<void(AdwNavigationPage *)>(_topics->page(), "hidden", [this](AdwNavigationPage *) {
    g_idle_add_once(+[](gpointer data) {
      auto *self = static_cast<MainWindow *>(data);
      if (self->_topics && self->_sidebarNav
          && adw_navigation_view_find_page(self->_sidebarNav, "forum") != self->_topics->page()) {
        self->_topics = nullptr;
      }
    }, this);
  });
}

void MainWindow::closeForum(Td::ChatId chat) {
  if (!_window) return;
  if (currentChat() == chat && currentTopic()) {
    closeChat();
    adw_navigation_split_view_set_show_content(_split, FALSE);
  }
  if (!_topics || _topics->chat() != chat) return;
  if (_sidebarNav && adw_navigation_view_find_page(_sidebarNav, "forum") == _topics->page()) {
    adw_navigation_view_pop_to_page(_sidebarNav, _topics->page());
    adw_navigation_view_pop(_sidebarNav);
  }
  _topics = nullptr;
}

// Back on a phone: the chat goes once the window settles. A topic opened from elsewhere passes through the forum's
// topics (show-content off, then on again), and the page's "hidden" can come in between: checked again when idle,
// the new chat stays.
void MainWindow::closeChatSoon() {
  g_idle_add_once(+[](gpointer data) {
    auto *self = static_cast<MainWindow *>(data);
    if (self->_split && adw_navigation_split_view_get_collapsed(self->_split)
        && !adw_navigation_split_view_get_show_content(self->_split)) {
      self->closeChat();
    } else if (self->_chat) {
      gtk_widget_set_visible(self->_chat->widget(), TRUE);
    }
  }, this);
}

void MainWindow::closeChat() {
  if (!_chat) return;
  auto old = std::move(_chat);
  adw_navigation_page_set_child(_contentPage, _placeholder);
  adw_navigation_page_set_title(_contentPage, "Contrail");
  setCurrent(0, 0);
  retireChat(std::move(old));
}

void MainWindow::retireChat(std::unique_ptr<ChatView> chat) {
  if (!chat) return;
  chat->stopHistory();
  _retiredChats.push_back(std::move(chat));
  if (_teardownSource) return;
  _teardownSource = g_idle_add_full(G_PRIORITY_LOW, +[](gpointer data) -> gboolean {
    auto *self = static_cast<MainWindow *>(data);
    if (self->_retiredChats.front()->releaseHistorySlice()) self->_retiredChats.pop_front();
    if (!self->_retiredChats.empty()) return G_SOURCE_CONTINUE;
    self->_teardownSource = 0;
    TrimMemorySoon();
    return G_SOURCE_REMOVE;
  }, this, nullptr);
}

void MainWindow::openArchive() {
  if (!_store || !_window) return;
  adw_navigation_split_view_set_show_content(_split, FALSE);
  if (!_archive) {
    _archive = std::make_unique<ChatList>(*_store, Td::ListKind::Archive, *this);
    _store->loadMore(Td::ListKind::Archive);
  }
  adw_navigation_view_push(_sidebarNav, _archive->page());
}

void MainWindow::warnAboutConfirmation() {
  AlertInWindow(_window, Tr("contrail_login_confirm_title"), Tr("contrail_login_confirm_body"));
}

void MainWindow::showSessionLost() {
  present();
  AlertInWindow(_window, Tr("contrail_session_lost_title"), Tr("contrail_session_lost_body"));
}

void MainWindow::showForwardPicker(ForwardDraft draft) {
  if (!_store || !_window || draft.ids.empty()) return;
  dropForwardPicker();
  _forwardPicker = std::make_unique<ForwardPicker>(*_store, *this, std::move(draft));
  _forwardPicker->present();
}

// Not from inside the dialog's own signal.
void MainWindow::forwardPickerClosed() {
  if (_forwardPickerSource) return;
  _forwardPickerSource = g_idle_add_once(+[](gpointer data) {
    auto *self = static_cast<MainWindow *>(data);
    self->_forwardPickerSource = 0;
    self->_forwardPicker = nullptr;
  }, this);
}

void MainWindow::dropForwardPicker() {
  if (_forwardPickerSource) g_source_remove(std::exchange(_forwardPickerSource, 0));
  _forwardPicker = nullptr;
}

const ForwardDraft *MainWindow::forwardDraft(Td::ChatId chat, std::int32_t topic) const {
  const auto context = accountContext();
  if (!context) return nullptr;
  const auto it = context->forwardDrafts.find({chat, topic});
  return it == context->forwardDrafts.end() ? nullptr : &it->second;
}

void MainWindow::setForwardDraft(Td::ChatId chat, std::int32_t topic, ForwardDraft draft) {
  const auto context = accountContext();
  if (!context) return;
  if (draft.ids.empty()) {
    context->forwardDrafts.erase({chat, topic});
  } else {
    context->forwardDrafts[{chat, topic}] = std::move(draft);
  }
  if (_chat && _chat->chat() == chat && _chat->topic() == topic) _chat->forwardChanged();
}

void MainWindow::debugOpenChat(int index) {
  if (_chatList) _chatList->openRow(index);
}

void MainWindow::showMediaPage(GtkWidget *page) {
  if (!_window) return;
  gtk_stack_add_child(_surface, page);
  gtk_stack_set_visible_child(_surface, page);
  _wasFullscreen = gtk_window_is_fullscreen(GTK_WINDOW(_window));
  if (!_wasFullscreen) gtk_window_fullscreen(GTK_WINDOW(_window));
  gtk_widget_grab_focus(page);
}

void MainWindow::hideMediaPage(GtkWidget *page) {
  if (!_window || gtk_widget_get_parent(page) != GTK_WIDGET(_surface)) return;
  gtk_stack_set_visible_child_name(_surface, "main");
  if (!_wasFullscreen) gtk_window_unfullscreen(GTK_WINDOW(_window));
  gtk_stack_remove(_surface, page);
}

void MainWindow::debugOpenTopic(int index) {
  if (_topics) _topics->openRow(index);
}

void MainWindow::debugBack() {
  if (!_window) return;
  if (_login) {
    _login->debugBack();
    return;
  }
  if (adw_navigation_split_view_get_show_content(_split) && adw_navigation_split_view_get_collapsed(_split)) {
    adw_navigation_split_view_set_show_content(_split, FALSE);
  } else {
    adw_navigation_view_pop(_sidebarNav);
  }
}

void MainWindow::debugLogin(const std::string &step, const std::string &value) {
  if (_login) _login->debugSubmit(step, value);
  else if (step == "state") g_message("login: none");
}

void MainWindow::debugRetryDatabase() {
  if (_dbErrorRetry) g_signal_emit_by_name(_dbErrorRetry, "clicked");
  else if (_account) _account->retryDatabaseOpen();
}

void MainWindow::buildDatabaseError() {
  if (_dbErrorPage || !_stack) return;
  auto *view = adw_toolbar_view_new();
  auto *header = adw_header_bar_new();
  adw_header_bar_set_show_title(ADW_HEADER_BAR(header), FALSE);
  adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), header);

  auto *status = ADW_STATUS_PAGE(adw_status_page_new());
  _dbErrorRetry = gtk_button_new_with_label(Tr("contrail_db_retry").c_str());
  gtk_widget_add_css_class(_dbErrorRetry, "suggested-action");
  gtk_widget_add_css_class(_dbErrorRetry, "pill");
  gtk_widget_set_halign(_dbErrorRetry, GTK_ALIGN_CENTER);
  OnClicked(_dbErrorRetry, [this] {
    if (_stack) gtk_stack_set_visible_child_name(_stack, "loading");
    if (_account) _account->retryDatabaseOpen();
  });
  adw_status_page_set_child(status, _dbErrorRetry);
  adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), GTK_WIDGET(status));
  _dbErrorPage = status;
  gtk_stack_add_named(_stack, view, "db-error");
}

void MainWindow::showDatabaseError(Td::DatabaseError error) {
  if (!_window) {
    buildWindow();
    gtk_window_present(GTK_WINDOW(_window));
  }
  buildDatabaseError();
  const char *icon = "changes-prevent-symbolic";
  const char *title = "contrail_db_open_failed_title";
  const char *desc = "contrail_db_open_failed_desc";
  switch (error) {
    case Td::DatabaseError::WrongKey:
      title = "contrail_db_wrong_key_title";
      desc = "contrail_db_wrong_key_desc";
      break;
    case Td::DatabaseError::KeyMissing:
      title = "contrail_db_missing_key_title";
      desc = "contrail_db_missing_key_desc";
      break;
    case Td::DatabaseError::KeyringLocked:
      title = "contrail_db_locked_title";
      desc = "contrail_db_locked_desc";
      break;
    case Td::DatabaseError::OpenFailed:
      icon = "dialog-error-symbolic";
      break;
  }
  adw_status_page_set_icon_name(_dbErrorPage, icon);
  adw_status_page_set_title(_dbErrorPage, Tr(title).c_str());
  adw_status_page_set_description(_dbErrorPage, Tr(desc).c_str());
  gtk_stack_set_visible_child_name(_stack, "db-error");
}

// --- Settings and the app in the background -------------------------------------------------------------

void MainWindow::openSettings() {
  if (!_store || !_chatList || !_window) return;
  adw_navigation_split_view_set_show_content(_split, FALSE);
  if (_settings) {
    if (adw_navigation_view_find_page(_sidebarNav, "settings")) {
      adw_navigation_view_pop_to_page(_sidebarNav, _settings->page());
    } else {
      adw_navigation_view_push(_sidebarNav, _settings->page());
    }
    return;
  }
  _settings = std::make_unique<SettingsView>(*_store, *this);
  adw_navigation_view_push(_sidebarNav, _settings->page());
  // Back from the settings: they go. A sidebar page is also hidden when a chat covers it on a phone, so only once
  // it has left the navigation stack.
  Connect<void(AdwNavigationPage *)>(_settings->page(), "hidden", [this](AdwNavigationPage *) {
    g_idle_add_once(+[](gpointer data) {
      auto *self = static_cast<MainWindow *>(data);
      if (self->_settings && self->_sidebarNav
          && adw_navigation_view_find_page(self->_sidebarNav, "settings") != self->_settings->page()) {
        self->_settings = nullptr;
      }
    }, this);
  });
}

ProxyView *MainWindow::proxyView() const {
  if (_login) return _login->proxyView();
  return _proxy.get();
}

void MainWindow::openProxy() {
  if (_login && _window) {
    _login->openProxy();
    return;
  }
  if (!_store || !_settings || !_window) return;
  if (!_proxy) {
    _proxy = std::make_unique<ProxyView>(*_store);
    Connect<void(AdwNavigationPage *)>(_proxy->page(), "hidden", [this](AdwNavigationPage *) {
      g_idle_add_once(+[](gpointer data) {
        auto *self = static_cast<MainWindow *>(data);
        if (self->_proxy && self->_sidebarNav
            && adw_navigation_view_find_page(self->_sidebarNav, "proxy") != self->_proxy->page()) {
          self->_proxy = nullptr;
        }
      }, this);
    });
  }
  adw_navigation_split_view_set_show_content(_split, FALSE);
  if (adw_navigation_view_find_page(_sidebarNav, "proxy")) {
    adw_navigation_view_pop_to_page(_sidebarNav, _proxy->page());
  } else {
    adw_navigation_view_push(_sidebarNav, _proxy->page());
  }
}

PrivacyView *MainWindow::privacyView() const {
  return _privacy.get();
}

void MainWindow::openPrivacy() {
  if (!_store || !_settings || !_window) return;
  if (!_privacy) {
    _privacy = std::make_unique<PrivacyView>(*_store);
    Connect<void(AdwNavigationPage *)>(_privacy->page(), "hidden", [this](AdwNavigationPage *) {
      g_idle_add_once(+[](gpointer data) {
        auto *self = static_cast<MainWindow *>(data);
        if (self->_privacy && self->_sidebarNav
            && adw_navigation_view_find_page(self->_sidebarNav, "privacy") != self->_privacy->page()) {
          self->_privacy = nullptr;
        }
      }, this);
    });
  } else {
    _privacy->reload();
  }
  adw_navigation_split_view_set_show_content(_split, FALSE);
  if (adw_navigation_view_find_page(_sidebarNav, "privacy")) {
    adw_navigation_view_pop_to_page(_sidebarNav, _privacy->page());
  } else {
    adw_navigation_view_push(_sidebarNav, _privacy->page());
  }
}

DevicesView *MainWindow::devicesView() const {
  return _devices.get();
}

void MainWindow::openDevices() {
  if (!_store || !_settings || !_window) return;
  if (!_devices) {
    _devices = std::make_unique<DevicesView>(*_store);
    Connect<void(AdwNavigationPage *)>(_devices->page(), "hidden", [this](AdwNavigationPage *) {
      g_idle_add_once(+[](gpointer data) {
        auto *self = static_cast<MainWindow *>(data);
        if (self->_devices && self->_sidebarNav
            && adw_navigation_view_find_page(self->_sidebarNav, "devices") != self->_devices->page()) {
          self->_devices = nullptr;
        }
      }, this);
    });
  } else {
    _devices->reload();
  }
  adw_navigation_split_view_set_show_content(_split, FALSE);
  if (adw_navigation_view_find_page(_sidebarNav, "devices")) {
    adw_navigation_view_pop_to_page(_sidebarNav, _devices->page());
  } else {
    adw_navigation_view_push(_sidebarNav, _devices->page());
  }
}

bool MainWindow::isActive() const {
  return _window && gtk_widget_get_visible(_window) && gtk_window_is_active(GTK_WINDOW(_window));
}

void MainWindow::backgroundChanged() {
  const auto background = Settings().background;
  if (!background) {
    _tray = nullptr;
    // Nothing would bring a hidden window back; and without one the app would quit as soon as it lets go.
    if (!_window || !gtk_widget_get_visible(_window)) present();
    if (_held) {
      _held = false;
      g_application_release(G_APPLICATION(_application));
    }
    return;
  }
  if (!_held) {
    _held = true;
    g_application_hold(G_APPLICATION(_application));
  }
  if (_tray) return;
  // Not within the D-Bus call that asks for it: quitting destroys the icon.
  _tray = std::make_unique<TrayIcon>(TrayIcon::Callbacks{
      .toggle = [this] {
        g_idle_add_once(+[](gpointer data) {
          auto *self = static_cast<MainWindow *>(data);
          if (self->isActive()) self->closeToBackground();
          else self->present();
        }, this);
      },
      .open = [this] {
        g_idle_add_once(+[](gpointer data) { static_cast<MainWindow *>(data)->present(); }, this);
      },
      .quit = [this] {
        g_idle_add_once(+[](gpointer data) {
          g_application_quit(G_APPLICATION(static_cast<MainWindow *>(data)->_application));
        }, this);
      },
  });
  updateTray();
}

void MainWindow::updateTray() {
  if (_tray) _tray->setUnread(_accounts ? _accounts->unreadTotal() : 0);
}

void MainWindow::closeToBackground() {
  if (!_window) return;
  if (!_authorized) {
    gtk_widget_set_visible(_window, FALSE);
    return;
  }
  releaseWindow();
}

void MainWindow::releaseWindow() {
  activeTouches.clear();
  _confirmingAccountSwitch = false;
  saveAccountPlace();
  clearViews();
  if (auto *call = _accounts ? _accounts->activeCall() : nullptr) call->setParentWindow(nullptr);
  if (_callBar) g_object_remove_weak_pointer(G_OBJECT(_callBar), reinterpret_cast<gpointer *>(&_callBar));
  _callBar = nullptr;
  if (_sidebarNav) g_object_remove_weak_pointer(G_OBJECT(_sidebarNav), reinterpret_cast<gpointer *>(&_sidebarNav));
  _sidebarNav = nullptr;
  auto *window = std::exchange(_window, nullptr);
  g_object_remove_weak_pointer(G_OBJECT(window), reinterpret_cast<gpointer *>(&_window));
  gtk_window_destroy(GTK_WINDOW(window));
  _toasts = nullptr;
  _callBar = nullptr;
  _stack = nullptr;
  _surface = nullptr;
  _split = nullptr;
  _contentPage = nullptr;
  _dbErrorPage = nullptr;
  _dbErrorRetry = nullptr;
  g_object_unref(std::exchange(_placeholder, nullptr));
  if (_session) _session->setOnline(false);
  _memoryGuard->setForeground(false);
  // The pictures only the interface showed; the window's own memory goes once GTK has finalized it.
  ReleaseAvatars();
  TrimMemorySoon(3000);
  g_message("background: the window is released");
  scheduleRestart(kRestartAfterSeconds);
}

// GTK keeps the GPU's driver from the first window on until the process ends: on the FLX1s eleven of its 22 threads
// in the background were the driver's (mali-*, ged-swd), with its libraries and memory. Nothing in GTK lets it go, so
// a minute after the window has gone, when nothing runs that a restart would cut, the process closes TDLib and
// starts itself again without the window. Opening the app then builds it as after any closing.
void MainWindow::scheduleRestart(int seconds) {
  if (_restartTimer) g_source_remove(_restartTimer);
  _restartTimer = g_timeout_add_seconds_once(seconds, +[](gpointer data) {
    auto *self = static_cast<MainWindow *>(data);
    self->_restartTimer = 0;
    self->restartIfIdle();
  }, this);
}

const char *MainWindow::restartBlocker() const {
  const auto chosen = g_getenv("CONTRAIL_BACKGROUND_RESTART");
  // The scenario's account lives in the process: it would start from the beginning.
  if (chosen ? std::string(chosen) == "0" : ScenarioMode()) return "off";
  if (_window) return "window";
  if (!Settings().background) return "foreground";
  if (!SurfacesUsed()) return "no-gpu";
  if (_account && _account->databaseError()) return "database-error";
  if (!_authorized || !_store) return "signing-in";
  if (_accounts && _accounts->activeCall()) return "call";
  if (const auto context = accountContext(); context && context->recorder && context->recorder->active()) return "recording";
  if (_player) {
    const auto status = _player->state().status;
    if (status == AudioPlayer::Status::Playing || status == AudioPlayer::Status::Loading) return "playing";
  }
  // Every account's files and notifications, not only the shown one's.
  return _accounts ? _accounts->restartBlocker() : nullptr;
}

void MainWindow::restartIfIdle() {
  const auto blocker = restartBlocker();
  if (!blocker) {
    auto chat = std::string();
    if (const auto context = accountContext(); context && context->saved) {
      const auto &saved = *context->saved;
      chat = std::to_string(saved.chat) + ' ' + std::to_string(saved.topic) + ' ' + std::to_string(saved.message)
          + ' ' + std::to_string(saved.y);
    }
    RestartWithoutWindow(chat, _accounts ? _accounts->handOverNotifications() : std::string());
    return;
  }
  const auto blocking = std::string(blocker);
  // These don't change by themselves: the next closing of the window checks again.
  if (blocking == "off" || blocking == "window" || blocking == "foreground" || blocking == "no-gpu") return;
  scheduleRestart(kRestartRetrySeconds);
}

void MainWindow::startWithoutWindow(const std::string &chat) {
  auto saved = SavedChat();
  auto topic = 0;
  auto message = 0LL;
  auto id = 0LL;
  if (std::sscanf(chat.c_str(), "%lld %d %lld %lf", &id, &topic, &message, &saved.y) == 4) {
    saved.chat = id;
    saved.topic = topic;
    saved.message = message;
  }
  // Before anything was shown: the chats come with TDLib and wait for the window.
  releaseWindow();
  if (auto *context = accountContext()) context->saved = saved.chat ? std::optional(saved) : std::nullopt;
  g_message("background: started again without the window");
}

void MainWindow::debugRestart() {
  const auto blocker = restartBlocker();
  g_message("bg: restart=%s", blocker ? blocker : "now");
  if (!blocker) restartIfIdle();
}

// Opening the app again comes back to the chat it had, as after closing the window in 0.3.1.
void MainWindow::saveAccountPlace() {
  if (const auto context = accountContext()) {
    if (_chat) {
      const auto place = _chat->place();
      context->saved = SavedChat{currentChat(), currentTopic(), place.message, place.y};
      if (auto draft = _chat->takeAttachmentDraft()) {
        context->attachDrafts[{currentChat(), currentTopic()}] = std::move(*draft);
      }
    } else {
      context->saved.reset();
    }
  }
}

void MainWindow::restoreChat() {
  const auto context = accountContext();
  if (!context) return;
  const auto saved = std::exchange(context->saved, std::nullopt);
  if (!saved || !saved->chat || !_store || !_store->chat(saved->chat)) return;
  if (saved->topic) {
    // A topic opens at the message that was on top: its history is the topic's, not the group's.
    openTopic(*context, saved->chat, saved->topic);
  } else {
    openChat(*context, saved->chat);
  }
  if (_chat && _chat->chat() == saved->chat && _chat->topic() == saved->topic) {
    _chat->restorePlace({saved->message, saved->y});
    if (auto draft = context->attachDrafts.extract({saved->chat, saved->topic}); !draft.empty()) {
      _chat->restoreAttachmentDraft(std::move(draft.mapped()));
    }
  }
}

void MainWindow::releaseMemory(MemoryLevel level) {
  if (level == MemoryLevel::Critical && _window && Settings().background && !isActive()
      && !adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(_window))) {
    closeToBackground();
  } else {
    ReleaseAvatars();
  }
  TrimMemorySoon(0);
}

void MainWindow::openLinkWhenReady(const std::string &link) {
  if (!IsTelegramLink(link)) return;
  if (!_authorized || !_chatList) {
    // Only the last one: a link given while signing in waits for the chats, unless it is a proxy's.
    _pendingLink = link;
    offerLinkToLogin();
    return;
  }
  if (!_accounts || !_accounts->multipleReady()) {
    OpenTelegramLink(link);
    return;
  }
  auto *dialog = ADW_ALERT_DIALOG(adw_alert_dialog_new(Tr("contrail_open_link_account").c_str(), nullptr));
  auto choices = std::map<std::string, std::pair<int, std::weak_ptr<void>>>();
  for (const auto &account : _accounts->all()) {
    if (!account->ready()) continue;
    const auto id = std::to_string(account->slot());
    const auto name = account->name();
    if (name.empty()) continue;
    adw_alert_dialog_add_response(dialog, id.c_str(), name.c_str());
    choices.emplace(id, std::pair(account->slot(), account->context().asyncLifetime.token()));
  }
  adw_alert_dialog_add_response(dialog, "cancel", Tr("lng_cancel").c_str());
  adw_alert_dialog_set_close_response(dialog, "cancel");
  Connect<void(AdwAlertDialog *, const char *)>(dialog, "response",
      [this, link, choices = std::move(choices)](AdwAlertDialog *, const char *response) {
        const auto choice = choices.find(response);
        if (choice == choices.end() || choice->second.second.expired() || !_accounts) return;
        _accounts->switchTo(choice->second.first, [this, link] {
          if (_authorized && _chatList) OpenTelegramLink(link);
          else if (const auto context = accountContext()) context->pendingLink = link;
        });
      });
  adw_dialog_present(ADW_DIALOG(dialog), _window);
}

}  // namespace Contrail

// Section calls: shared window hooks kept together for the TDLib migration.
namespace Contrail {
void MainWindow::startCall(Td::UserId user, bool video) {
  if (auto *call = _accounts ? _accounts->activeCall() : nullptr) call->present();
  else if (_account) _account->callView().start(user, video);
}
void MainWindow::setCallStatus(const std::string &text) {
  _callStatus = text;
  if (!_callBar) return;
  adw_banner_set_button_label(ADW_BANNER(_callBar), Tr("lng_call_box_title").c_str());
  adw_banner_set_title(ADW_BANNER(_callBar), text.c_str());
  adw_banner_set_revealed(ADW_BANNER(_callBar), !text.empty());
}
void MainWindow::debugCall(const std::string &action, const std::string &argument) {
  if (auto *call = _accounts ? _accounts->activeCall() : nullptr) call->debug(action, argument);
  else if (_account) _account->callView().debug(action, argument);
}
} // namespace Contrail
