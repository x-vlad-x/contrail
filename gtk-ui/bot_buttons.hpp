// The inline keyboard under a bot's message (replyMarkupInlineKeyboard), as in the phone apps: rows of buttons as
// wide as the bubble, each doing what its kind says (a link, a callback to the bot, a text to copy...).
#pragma once

#include "app.hpp"

#include <functional>
#include <string>
#include <vector>

namespace Contrail {

class ChatView;
struct MessageItem;

// Null for a message without one. Built with the row and gone with it: nothing is kept per message. What a tap on
// each button does is added to `taps`, row by row, for the debug command "tap".
GtkWidget *MakeInlineKeyboard(ChatView &chat, const MessageItem &item, std::vector<std::function<void()>> &taps);

// For the debug state: the keyboard's rows as text, ["Open" "Hello"|"Copy"], a "*" after a button that can't be
// tapped now.
[[nodiscard]] std::string DescribeInlineKeyboard(GtkWidget *keyboard);

}  // namespace Contrail
