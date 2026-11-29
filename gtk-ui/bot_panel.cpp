#include "bot_panel.hpp"

#include "chat_view.hpp"
#include "main_window.hpp"
#include "message.hpp"
#include "td/strings.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace Contrail {
namespace {

namespace api = Td::api;

// Telegram's phone apps show about this many suggestions over the field; more would cover the chat.
constexpr auto kMaxSuggestions = 6;
constexpr auto kMenuWidth = 360;
constexpr auto kMenuHeight = 480;

template <typename Type>
[[nodiscard]] const Type *Cast(const api::Object *object) {
  return (object && object->get_id() == Type::ID) ? static_cast<const Type *>(object) : nullptr;
}

[[nodiscard]] std::string Lowercase(const std::string &text) {
  auto *lower = g_utf8_strdown(text.c_str(), -1);
  auto result = std::string(lower);
  g_free(lower);
  return result;
}

// A row of a command: "/help" in the accent color, what it does after it.
GtkWidget *MakeCommandRow(const std::string &command, const std::string &description) {
  auto *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_widget_add_css_class(box, "bot-command-row");
  auto *name = gtk_label_new(("/" + command).c_str());
  gtk_widget_add_css_class(name, "bot-command");
  gtk_label_set_xalign(GTK_LABEL(name), 0);
  gtk_box_append(GTK_BOX(box), name);
  auto *text = gtk_label_new(description.c_str());
  gtk_widget_add_css_class(text, "dim-label");
  gtk_label_set_xalign(GTK_LABEL(text), 0);
  gtk_label_set_ellipsize(GTK_LABEL(text), PANGO_ELLIPSIZE_END);
  gtk_widget_set_hexpand(text, TRUE);
  gtk_box_append(GTK_BOX(box), text);
  return box;
}

// The index of a list box's row, for the lists of commands.
[[nodiscard]] std::size_t RowIndex(GtkListBoxRow *row) {
  return std::size_t(std::max(gtk_list_box_row_get_index(row), 0));
}

}  // namespace

BotPanel::BotPanel(ChatView &chat, GtkWidget *composer, GtkWidget *field, GtkWidget *afterInField, GtkWidget *stack)
    : _chat(chat), _stack(stack) {
  // The menu with the commands, first in the row of the field.
  _menuButton = gtk_button_new_from_icon_name("open-menu-symbolic");
  gtk_widget_set_tooltip_text(_menuButton, Tr("lng_bot_menu_button").c_str());
  gtk_widget_add_css_class(_menuButton, "flat");
  gtk_widget_add_css_class(_menuButton, "circular");
  gtk_widget_set_valign(_menuButton, GTK_ALIGN_END);
  gtk_widget_set_visible(_menuButton, FALSE);
  _signals.clicked(_menuButton, [this] { menuClicked(); });
  gtk_box_prepend(GTK_BOX(field), _menuButton);
  // The button that hides and shows the reply keyboard, between the field and Send.
  _keyboardButton = MakeIconButton("input-keyboard-symbolic", Tr("lng_bot_keyboard_hide").c_str(), "flat");
  gtk_widget_add_css_class(_keyboardButton, "circular");
  gtk_widget_set_valign(_keyboardButton, GTK_ALIGN_END);
  gtk_widget_set_visible(_keyboardButton, FALSE);
  _signals.clicked(_keyboardButton, [this] {
    _keyboardOpen = !_keyboardOpen;
    refreshKeyboard();
  });
  gtk_box_insert_child_after(GTK_BOX(field), _keyboardButton, afterInField);
  // Start, with what the bot says about itself above it, in the field's place.
  _startBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  _descriptionTitle = gtk_label_new(Tr("lng_bot_description").c_str());
  gtk_widget_add_css_class(_descriptionTitle, "heading");
  gtk_widget_add_css_class(_descriptionTitle, "bot-description");
  gtk_widget_set_visible(_descriptionTitle, FALSE);
  gtk_box_append(GTK_BOX(_startBox), _descriptionTitle);
  _description = gtk_label_new(nullptr);
  gtk_widget_add_css_class(_description, "bot-description");
  gtk_label_set_wrap(GTK_LABEL(_description), TRUE);
  gtk_label_set_wrap_mode(GTK_LABEL(_description), PANGO_WRAP_WORD_CHAR);
  gtk_label_set_justify(GTK_LABEL(_description), GTK_JUSTIFY_CENTER);
  // A long description mustn't push the chat off the screen.
  gtk_label_set_lines(GTK_LABEL(_description), 5);
  gtk_label_set_ellipsize(GTK_LABEL(_description), PANGO_ELLIPSIZE_END);
  gtk_widget_set_visible(_description, FALSE);
  gtk_box_append(GTK_BOX(_startBox), _description);
  _startButton = gtk_button_new_with_label(Tr("lng_bot_start").c_str());
  gtk_widget_add_css_class(_startButton, "flat");
  gtk_widget_add_css_class(_startButton, "join-button");
  gtk_widget_add_css_class(_startButton, "bot-start");
  _signals.clicked(_startButton, [this] { start(); });
  gtk_box_append(GTK_BOX(_startBox), _startButton);
  gtk_stack_add_named(GTK_STACK(stack), _startBox, "bot-start");
  // The commands suggested for a "/" typed, right above the field.
  _suggestionList = gtk_list_box_new();
  gtk_list_box_set_selection_mode(GTK_LIST_BOX(_suggestionList), GTK_SELECTION_NONE);
  gtk_widget_add_css_class(_suggestionList, "bot-suggestions");
  _signals.connect<void(GtkListBox *, GtkListBoxRow *)>(_suggestionList, "row-activated",
                                                         [this](GtkListBox *, GtkListBoxRow *row) {
                                                           const auto index = RowIndex(row);
                                                           if (index >= _suggested.size()) return;
                                                           // Telegram sends the command at once, and the field is clear.
                                                           const auto command = _suggested[index];
                                                           _chat.putInField(std::string());
                                                           sendCommand(command);
                                                         });
  _suggestions = gtk_revealer_new();
  gtk_revealer_set_transition_type(GTK_REVEALER(_suggestions), GTK_REVEALER_TRANSITION_TYPE_SLIDE_UP);
  gtk_revealer_set_child(GTK_REVEALER(_suggestions), _suggestionList);
  gtk_box_insert_child_after(GTK_BOX(composer), _suggestions, gtk_widget_get_prev_sibling(stack));
  // The reply keyboard under the field.
  _keyboardRows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_widget_add_css_class(_keyboardRows, "bot-keyboard");
  _keyboard = gtk_revealer_new();
  gtk_revealer_set_transition_type(GTK_REVEALER(_keyboard), GTK_REVEALER_TRANSITION_TYPE_SLIDE_UP);
  gtk_revealer_set_child(GTK_REVEALER(_keyboard), _keyboardRows);
  gtk_box_insert_child_after(GTK_BOX(composer), _keyboard, stack);

  auto &store = _chat.store();
  if (const auto user = bot()) store.loadBotInfo(user->id);
  if (const auto known = store.chat(_chat.chat()); known && known->replyMarkupMessage) {
    loadKeyboard(known->replyMarkupMessage);
  }
}

BotPanel::~BotPanel() {
  _signals.clear();
}

const Td::User *BotPanel::bot() const {
  const auto known = _chat.store().chat(_chat.chat());
  if (!known || known->kind != Td::ChatKind::Private) return nullptr;
  const auto user = _chat.store().user(known->peerId);
  return (user && user->bot) ? user : nullptr;
}

// A bot's own commands in its chat; in a group those of every bot there, bot after bot.
std::vector<BotPanel::Command> BotPanel::commands() const {
  auto result = std::vector<Command>();
  auto &store = _chat.store();
  if (const auto user = bot()) {
    if (const auto info = store.botInfo(user->id)) {
      for (const auto &command : info->commands) result.push_back({user->id, command.command, command.description});
    }
    return result;
  }
  const auto known = store.chat(_chat.chat());
  const auto group = known ? store.group(*known) : nullptr;
  if (!group || known->kind != Td::ChatKind::Group) return result;
  for (const auto &bot : group->bots) {
    for (const auto &command : bot.commands) result.push_back({bot.bot, command.command, command.description});
  }
  return result;
}

// In a group the command says which bot it is for, as the phone apps send it.
std::string BotPanel::commandText(const Command &command) const {
  auto text = "/" + command.command;
  if (bot()) return text;
  const auto user = _chat.store().user(command.bot);
  if (user && !user->username.empty()) text += "@" + user->username;
  return text;
}

void BotPanel::composerStateChanged(bool fieldShown) {
  _fieldShown = fieldShown;
  refreshMenuButton();
  refreshKeyboard();
  if (!fieldShown) refreshSuggestions(std::string());
  // Start: what the bot says about itself, and Restart for a bot this account blocked.
  const auto user = bot();
  const auto info = user ? _chat.store().botInfo(user->id) : nullptr;
  const auto description = info ? info->description : std::string();
  gtk_label_set_text(GTK_LABEL(_description), description.c_str());
  gtk_widget_set_visible(_descriptionTitle, !description.empty());
  gtk_widget_set_visible(_description, !description.empty());
  gtk_button_set_label(GTK_BUTTON(_startButton), Tr(info && info->blocked ? "lng_restart_button" : "lng_bot_start").c_str());
}

bool BotPanel::startWanted() const {
  return bot() && _chat.historyEmpty();
}

void BotPanel::refreshMenuButton() {
  const auto user = bot();
  const auto info = user ? _chat.store().botInfo(user->id) : nullptr;
  const auto webApp = info && !info->menuUrl.empty();
  const auto shown = _fieldShown && (webApp || !commands().empty());
  gtk_widget_set_visible(_menuButton, shown);
  if (!shown) return;
  if (webApp) {
    // The bot's own label, as the phone apps show it.
    gtk_button_set_label(GTK_BUTTON(_menuButton), (info->menuText.empty() ? Tr("lng_bot_menu_button") : info->menuText).c_str());
    gtk_widget_remove_css_class(_menuButton, "circular");
    gtk_widget_add_css_class(_menuButton, "bot-menu-label");
  } else {
    gtk_button_set_icon_name(GTK_BUTTON(_menuButton), "open-menu-symbolic");
    gtk_widget_remove_css_class(_menuButton, "bot-menu-label");
    gtk_widget_add_css_class(_menuButton, "circular");
  }
}

void BotPanel::menuClicked() {
  const auto user = bot();
  const auto info = user ? _chat.store().botInfo(user->id) : nullptr;
  if (info && !info->menuUrl.empty()) {
    // A web app: this interface has no web view, the browser shows it.
    OpenUri(info->menuUrl);
    return;
  }
  showMenu();
}

// The list of commands: a sheet from the bottom on a phone, a dialog on a wide window.
void BotPanel::showMenu() {
  if (_menuDialog) return;
  const auto list = commands();
  if (list.empty()) return;
  auto *dialog = adw_dialog_new();
  adw_dialog_set_title(dialog, Tr("lng_bot_menu_button").c_str());
  adw_dialog_set_content_width(dialog, kMenuWidth);
  adw_dialog_set_content_height(dialog, kMenuHeight);
  auto *view = adw_toolbar_view_new();
  adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), adw_header_bar_new());
  auto *rows = gtk_list_box_new();
  gtk_list_box_set_selection_mode(GTK_LIST_BOX(rows), GTK_SELECTION_NONE);
  gtk_widget_add_css_class(rows, "bot-menu");
  for (const auto &command : list) {
    auto *row = gtk_list_box_row_new();
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), MakeCommandRow(command.command, command.description));
    gtk_list_box_append(GTK_LIST_BOX(rows), row);
  }
  const auto token = _chat.lifetime().token();
  Connect<void(GtkListBox *, GtkListBoxRow *)>(rows, "row-activated", [this, token, list, dialog](GtkListBox *, GtkListBoxRow *row) {
    if (token.expired()) return;
    const auto index = RowIndex(row);
    if (index < list.size()) sendCommand(list[index]);
    adw_dialog_close(dialog);
  });
  auto *scroll = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), rows);
  adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), scroll);
  adw_dialog_set_child(dialog, view);
  _menuDialog = GTK_WIDGET(dialog);
  Connect<void(AdwDialog *)>(dialog, "closed", [this, token](AdwDialog *closed) {
    if (!token.expired() && _menuDialog == GTK_WIDGET(closed)) _menuDialog = nullptr;
  });
  _chat.holdDialog(dialog);
  adw_dialog_present(dialog, _chat.window().widget());
}

void BotPanel::sendCommand(const Command &command) {
  _chat.sendText(commandText(command));
}

// sendBotStartMessage: "/start" goes, and the bot's answer comes as any message. A blocked bot is unblocked first.
void BotPanel::start() {
  const auto user = bot();
  if (!user || _starting) return;
  _starting = true;
  gtk_widget_set_sensitive(_startButton, FALSE);
  auto &client = _chat.store().client();
  const auto &lifetime = _chat.lifetime();
  const auto done = [this] {
    _starting = false;
    gtk_widget_set_sensitive(_startButton, TRUE);
  };
  const auto failed = [done](api::error &error) {
    done();
    ShowToast(error.message_);
  };
  const auto bot = user->id;
  const auto chat = _chat.chat();
  const auto send = [&client, &lifetime, bot, chat, done, failed] {
    client.request<api::message>(api::make_object<api::sendBotStartMessage>(bot, chat, std::string()), lifetime,
                                 [done](api::message &) { done(); }, failed);
  };
  const auto info = _chat.store().botInfo(bot);
  if (info && info->blocked) {
    client.request<api::ok>(api::make_object<api::setMessageSenderBlockList>(api::make_object<api::messageSenderUser>(bot), nullptr),
                            lifetime, [send](api::ok &) { send(); }, failed);
  } else {
    send();
  }
}

void BotPanel::textChanged(const std::string &text) {
  refreshSuggestions(text);
}

// The commands that start with what was typed after the "/", in the order the bot gave them; all of them for a "/"
// alone. Nothing once a space follows: the command is being given arguments.
void BotPanel::refreshSuggestions(const std::string &text) {
  auto suggested = std::vector<Command>();
  if (_fieldShown && !text.empty() && text.front() == '/' && text.find_first_of(" \n") == std::string::npos) {
    const auto typed = Lowercase(text.substr(1));
    for (const auto &command : commands()) {
      if (!Lowercase(command.command).starts_with(typed)) continue;
      suggested.push_back(command);
      if (suggested.size() == kMaxSuggestions) break;
    }
  }
  const auto same = suggested.size() == _suggested.size()
      && std::ranges::equal(suggested, _suggested, [](const Command &a, const Command &b) {
           return a.bot == b.bot && a.command == b.command;
         });
  if (same) return;
  _suggested = std::move(suggested);
  gtk_list_box_remove_all(GTK_LIST_BOX(_suggestionList));
  for (const auto &command : _suggested) {
    auto *row = gtk_list_box_row_new();
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), MakeCommandRow(command.command, command.description));
    gtk_list_box_append(GTK_LIST_BOX(_suggestionList), row);
  }
  gtk_revealer_set_reveal_child(GTK_REVEALER(_suggestions), !_suggested.empty());
}

// --- the reply keyboard ------------------------------------------------------------

void BotPanel::loadKeyboard(std::int64_t message) {
  _chat.store().client().request<api::message>(
      api::make_object<api::getMessage>(_chat.chat(), message), _chat.lifetime(),
      [this](api::message &message) { setKeyboard(&message); }, [this](api::error &) { clearKeyboard(); });
}

void BotPanel::replyMarkupChanged(const api::message *message) {
  setKeyboard(message);
}

// The keyboard of a message, or none: a keyboard taken away, a message with an inline keyboard or a force reply.
void BotPanel::setKeyboard(const api::message *message) {
  const auto markup = message ? Cast<api::replyMarkupShowKeyboard>(message->reply_markup_.get()) : nullptr;
  if (!markup) {
    clearKeyboard();
    return;
  }
  _rows.clear();
  for (const auto &row : markup->rows_) {
    auto buttons = std::vector<KeyboardButton>();
    for (const auto &button : row) {
      if (button) buttons.push_back({button->text_, button->type_ ? button->type_->get_id() : 0});
    }
    if (!buttons.empty()) _rows.push_back(std::move(buttons));
  }
  // The same keyboard again (the chat opened, the bot's message edited) keeps what the user did with it.
  if (message->id_ != _keyboardMessage) _keyboardOpen = true;
  _keyboardMessage = message->id_;
  _keyboardOneTime = markup->one_time_;
  ClearBox(_keyboardRows);
  for (const auto &row : _rows) {
    auto *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_set_homogeneous(GTK_BOX(line), TRUE);
    for (const auto &button : row) {
      auto *widget = gtk_button_new_with_label(button.text.c_str());
      gtk_widget_add_css_class(widget, "bot-keyboard-button");
      gtk_widget_set_hexpand(widget, TRUE);
      if (auto *label = gtk_button_get_child(GTK_BUTTON(widget)); GTK_IS_LABEL(label)) {
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
      }
      // The closure goes with the button: the rows are made again with every keyboard.
      OnClicked(widget, [this, button] { keyboardTapped(button); });
      gtk_box_append(GTK_BOX(line), widget);
    }
    gtk_box_append(GTK_BOX(_keyboardRows), line);
  }
  refreshKeyboard();
}

void BotPanel::clearKeyboard() {
  if (_rows.empty() && !_keyboardMessage) return;
  _rows.clear();
  _keyboardMessage = 0;
  ClearBox(_keyboardRows);
  refreshKeyboard();
}

void BotPanel::refreshKeyboard() {
  const auto has = _fieldShown && !_rows.empty();
  gtk_widget_set_visible(_keyboardButton, has);
  gtk_revealer_set_reveal_child(GTK_REVEALER(_keyboard), has && _keyboardOpen);
  gtk_widget_set_tooltip_text(_keyboardButton, Tr(_keyboardOpen ? "lng_bot_keyboard_hide" : "lng_bot_keyboard_show").c_str());
  gtk_button_set_icon_name(GTK_BUTTON(_keyboardButton),
                           _keyboardOpen ? "input-keyboard-symbolic" : "view-more-horizontal-symbolic");
}

// A text button sends its text, as in the phone apps. Buttons that ask for the phone number, the location, a poll or
// a chat need what this interface doesn't have.
void BotPanel::keyboardTapped(const KeyboardButton &button) {
  if (button.type != api::keyboardButtonTypeText::ID) {
    ShowToast(Translated("This button isn't supported here", "Эта кнопка здесь не поддерживается",
                         "Ця кнопка тут не підтримується"));
    return;
  }
  _chat.sendText(button.text);
  if (_keyboardOneTime) {
    _keyboardOpen = false;
    refreshKeyboard();
  }
}

// --- debug ---------------------------------------------------------------------

void BotPanel::debug(const std::string &name, const std::string &rest) {
  const auto describe = [this](const std::vector<Command> &list) {
    auto out = std::string();
    for (const auto &command : list) {
      out += " [\"" + commandText(command) + " — " + command.description + "\"]";
    }
    return out;
  };
  if (name == "bot-state") {
    auto rows = std::string();
    for (const auto &row : _rows) {
      auto line = std::string();
      for (const auto &button : row) line += (line.empty() ? "\"" : " \"") + button.text + "\"";
      rows += (rows.empty() ? "[" : "|") + line;
    }
    if (!rows.empty()) rows += "]";
    const auto user = bot();
    const auto info = user ? _chat.store().botInfo(user->id) : nullptr;
    const auto shown = gtk_stack_get_visible_child_name(GTK_STACK(_stack));
    g_message("bot: bot=%lld info=%d commands=%zu menu=%d menuLabel=\"%s\" start=%d startLabel=\"%s\" description=%d "
              "keyboard=%d open=%d rows=%zu oneTime=%d suggestions=%zu stack=%s commands:%s rows=%s",
              (long long)(user ? user->id : 0), int(info != nullptr), commands().size(),
              int(gtk_widget_get_visible(_menuButton)), gtk_button_get_label(GTK_BUTTON(_menuButton)) ? gtk_button_get_label(GTK_BUTTON(_menuButton)) : "",
              int(g_strcmp0(shown, "bot-start") == 0), gtk_button_get_label(GTK_BUTTON(_startButton)),
              int(gtk_widget_get_visible(_description)), int(gtk_widget_get_visible(_keyboardButton)),
              int(gtk_revealer_get_reveal_child(GTK_REVEALER(_keyboard))), _rows.size(), int(_keyboardOneTime),
              _suggested.size(), shown ? shown : "", describe(commands()).c_str(), rows.c_str());
  } else if (name == "bot-menu") {
    menuClicked();
    g_message("bot menu: open=%d%s", int(_menuDialog != nullptr), describe(commands()).c_str());
  } else if (name == "bot-command") {
    const auto list = commands();
    const auto index = std::size_t(std::atoi(rest.c_str()));
    if (index >= list.size()) {
      g_message("bot: no command %zu of %zu", index, list.size());
      return;
    }
    if (_menuDialog) adw_dialog_close(ADW_DIALOG(_menuDialog));
    sendCommand(list[index]);
  } else if (name == "bot-start") {
    if (g_strcmp0(gtk_stack_get_visible_child_name(GTK_STACK(_stack)), "bot-start") != 0) {
      g_message("bot: Start isn't shown");
      return;
    }
    start();
  } else if (name == "bot-suggest") {
    _chat.putInField(rest);
    g_message("bot suggestions: shown=%d%s", int(gtk_revealer_get_reveal_child(GTK_REVEALER(_suggestions))),
              describe(_suggested).c_str());
  } else if (name == "keyboard-toggle") {
    if (!gtk_widget_get_visible(_keyboardButton)) {
      g_message("bot: the keyboard button isn't shown");
      return;
    }
    g_signal_emit_by_name(_keyboardButton, "clicked");
  } else if (name == "keyboard-tap") {
    const auto row = std::size_t(std::atoi(rest.c_str()));
    const auto gap = rest.find(' ');
    const auto column = gap == std::string::npos ? std::size_t(0) : std::size_t(std::atoi(rest.c_str() + gap + 1));
    if (row >= _rows.size() || column >= _rows[row].size()) {
      g_message("bot: no keyboard button %zu %zu", row, column);
      return;
    }
    auto *line = gtk_widget_get_first_child(_keyboardRows);
    for (auto i = std::size_t(0); i < row && line; ++i) line = gtk_widget_get_next_sibling(line);
    auto *button = line ? gtk_widget_get_first_child(line) : nullptr;
    for (auto i = std::size_t(0); i < column && button; ++i) button = gtk_widget_get_next_sibling(button);
    if (button) g_signal_emit_by_name(button, "clicked");
  } else {
    g_message("bot: unknown command %s", name.c_str());
  }
}

}  // namespace Contrail
