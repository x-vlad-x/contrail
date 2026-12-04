// What a chat with a bot adds around the message field, as in the phone apps: the menu with the bot's commands at
// the left of the field (or a group's bots' commands), the commands suggested while a "/" is typed, the Start button
// in a bot's empty chat, and the bot's reply keyboard under the field with the button that hides and shows it.
#pragma once

#include "app.hpp"
#include "td/store.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace Contrail {

class ChatView;

class BotPanel final {
 public:
  // `composer`: the column the field is in (the suggestions go above the field, the keyboard below it), `field`: the
  // row with the field (the menu button goes first in it, the keyboard button after `afterInField`), `stack`: where
  // the field or the Join button is shown (Start takes a place of its own there, "bot-start").
  BotPanel(ChatView &chat, GtkWidget *composer, GtkWidget *field, GtkWidget *afterInField, GtkWidget *stack);
  ~BotPanel();

  // The field is the one shown (not Join, Mute or Start): the menu button and the keyboard go only with it.
  void composerStateChanged(bool fieldShown);
  // A bot's chat with nothing in it yet: Start in the field's place.
  [[nodiscard]] bool startWanted() const;
  // The field's text changed: the commands that start with it, when it starts with "/".
  void textChanged(const std::string &text);
  // updateChatReplyMarkup: the message whose keyboard the chat shows now, null for none.
  void replyMarkupChanged(const Td::api::message *message);
  // bot-state | bot-menu | bot-command N | bot-start | bot-suggest TEXT | keyboard-toggle | keyboard-tap ROW COL
  void debug(const std::string &name, const std::string &rest);

 private:
  struct Command {
    Td::UserId bot = 0;
    std::string command;
    std::string description;
  };
  struct KeyboardButton {
    std::string text;
    std::int32_t type = 0;  // The ID of the api::KeyboardButtonType; only text buttons do something here.
  };

  [[nodiscard]] const Td::User *bot() const;  // The bot of a private chat, null elsewhere.
  [[nodiscard]] std::vector<Command> commands() const;
  [[nodiscard]] std::string commandText(const Command &command) const;  // "/help", "/help@bot" in a group.
  void refreshMenuButton();
  void menuClicked();
  void showMenu();
  void sendCommand(const Command &command);
  void start();
  void refreshSuggestions(const std::string &text);
  void loadKeyboard(std::int64_t message);
  void setKeyboard(const Td::api::message *message);
  void clearKeyboard();
  void refreshKeyboard();
  void keyboardTapped(const KeyboardButton &button);

  ChatView &_chat;
  GtkWidget *_stack = nullptr;
  GtkWidget *_menuButton = nullptr;
  GtkWidget *_menuDialog = nullptr;  // The list of commands while it is open.
  GtkWidget *_startBox = nullptr;
  GtkWidget *_startButton = nullptr;
  GtkWidget *_description = nullptr;
  GtkWidget *_descriptionTitle = nullptr;
  GtkWidget *_suggestions = nullptr;  // A revealer over the list.
  GtkWidget *_suggestionList = nullptr;
  GtkWidget *_keyboardButton = nullptr;
  GtkWidget *_keyboard = nullptr;  // A revealer over the rows.
  GtkWidget *_keyboardRows = nullptr;
  std::vector<Command> _suggested;
  std::vector<std::vector<KeyboardButton>> _rows;
  std::int64_t _keyboardMessage = 0;
  bool _keyboardOneTime = false;
  bool _keyboardOpen = true;  // The user's toggle: a keyboard that came is open until hidden.
  bool _fieldShown = false;
  bool _starting = false;
  SignalConnections _signals;
};

}  // namespace Contrail
