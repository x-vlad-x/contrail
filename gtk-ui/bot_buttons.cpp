#include "bot_buttons.hpp"

#include "chat_view.hpp"
#include "main_window.hpp"
#include "message.hpp"
#include "text.hpp"
#include "td/strings.hpp"

#include <memory>

namespace Contrail {
namespace {

namespace api = Td::api;

template <typename Type>
[[nodiscard]] const Type *Cast(const api::Object *object) {
  return (object && object->get_id() == Type::ID) ? static_cast<const Type *>(object) : nullptr;
}

// A button stays insensitive while the bot answers its callback; the answer finds it through this if the row still
// stands (the pointer lives with the button, the handler holds a weak reference to it).
using ButtonSlot = std::shared_ptr<GtkWidget *>;

ButtonSlot SlotOf(GtkWidget *button) {
  auto *slot = new ButtonSlot(std::make_shared<GtkWidget *>(button));
  g_object_set_data_full(G_OBJECT(button), "contrail-slot", slot,
                         +[](gpointer data) { delete static_cast<ButtonSlot *>(data); });
  return *slot;
}

void ShowAlert(ChatView &chat, const std::string &text) {
  auto *dialog = adw_alert_dialog_new(nullptr, text.c_str());
  adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "ok", Tr("lng_box_ok").c_str());
  chat.holdDialog(ADW_DIALOG(dialog));
  adw_dialog_present(ADW_DIALOG(dialog), chat.window().widget());
}

// callbackQueryAnswer: a toast or an alert with its text, a link to open (games) once asked, nothing at all.
void Callback(ChatView &chat, std::int64_t message, const std::string &data, GtkWidget *button) {
  gtk_widget_set_sensitive(button, FALSE);
  const auto slot = std::weak_ptr<GtkWidget *>(SlotOf(button));
  const auto release = [slot] {
    if (const auto held = slot.lock()) gtk_widget_set_sensitive(*held, TRUE);
  };
  auto &client = chat.store().client();
  client.request<api::callbackQueryAnswer>(
      api::make_object<api::getCallbackQueryAnswer>(chat.chat(), message, api::make_object<api::callbackQueryPayloadData>(data)),
      chat.lifetime(),
      [&chat, release](api::callbackQueryAnswer &answer) {
        release();
        if (!answer.text_.empty()) {
          if (answer.show_alert_) ShowAlert(chat, answer.text_);
          else ShowToast(answer.text_);
        }
        if (!answer.url_.empty()) OpenWebLink(answer.url_, true);
      },
      [release](api::error &error) {
        release();
        ShowToast(error.message_);
      });
}

// A login button: Telegram asks whether to log in to the site as this account (and let the bot write), then gives
// the link with the authorization in it.
void LoginUrl(ChatView &chat, std::int64_t message, const api::inlineKeyboardButtonTypeLoginUrl &type) {
  auto &client = chat.store().client();
  const auto failed = [](const api::error &error) { ShowToast(error.message_); };
  const auto buttonId = type.id_;
  const auto fallback = type.url_;
  // LoginUrlInfo is one of two classes: the handler tells them apart itself.
  client.send(
      api::make_object<api::getLoginUrlInfo>(chat.chat(), message, buttonId),
      [&chat, message, buttonId, fallback, failed](Td::ObjectPtr info) {
        if (auto *error = Cast<api::error>(info.get())) {
          failed(*error);
          return;
        }
        if (const auto open = Cast<api::loginUrlInfoOpen>(info.get())) {
          // Telegram tells when the address needs no question (a domain it trusts).
          OpenWebLink(open->url_, !open->skip_confirmation_);
          return;
        }
        const auto confirm = Cast<api::loginUrlInfoRequestConfirmation>(info.get());
        if (!confirm) return;
        auto &store = chat.store();
        const auto self = store.user(store.selfId());
        const auto bot = store.user(confirm->bot_user_id_);
        auto text = Tr("lng_url_auth_open_confirm", {{"link", confirm->url_}}) + "\n\n"
            + Tr("lng_url_auth_login_option", {{"domain", confirm->domain_}, {"user", self ? Td::DisplayName(*self) : std::string()}});
        auto *dialog = adw_alert_dialog_new(nullptr, text.c_str());
        GtkCheckButton *allow = nullptr;
        if (confirm->request_write_access_) {
          allow = GTK_CHECK_BUTTON(gtk_check_button_new_with_label(
              Tr("lng_url_auth_allow_messages", {{"bot", bot ? Td::DisplayName(*bot) : std::string()}}).c_str()));
          gtk_check_button_set_active(allow, TRUE);
          adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), GTK_WIDGET(allow));
        }
        adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", Tr("lng_cancel").c_str(), "open",
                                       Tr("lng_open_link").c_str(), nullptr);
        adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "open", ADW_RESPONSE_SUGGESTED);
        adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "open");
        const auto token = chat.lifetime().token();
        const auto url = fallback;
        const auto asked = confirm->url_;
        Connect<void(AdwAlertDialog *, const char *)>(
            dialog, "response", [&chat, token, allow, message, buttonId, url, asked](AdwAlertDialog *, const char *response) {
              if (token.expired() || g_strcmp0(response, "open") != 0) return;
              const auto write = allow && gtk_check_button_get_active(allow);
              chat.store().client().request<api::httpUrl>(
                  api::make_object<api::getLoginUrl>(chat.chat(), message, buttonId, write), chat.lifetime(),
                  [](api::httpUrl &result) { OpenUri(result.url_); },
                  // Telegram couldn't sign the link: the plain one opens, as the phone apps do; asked about if it
                  // isn't the one the question showed.
                  [url, asked](api::error &) { OpenWebLink(url, url != asked); });
            });
        chat.holdDialog(ADW_DIALOG(dialog));
        adw_dialog_present(ADW_DIALOG(dialog), chat.window().widget());
      },
      chat.lifetime());
}

void Unsupported() {
  ShowToast(Translated("This button isn't supported here", "Эта кнопка здесь не поддерживается",
                       "Ця кнопка тут не підтримується"));
}

// What a tap does; empty for a button that does nothing here (it is shown insensitive).
std::function<void()> ActionOf(ChatView &chat, const MessageItem &item, const api::inlineKeyboardButton &button,
                               GtkWidget *widget) {
  const auto type = button.type_.get();
  const auto message = item.id();
  if (const auto url = Cast<api::inlineKeyboardButtonTypeUrl>(type)) {
    return [link = url->url_] { OpenWebLink(link, true); };
  } else if (const auto app = Cast<api::inlineKeyboardButtonTypeWebApp>(type)) {
    // This interface has no web view: the browser shows the app, without the account's data.
    return [link = app->url_] { OpenWebLink(link, true); };
  } else if (const auto login = Cast<api::inlineKeyboardButtonTypeLoginUrl>(type)) {
    return [&chat, message, id = login->id_, url = login->url_] {
      auto type = api::inlineKeyboardButtonTypeLoginUrl(url, id, std::string());
      LoginUrl(chat, message, type);
    };
  } else if (const auto callback = Cast<api::inlineKeyboardButtonTypeCallback>(type)) {
    return [&chat, message, data = callback->data_, widget] { Callback(chat, message, data, widget); };
  } else if (const auto copy = Cast<api::inlineKeyboardButtonTypeCopyText>(type)) {
    return [text = copy->text_, widget] {
      gdk_clipboard_set_text(gtk_widget_get_clipboard(widget), text.c_str());
      ShowToast(Tr("lng_text_copied"));
    };
  } else if (const auto user = Cast<api::inlineKeyboardButtonTypeUser>(type)) {
    return [id = user->user_id_] { HandleLink("tg-user:" + std::to_string(id)); };
  } else if (const auto inlineQuery = Cast<api::inlineKeyboardButtonTypeSwitchInline>(type)) {
    // "@bot query" into the field of this chat; other chats to choose from would need the forward picker.
    const auto sender = Cast<api::messageSenderUser>(item.data->sender_id_.get());
    const auto bot = sender ? chat.store().user(sender->user_id_) : nullptr;
    if (!bot || bot->username.empty()) return nullptr;
    return [&chat, text = "@" + bot->username + " " + inlineQuery->query_] { chat.putInField(text); };
  } else if (Cast<api::inlineKeyboardButtonTypeCallbackWithPassword>(type) || Cast<api::inlineKeyboardButtonTypeCallbackGame>(type)
             || Cast<api::inlineKeyboardButtonTypeBuy>(type)) {
    return [] { Unsupported(); };
  }
  return nullptr;  // inlineKeyboardButtonTypeDisabled, and whatever is newer than this build.
}

}  // namespace

GtkWidget *MakeInlineKeyboard(ChatView &chat, const MessageItem &item, std::vector<std::function<void()>> &taps) {
  const auto markup = item.data ? Cast<api::replyMarkupInlineKeyboard>(item.data->reply_markup_.get()) : nullptr;
  if (!markup || markup->rows_.empty()) return nullptr;
  auto *keyboard = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_widget_add_css_class(keyboard, "inline-keyboard");
  for (const auto &row : markup->rows_) {
    auto *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_box_set_homogeneous(GTK_BOX(line), TRUE);
    unsigned columns = 0;
    for (const auto &button : row) {
      if (!button) continue;
      if (columns == 5) {
        gtk_box_append(GTK_BOX(keyboard), line);
        line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        gtk_box_set_homogeneous(GTK_BOX(line), TRUE);
        columns = 0;
      }
      auto *widget = gtk_button_new_with_label(button->text_.c_str());
      gtk_widget_add_css_class(widget, "inline-keyboard-button");
      gtk_widget_set_hexpand(widget, TRUE);
      if (auto *label = gtk_button_get_child(GTK_BUTTON(widget)); GTK_IS_LABEL(label)) {
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
      }
      auto action = ActionOf(chat, item, *button, widget);
      if (action) {
        taps.push_back(action);
        OnClicked(widget, [action = std::move(action)] { action(); });
      } else {
        gtk_widget_set_sensitive(widget, FALSE);
      }
      gtk_box_append(GTK_BOX(line), widget);
      ++columns;
    }
    if (columns) gtk_box_append(GTK_BOX(keyboard), line);
    else g_object_unref(g_object_ref_sink(line));
  }
  return keyboard;
}

std::string DescribeInlineKeyboard(GtkWidget *keyboard) {
  auto out = std::string("[");
  for (auto *line = gtk_widget_get_first_child(keyboard); line; line = gtk_widget_get_next_sibling(line)) {
    if (out.size() > 1) out += "|";
    auto first = true;
    for (auto *button = gtk_widget_get_first_child(line); button; button = gtk_widget_get_next_sibling(button)) {
      if (!first) out += " ";
      first = false;
      out += std::string("\"") + gtk_button_get_label(GTK_BUTTON(button)) + "\"";
      if (!gtk_widget_get_sensitive(button)) out += "*";
    }
  }
  return out + "]";
}

}  // namespace Contrail
