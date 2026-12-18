// Remote control for testing on the phone without touching it (only with CONTRAIL_DEBUG=1):
//   tools/phone.sh td-cmd 'tree'
// Commands: tree (what is on the screen, into the log) | login phone|code|password|name TEXT | login type TEXT (the
//   phone number typed, not sent) | login state (the page shown, the number, the connection) | chat N | back
//   state (of the open chat) | scroll top|bottom|PIXELS | send TEXT | type TEXT (a draft) | reply | edit TEXT | delete
//   perf-stats [raw] (frame presentation, UI work, and TDLib dispatch timings)
//   delay-links MS (scenario only) | current-chat (chat and topic IDs, including the empty page)
//   mem | trim | close | search TEXT | archive | list-state | list-scroll top|bottom|PIXELS | list-menu N
//   list-do N ACTION | archive-do N ACTION (ACTION: pin, mute, read, archive, delete, delete-now without the
//   question, saved)
//   list-swipe N DX DY | archive-swipe N DX DY | message-swipe N DX DY | list-touch-menu N | message-touch-menu N
//   touch-menu-state | touch-menu-pick N | touch-menu-close
//   topic N (opens topic N of the group's topics shown) | topic-state | topic-menu N | topic-do N mute|read
//   forward (the newest message of the open chat: the chats to choose from) | forward-pick N (row N of the chats
//   shown) | forward-pick-topic N (of the group's topics) | forward-search TEXT | forward-enter | forward-picker
//   (what it shows) | forward-mode names|no-names | forward-cancel | forward-menu (of the messages waiting)
//   menu [N] (of message N, its server number; the newest without it) | pin [N] | unpin [N] (the question comes)
//   pinned-state | pinned-bar (a tap on it) | pinned-close (its cross) | pinned-list (all of them) | pinned-list-state
//   pinned-list-pick N | pinned-list-action (unpin all, or hide)
//   dialog (the question shown: its texts and check box) | dialog-check 0|1 | dialog-answer RESPONSE (cancel, pin...)
//   react KEY [N] (on message N, the newest without it: a tap on its chip, or as the menu does; KEY an emoji or
//   custom:ID) | unreact [N] (the user's own taken back) | reacted [N] (who reacted) | react-quick [N] (a double tap)
//   reactions-more [N] (in its menu open, the button with all of them) | reactions-state [N] (its reactions and
//   chips, the dialogs and the menu strip open, rows built so far)
//   menu-state (the items of the message menu open) | menu-do ACTION (as a tap on one: copy, save, delete, retry,
//   reply, forward, edit, pin...) | media [N] (what message N shows: its media and downloads, the sizes of its bubble
//   and texts; N -1: the sponsored message) | tap N [K] (a tap on its media or button K, 0 without it)
//   tap-text N TEXT (a tap on the link or spoiler of its text with TEXT in it) | sponsored (the sponsored message)
//   jump mentions|reactions|bottom (a tap on the round button: the oldest unread mention or reaction, the end)
//   read-all mentions|reactions (the long press on it)
//   edit-last (the up arrow in the empty field)
//   loc-picker (sending a location to the open chat) | loc-fix LAT LON [ACCURACY] (a position, as from the device)
//   loc-service | in the picker: loc-send, loc-venue N, loc-search TEXT, loc-move LAT LON, loc-mine, loc-state |
//   on a location's map (tap N on its message): loc-mine, loc-state, loc-stop | loc-close (the dialog shown)
//   loc-live (the picker's live location row) | profile [CHAT_ID] (the card of the open chat) | profile-state
//   profile-member N | profile-mute | profile-call 0|1 (1: video) | contacts | contacts-state | contacts-search TEXT | contacts-open N | about
//   live-locations (what is shared from here) | live-update (a fix taken and sent now) | live-bar | live-bar-tap
//   live-map (of the open chat) | on the shared map: live-state, live-share (its button), live-row N
//   Background and settings (background_debug.cpp): bg-state | bg-close (as the close button) | bg-open (as the
//   launcher) | bg-restart (the restart without the window, if nothing keeps it, without its minute) | settings (opens them) | settings-state | settings-set KEY 0|1 | settings-about | settings-logout
//   settings-account SLOT|add (a tap on an account's row, or on Add Account)
//   privacy | privacy-state | privacy-set KEY LEVEL (everyone, contacts, nobody)
//   devices | devices-state | devices-detail INDEX | devices-confirm INDEX | devices-terminate INDEX | devices-terminate-all | devices-ttl DAYS
//   Updates (update_bar.cpp): update-state | update-sim available VERSION|installed VERSION|none|fail (fail: the
//   next update doesn't install) | update-tap (its button) | update-dismiss (its close button)
//   Accounts: accounts-state | account-add | account-switch SLOT | account-cancel (the sign-in given up) | account-logout [SLOT]
//   account-notification SLOT CHAT (scenario only, opens a chat like a notification tap)
//   login cancel (the Cancel under the phone number) | db-retry (Retry on a database error)
//   Bots (bot_panel.cpp): bot-state | bot-menu | bot-command N | bot-start | bot-suggest TEXT | keyboard-toggle
//   keyboard-tap ROW COL (the reply keyboard); the inline keyboard's buttons are the message's taps after its media
//   mem-guard (its state) | mem-simulate low|critical | notify-state | notify-do CHAT open|read|reply TEXT (as its
//   buttons) | proxy (opens the list, over the settings or the login) | proxy-state | proxy-add TYPE SERVER PORT [SECRET | USER
//   PASSWORD] (through the dialog; TYPE socks5, http or mtproto) | proxy-edit N TYPE ... | proxy-use 0|1
//   proxy-enable N | proxy-remove N | proxy-link URL | link URL (as a tap on a text link to it) | net-state | net-simulate none|mobile|wifi (as if the network changed)
//   viewer-state (the photo viewer: the size shown, its zoom, textures alive) | viewer-save | viewer-close | viewer-pinch SCALE
//   viewer-pan DX DY | viewer-double X Y | viewer-wheel DY (Ctrl+wheel; tap N on a photo opens the viewer)
//   viewer-previous | viewer-next | viewer-tap | viewer-swipe DX DY
//   player-state | player-play N | player-pause | player-seek FRACTION | player-drag FRACTION | player-stop
//   voice-state | voice-start (locked, as the keyboard) | voice-hold | voice-drag DX DY | voice-release | voice-send
//   voice-delete (a voice message recorded from the open chat's composer)
//   attach-paste | attach-files PATH|PATH | attach-send | attach-cancel | attach-documents on|off | attach-group on|off
//   attach-caption TEXT | attach-remove N | attach-state (the attach dialog of the open chat) | attach-copy-image PATH
//   attach-copy-files PATH|PATH | attach-copy-text TEXT (onto the clipboard) | attach-field (the field's text)
//   attach-menu file|location (an item of the attach menu, as a tap on it)
//   call-start|video USER | call-incoming|incoming-video | call-accept|hangup|mute|camera|switch-camera
//   call-state|hide|present|speaker|camera-failed | call-route ID | call-near|lock 0|1 | call-reconnecting|established|failed
//   call-remote-muted|remote-video-off|busy|end|rated | call-rate 1..5 | call-devices
//   call-tone incoming|outgoing|connecting|ended|busy|stop (plays only a call tone, without calling)
#include "debug.hpp"
#include "debug_perf.hpp"

#include "accounts.hpp"
#include "background_debug.hpp"

#include "chat_list.hpp"
#include "chat_view.hpp"
#include "dialogs.hpp"
#include "forward.hpp"
#include "live_map.hpp"
#include "location_ui.hpp"
#include "main_window.hpp"
#include "media/audio_player.hpp"
#include "media/voice_recorder.hpp"
#include "voice_record_bar.hpp"
#include "photo_viewer.hpp"
#include "td/scenario.hpp"
#include "topic_list.hpp"
#include "touch_actions.hpp"
#include "userpics.hpp"

#include <malloc.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include <string>

namespace Contrail {
namespace {

std::string Describe(GtkWidget *widget) {
  auto text = std::string();
  const auto add = [&](const char *value) {
    if (value && *value) text += std::string(" \"") + value + "\"";
  };
  if (GTK_IS_LABEL(widget)) add(gtk_label_get_text(GTK_LABEL(widget)));
  if (GTK_IS_BUTTON(widget)) add(gtk_button_get_label(GTK_BUTTON(widget)));
  if (ADW_IS_PREFERENCES_ROW(widget)) add(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(widget)));
  if (ADW_IS_ACTION_ROW(widget)) add(adw_action_row_get_subtitle(ADW_ACTION_ROW(widget)));
  if (GTK_IS_EDITABLE(widget) && !ADW_IS_PASSWORD_ENTRY_ROW(widget) && !GTK_IS_PASSWORD_ENTRY(widget)) {
    add(gtk_editable_get_text(GTK_EDITABLE(widget)));
  }
  return text;
}

// Only what carries text, indented by depth: the structure of a window is hundreds of plain boxes.
void Print(GtkWidget *widget, int depth, std::string &out) {
  if (!gtk_widget_get_mapped(widget)) return;
  if (const auto text = Describe(widget); !text.empty()) {
    out += std::string(size_t(depth), ' ') + G_OBJECT_TYPE_NAME(widget) + text + " "
        + std::to_string(gtk_widget_get_width(widget)) + "x" + std::to_string(gtk_widget_get_height(widget))
        + (gtk_widget_get_sensitive(widget) ? "" : " insensitive") + "\n";
  }
  for (auto *child = gtk_widget_get_first_child(widget); child; child = gtk_widget_get_next_sibling(child)) {
    Print(child, depth + 1, out);
  }
}

// The question in front, if there is one.
AdwAlertDialog *ShownAlert(MainWindow &window) {
  auto *dialog = adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(window.widget()));
  return ADW_IS_ALERT_DIALOG(dialog) ? ADW_ALERT_DIALOG(dialog) : nullptr;
}

void DialogCommand(MainWindow &window, const std::string &name, const std::string &rest) {
  auto *alert = ShownAlert(window);
  if (!alert) {
    g_message("dialog: none");
    return;
  }
  auto *extra = adw_alert_dialog_get_extra_child(alert);
  auto *check = GTK_IS_CHECK_BUTTON(extra) ? GTK_CHECK_BUTTON(extra) : nullptr;
  if (name == "dialog-check") {
    if (check) gtk_check_button_set_active(check, std::atoi(rest.c_str()) != 0);
  } else if (name == "dialog-answer") {
    // As a tap on the button: the answer, then the dialog closes.
    g_signal_emit_by_name(alert, "response", rest.c_str());
    adw_dialog_force_close(ADW_DIALOG(alert));
  } else {
    const auto heading = adw_alert_dialog_get_heading(alert);
    const auto body = adw_alert_dialog_get_body(alert);
    const auto label = check ? gtk_check_button_get_label(check) : nullptr;
    g_message("dialog: heading=\"%s\" body=\"%s\" check=\"%s\" checked=%d", heading ? heading : "", body ? body : "",
              label ? label : "", check ? int(gtk_check_button_get_active(check)) : -1);
    // A text of its own under the heading (a link's address).
    for (auto *widget = extra; widget && !check; widget = gtk_widget_get_first_child(widget)) {
      if (!GTK_IS_LABEL(widget)) continue;
      g_message("dialog text: \"%s\"", gtk_label_get_text(GTK_LABEL(widget)));
      break;
    }
  }
}

// "N ACTION" for a row of a list.
void ListAction(ChatList *list, const std::string &rest) {
  const auto gap = rest.find(' ');
  if (list && gap != std::string::npos) list->debugAction(std::atoi(rest.c_str()), rest.substr(gap + 1));
}

void Run(MainWindow &window, const std::string &command) {
  const auto space = command.find(' ');
  const auto name = command.substr(0, space);
  const auto rest = space == std::string::npos ? std::string() : command.substr(space + 1);
  if (RunBackgroundCommand(window, name, rest)) return;
  // A call goes on without the window.
  if (name.starts_with("call-")) {
    window.debugCall(name.substr(5), rest);
    return;
  }
  // Without its window (the app in the background) only what needs none.
  if (!window.widget() && name != "mem" && name != "mem-arenas" && name != "trim") {
    g_message("debug: no window for %s", command.c_str());
    return;
  }
  if (name == "mem") {
    // What malloc holds: given out and still in use (tcache included), or freed and kept by the process. The top
    // is the main arena's only.
    const auto info = mallinfo2();
    g_message("mem: in use %.1f MiB (arenas %.1f, mmap %.1f), free in the arenas %.1f MiB, releasable top %.1f MiB, "
              "avatars %.1f MiB",
              (info.uordblks + info.hblkhd) / 1048576., info.uordblks / 1048576., info.hblkhd / 1048576.,
              info.fordblks / 1048576., info.keepcost / 1048576., AvatarCacheBytes() / 1048576.);
  } else if (name == "mem-arenas") {
    // Each malloc arena: what it took from the system and how much of it is free. Arena 0 is the main thread's
    // (GTK and the interface), the others TDLib's threads and the decoders.
    char *xml = nullptr;
    size_t size = 0;
    if (auto *stream = open_memstream(&xml, &size)) {
      malloc_info(0, stream);
      std::fclose(stream);
      const auto text = std::string(xml, size);
      std::free(xml);
      const auto value = [&](std::size_t from, std::size_t to, const std::string &tag) {
        const auto at = text.find(tag, from);
        if (at == std::string::npos || at > to) return 0.;
        const auto quote = text.find("size=\"", at);
        return (quote == std::string::npos || quote > to) ? 0. : std::atof(text.c_str() + quote + 6) / 1048576.;
      };
      auto line = std::string("mem-arenas:");
      for (auto at = text.find("<heap nr="); at != std::string::npos;) {
        const auto next = text.find("<heap nr=", at + 1);
        const auto end = (next == std::string::npos) ? text.size() : next;
        const auto system = value(at, end, "<system type=\"current\"");
        const auto free = value(at, end, "<total type=\"fast\"") + value(at, end, "<total type=\"rest\"");
        char part[96];
        std::snprintf(part, sizeof(part), " [%d] %.1f/%.1f", std::atoi(text.c_str() + at + 10), system - free, system);
        line += part;
        at = next;
      }
      g_message("%s MiB used/taken", line.c_str());
    }
  } else if (name == "trim") {
    malloc_trim(0);
    g_message("trim: done");
  } else if (name == "close") {
    // As the close button does: the window goes first, the program quits after it.
    gtk_window_close(GTK_WINDOW(window.widget()));
  } else if (name == "tree") {
    auto out = std::string();
    Print(window.widget(), 0, out);
    g_message("tree\n%s", out.c_str());
  } else if (name == "chat") {
    window.debugOpenChat(std::atoi(rest.c_str()));
  } else if (name == "current-chat") {
    g_message("current-chat: chat=%lld topic=%d content=%d", static_cast<long long>(window.currentChat()),
              window.currentTopic(), int(window.contentShown()));
  } else if (name == "back") {
    window.debugBack();
  } else if (name == "search") {
    if (auto *list = window.chatList()) list->startSearch(rest);
  } else if (name == "archive") {
    window.openArchive();
  } else if (name == "list-state") {
    if (auto *list = window.chatList()) list->debugState();
  } else if (name == "list-scroll") {
    if (auto *list = window.chatList()) list->debugScroll(rest);
  } else if (name == "list-menu" || name == "list-touch-menu") {
    if (auto *list = window.chatList()) list->debugMenu(std::atoi(rest.c_str()), name == "list-touch-menu");
  } else if (name == "list-swipe" || name == "archive-swipe" || name == "message-swipe") {
    long long index = 0;
    double dx = 0., dy = 0.;
    if (std::sscanf(rest.c_str(), "%lld %lf %lf", &index, &dx, &dy) == 3) {
      if (name != "message-swipe") {
        if (auto *list = window.chatList(name == "archive-swipe")) list->debugSwipe(int(index), dx, dy);
      } else if (auto *chat = window.chatView()) {
        chat->debugSwipe(index, dx, dy);
      }
    }
  } else if (name.starts_with("touch-menu-")) {
    auto *dialog = window.widget() ? adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(window.widget())) : nullptr;
    TouchMenuDebug(dialog, name.substr(11) + (rest.empty() ? "" : " " + rest));
  } else if (name == "list-do") {
    ListAction(window.chatList(), rest);
  } else if (name == "archive-do") {
    ListAction(window.chatList(true), rest);
  } else if (name == "topic") {
    window.debugOpenTopic(std::atoi(rest.c_str()));
  } else if (name == "topic-state") {
    if (auto *topics = window.topicList()) topics->debugState();
  } else if (name == "topic-menu") {
    if (auto *topics = window.topicList()) topics->debugMenu(std::atoi(rest.c_str()));
  } else if (name == "topic-do") {
    const auto gap = rest.find(' ');
    if (auto *topics = window.topicList(); topics && gap != std::string::npos) {
      topics->debugAction(std::atoi(rest.c_str()), rest.substr(gap + 1));
    }
  } else if (name == "forward" && window.chatView()) {
    window.chatView()->debugForward();
  } else if (name == "forward-pick" && window.forwardPicker()) {
    window.forwardPicker()->debugPick(std::atoi(rest.c_str()), false);
  } else if (name == "forward-pick-topic" && window.forwardPicker()) {
    window.forwardPicker()->debugPick(std::atoi(rest.c_str()), true);
  } else if (name == "forward-search" && window.forwardPicker()) {
    window.forwardPicker()->debugSearch(rest);
  } else if (name == "forward-enter" && window.forwardPicker()) {
    window.forwardPicker()->debugEnter();
  } else if (name == "forward-picker") {
    if (auto *picker = window.forwardPicker()) picker->debugState();
    else g_message("forward picker: none");
  } else if (name == "forward-mode" && window.chatView()) {
    window.chatView()->debugForwardMode(rest != "no-names");
  } else if (name == "forward-cancel" && window.chatView()) {
    window.chatView()->debugForwardCancel();
  } else if (name == "forward-menu" && window.chatView()) {
    window.chatView()->debugForwardMenu();
  } else if ((name == "menu" || name == "message-touch-menu") && window.chatView()) {
    window.chatView()->debugMessageMenu(std::atoll(rest.c_str()), name == "message-touch-menu");
  } else if ((name == "pin" || name == "unpin") && window.chatView()) {
    window.chatView()->debugPin(std::atoll(rest.c_str()), name == "pin");
  } else if (name == "pinned-state" && window.chatView()) {
    window.chatView()->debugPinnedBar("state");
  } else if (name == "pinned-bar" && window.chatView()) {
    window.chatView()->debugPinnedBar("tap");
  } else if (name == "pinned-close" && window.chatView()) {
    window.chatView()->debugPinnedBar("close");
  } else if (name == "pinned-list" && window.chatView()) {
    window.chatView()->debugPinnedBar("list");
  } else if (name == "pinned-list-state" && window.chatView()) {
    window.chatView()->debugPinnedList("state");
  } else if (name == "pinned-list-pick" && window.chatView()) {
    window.chatView()->debugPinnedList("pick " + rest);
  } else if (name == "pinned-list-action" && window.chatView()) {
    window.chatView()->debugPinnedList("action");
  } else if (name == "react" && window.chatView()) {
    const auto gap = rest.find(' ');
    window.chatView()->debugReact(rest.substr(0, gap),
                                  gap == std::string::npos ? 0 : std::atoll(rest.c_str() + gap + 1));
  } else if (name == "unreact" && window.chatView()) {
    window.chatView()->debugUnreact(std::atoll(rest.c_str()));
  } else if (name == "reacted" && window.chatView()) {
    window.chatView()->debugReacted(std::atoll(rest.c_str()));
  } else if (name == "react-quick" && window.chatView()) {
    window.chatView()->debugReactQuick(std::atoll(rest.c_str()));
  } else if (name == "reactions-more" && window.chatView()) {
    window.chatView()->debugReactionsMore(std::atoll(rest.c_str()));
  } else if (name == "reactions-state" && window.chatView()) {
    window.chatView()->debugReactionsState(std::atoll(rest.c_str()));
  } else if (name == "menu-state" && window.chatView()) {
    window.chatView()->debugMenuState();
  } else if (name == "menu-do" && window.chatView()) {
    window.chatView()->debugMenuDo(rest);
  } else if (name == "media" && window.chatView()) {
    window.chatView()->debugMedia(std::atoll(rest.c_str()));
  } else if (name == "tap" && window.chatView()) {
    const auto gap = rest.find(' ');
    window.chatView()->debugTap(std::atoll(rest.c_str()), gap == std::string::npos ? 0 : std::atoi(rest.c_str() + gap + 1));
  } else if (name == "tap-text" && window.chatView()) {
    const auto gap = rest.find(' ');
    if (gap != std::string::npos) window.chatView()->debugTapText(std::atoll(rest.c_str()), rest.substr(gap + 1));
  } else if (name == "jump" && window.chatView()) {
    window.chatView()->debugJump(rest);
  } else if (name == "read-all" && window.chatView()) {
    window.chatView()->debugReadAll(rest);
  } else if (name == "sponsored" && window.chatView()) {
    window.chatView()->debugSponsored();
  } else if (name == "dialog" || name == "dialog-check" || name == "dialog-answer") {
    DialogCommand(window, name, rest);
  } else if ((name.starts_with("bot-") || name.starts_with("keyboard-")) && window.chatView()) {
    window.chatView()->debugBot(name, rest);
  } else if (name == "state" && window.chatView()) {
    window.chatView()->debugState();
  } else if (name == "perf-stats") {
    ReportDebugPerf(window.widget(), rest == "raw");
  } else if (name == "delay-links" && g_getenv("CONTRAIL_SCENARIO")) {
    Td::SetScenarioLinkDelay(unsigned(std::clamp(std::atol(rest.c_str()), 0L, 10'000L)));
  } else if (name == "scroll" && window.chatView()) {
    window.chatView()->debugScroll(rest);
  } else if (name == "send" && window.chatView()) {
    window.chatView()->debugSend(rest);
  } else if (name == "type" && window.chatView()) {
    window.chatView()->debugType(rest);
  } else if (name == "reply" && window.chatView()) {
    window.chatView()->debugReply();
  } else if (name == "edit" && window.chatView()) {
    window.chatView()->debugEdit(rest);
  } else if (name == "edit-last" && window.chatView()) {
    window.chatView()->debugEditLast();
  } else if (name == "delete" && window.chatView()) {
    window.chatView()->debugDelete();
  } else if (name == "loc-picker" && window.chatView()) {
    window.chatView()->chooseLocation();
  } else if (LocationDebugCommand(window, name, rest)) {
  } else if (ProfileDebugCommand(window, name, rest)) {
  } else if (LiveMapDebugCommand(window, name, rest)) {
  } else if (name.starts_with("attach-") && window.chatView()) {
    window.chatView()->debugAttach(name.substr(7) + (rest.empty() ? "" : " " + rest));
  } else if (name.starts_with("voice-")) {
    if (window.chatView() && window.chatView()->recordBar()) {
      window.chatView()->recordBar()->debug(name.substr(6) + (rest.empty() ? "" : " " + rest));
    } else if (const auto recorder = window.recorder(); recorder && name == "voice-state") {
      g_message("voice: no chat %s", recorder->debugState().c_str());
    }
  } else if (name == "player-state") {
    if (const auto player = window.player()) g_message("player: %s", player->debugState().c_str());
  } else if (name.starts_with("player-") && window.chatView()) {
    window.chatView()->debugPlayer(name.substr(7) + (rest.empty() ? "" : " " + rest));
  } else if (name.starts_with("viewer-")) {
    PhotoViewerDebug(window, name.substr(7) + (rest.empty() ? "" : " " + rest));
  } else if (name == "login") {
    const auto gap = rest.find(' ');
    window.debugLogin(rest.substr(0, gap), gap == std::string::npos ? std::string() : rest.substr(gap + 1));
  } else if (name == "db-retry") {
    window.debugRetryDatabase();
  } else if (name == "accounts-state" && GetApp().accounts) {
    GetApp().accounts->debugState();
  } else if (name == "account-menu" && window.chatList()) {
    window.chatList()->debugAccountMenu();
  } else if (name == "account-add" && GetApp().accounts) {
    g_message("accounts: add=%d", int(GetApp().accounts->add()));
  } else if (name == "account-switch" && GetApp().accounts) {
    GetApp().accounts->switchTo(std::atoi(rest.c_str()));
  } else if (name == "account-notification" && g_getenv("CONTRAIL_SCENARIO")) {
    int slot = 0;
    long long chat = 0;
    if (std::sscanf(rest.c_str(), "%d %lld", &slot, &chat) == 2) window.openAccountChat(slot, chat, 0, 0);
  } else if (name == "account-cancel" && GetApp().accounts) {
    GetApp().accounts->cancelLogin();
  } else if (name == "account-logout" && GetApp().accounts) {
    auto *accounts = GetApp().accounts;
    accounts->logOut(rest.empty() ? accounts->activeSlot() : std::atoi(rest.c_str()));
  } else {
    g_message("unknown debug command: %s", command.c_str());
  }
}

}  // namespace

void RegisterDebugActions(GApplication *application, MainWindow &window) {
  auto *action = g_simple_action_new("debug", G_VARIANT_TYPE_STRING);
  g_signal_connect(action, "activate", G_CALLBACK(+[](GSimpleAction *, GVariant *parameter, gpointer data) {
    Run(*static_cast<MainWindow *>(data), g_variant_get_string(parameter, nullptr));
  }), &window);
  g_action_map_add_action(G_ACTION_MAP(application), G_ACTION(action));
  g_object_unref(action);
}

}  // namespace Contrail
