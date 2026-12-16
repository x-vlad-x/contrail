#include "text.hpp"

#include "chat_view.hpp"
#include "layout.hpp"
#include "main_window.hpp"
#include "proxy.hpp"
#include "scroll_helpers.hpp"
#include "td/strings.hpp"
#include "test_hooks.hpp"

#include <algorithm>
#include <limits>
#include <memory>
#include <set>
#include <vector>

namespace Contrail {
namespace {

namespace api = Td::api;

constexpr char kSpoilerHref[] = "spoiler:";

// In UTF-8 bytes of the text.
struct Tag {
  std::size_t start = 0;
  std::size_t end = 0;
  std::string open;
  std::string close;
  std::string href;  // Links, and spoilers to be tapped.
  bool spoiler = false;
  bool web = false;     // A link out of the app or to Telegram's own, not a mention, hashtag or command.
  bool hidden = false;  // A web link whose text says something else.
};

// The byte in `text` where an entity ends. Its offset and length are the server's: their sum may not fit in an int.
std::size_t EntityEnd(std::string_view text, const api::textEntity &entity) {
  const auto end = std::int64_t(entity.offset_) + entity.length_;
  return Utf8Offset(text, int(std::min<std::int64_t>(end, std::numeric_limits<int>::max())));
}

// The tags of a text with spoilers hidden and links in place; what a label shows is chosen from these.
std::vector<Tag> CollectTags(const api::formattedText &text) {
  auto tags = std::vector<Tag>();
  for (const auto &entity : text.entities_) {
    if (!entity || !entity->type_ || entity->length_ <= 0 || entity->offset_ < 0) continue;
    const auto start = Utf8Offset(text.text_, entity->offset_);
    const auto end = EntityEnd(text.text_, *entity);
    if (start >= end) continue;
    const auto part = text.text_.substr(start, end - start);
    const auto add = [&](std::string open, std::string close) {
      tags.push_back({start, end, std::move(open), std::move(close)});
    };
    const auto link = [&](std::string href) {
      add("<a href=\"" + Escape(href) + "\">", "</a>");
      tags.back().href = std::move(href);
    };
    const auto web = [&](std::string href) {
      link(std::move(href));
      tags.back().web = true;
    };
    switch (entity->type_->get_id()) {
      case api::textEntityTypeBold::ID: add("<b>", "</b>"); break;
      case api::textEntityTypeItalic::ID: add("<i>", "</i>"); break;
      case api::textEntityTypeUnderline::ID: add("<u>", "</u>"); break;
      case api::textEntityTypeStrikethrough::ID: add("<s>", "</s>"); break;
      case api::textEntityTypeCode::ID:
      case api::textEntityTypePre::ID:
      case api::textEntityTypePreCode::ID: add("<tt>", "</tt>"); break;
      case api::textEntityTypeBlockQuote::ID:
      case api::textEntityTypeExpandableBlockQuote::ID: add("<i>", "</i>"); break;
      case api::textEntityTypeUrl::ID:
        web(g_ascii_strncasecmp(part.c_str(), "http", 4) == 0 ? part : "https://" + part);
        break;
      case api::textEntityTypeTextUrl::ID: {
        const auto &url = static_cast<const api::textEntityTypeTextUrl &>(*entity->type_).url_;
        web(url);
        tags.back().hidden = IsHiddenLink(part, url);
        break;
      }
      case api::textEntityTypeEmailAddress::ID: web("mailto:" + part); break;
      case api::textEntityTypePhoneNumber::ID: web("tel:" + part); break;
      case api::textEntityTypeMention::ID: link("tg-mention:" + part); break;
      case api::textEntityTypeMentionName::ID:
        link("tg-user:" + std::to_string(static_cast<const api::textEntityTypeMentionName &>(*entity->type_).user_id_));
        break;
      case api::textEntityTypeHashtag::ID:
      case api::textEntityTypeCashtag::ID: link("tg-hashtag:" + part); break;
      case api::textEntityTypeBotCommand::ID: link("tg-command:" + part); break;
      case api::textEntityTypeSpoiler::ID:
        add("<span background=\"#808080\" foreground=\"#808080\">", "</span>");
        tags.back().spoiler = true;
        break;
      default: break;
    }
  }
  return tags;
}

std::vector<Tag> ShownTags(std::vector<Tag> tags, bool revealSpoilers, bool links) {
  std::erase_if(tags, [&](const Tag &tag) {
    return tag.spoiler ? revealSpoilers : (!links && tag.open.starts_with("<a "));
  });
  if (links) {
    for (auto &tag : tags) {
      if (!tag.spoiler) continue;
      tag.open = "<a href=\"spoiler:\"><span background=\"#808080\" foreground=\"#808080\" underline=\"none\">";
      tag.close = "</span></a>";
      tag.href = kSpoilerHref;
    }
  }
  return tags;
}

std::string MarkupOf(const std::string &text, const std::vector<Tag> &tags) {
  if (tags.empty()) return Escape(text);
  // Split the text at every tag boundary and wrap each piece into the tags covering it: Pango needs
  // strictly nested tags, Telegram entities can overlap.
  auto bounds = std::set<std::size_t>{0, text.size()};
  for (const auto &tag : tags) {
    bounds.insert(tag.start);
    bounds.insert(tag.end);
  }
  auto result = std::string();
  for (auto it = bounds.begin(); it != bounds.end(); ++it) {
    const auto next = std::next(it);
    if (next == bounds.end()) break;
    const auto from = *it, till = *next;
    auto active = std::vector<const Tag *>();
    auto hasLink = false;
    for (const auto &tag : tags) {
      if (tag.start > from || tag.end < till) continue;
      // Links can't be nested in Pango: keep only the outermost one.
      if (tag.open.starts_with("<a ")) {
        if (hasLink) continue;
        hasLink = true;
      }
      active.push_back(&tag);
    }
    for (const auto *tag : active) result += tag->open;
    result += Escape(text.substr(from, till - from));
    for (auto i = active.rbegin(); i != active.rend(); ++i) result += (*i)->close;
  }
  return result;
}

struct LabelText {
  std::string text;
  std::vector<Tag> tags;
  bool revealed = false;
};

const Tag *LinkAt(GtkWidget *label, const LabelText &data, double x, double y) {
  auto offsetX = 0, offsetY = 0;
  gtk_label_get_layout_offsets(GTK_LABEL(label), &offsetX, &offsetY);
  auto index = 0, trailing = 0;
  if (!pango_layout_xy_to_index(gtk_label_get_layout(GTK_LABEL(label)), int((x - offsetX) * PANGO_SCALE),
                                int((y - offsetY) * PANGO_SCALE), &index, &trailing)) {
    return nullptr;
  }
  // A hidden spoiler over a link is a spoiler first.
  const Tag *found = nullptr;
  for (const auto &tag : data.tags) {
    if (std::size_t(index) < tag.start || std::size_t(index) >= tag.end) continue;
    if (tag.spoiler && !data.revealed) return &tag;
    if (!tag.href.empty() && !tag.spoiler && !found) found = &tag;
  }
  return found;
}

void ApplyLabelText(GtkWidget *label, LabelText *data) {
  gtk_label_set_markup(GTK_LABEL(label), MarkupOf(data->text, ShownTags(data->tags, data->revealed, true)).c_str());
  DisableLabelGestures(label);
}

// A tap on a spoiler reveals the label's spoilers, on a link opens it.
void TapTag(GtkWidget *label, LabelText *data, const Tag &tag) {
  if (tag.spoiler && !data->revealed) {
    data->revealed = true;
    ApplyLabelText(label, data);
    return;
  }
  // Copies: opening may destroy the label (another chat opens).
  const auto href = tag.href;
  const auto hidden = tag.hidden;
  if (href.empty() || tag.spoiler) return;
  if (tag.web) {
    OpenWebLink(href, hidden);
  } else {
    HandleLink(href);
  }
}

GtkWidget *MakeLabel(std::string text, std::vector<Tag> tags) {
  auto *label = gtk_label_new(nullptr);
  ConfigureMessageWrapping(GTK_LABEL(label));
  gtk_label_set_xalign(GTK_LABEL(label), 0);
  gtk_label_set_selectable(GTK_LABEL(label), FALSE);
  gtk_widget_set_focusable(label, FALSE);
  gtk_widget_add_css_class(label, "message-text");
  auto data = std::make_unique<LabelText>();
  data->text = std::move(text);
  data->tags = std::move(tags);
  auto *raw = AttachData(label, "contrail-text", std::move(data));
  if (raw->tags.empty()) {
    gtk_label_set_text(GTK_LABEL(label), raw->text.c_str());
    return label;
  }
  // Doesn't claim the touch: the scrolled chat takes it as soon as the finger moves.
  auto *click = gtk_gesture_click_new();
  g_object_set_data(G_OBJECT(click), "contrail-own", GINT_TO_POINTER(1));
  gtk_widget_add_controller(label, GTK_EVENT_CONTROLLER(click));
  ApplyLabelText(label, raw);
  Connect<void(GtkGestureClick *, int, double, double)>(click, "released",
      [label, raw](GtkGestureClick *, int, double x, double y) {
        if (const auto *link = TapAllowed() ? LinkAt(label, *raw, x, y) : nullptr) TapTag(label, raw, *link);
      });
  return label;
}

// An invite link (t.me/+..., joinchat): a chat already joined opens at once; otherwise its name and members, and
// joining on Join (or asking to, for a chat that approves its members), then it opens.
void OpenInvite(MainWindow &window, const std::string &link, const api::chatInviteLinkInfo &info) {
  if (info.chat_id_ && info.accessible_for_ == 0) {
    window.openChat(info.chat_id_);
    return;
  }
  if (!window.widget()) return;
  const auto channel = info.type_ && info.type_->get_id() == api::inviteLinkChatTypeChannel::ID;
  const auto members = TrCount(channel ? "lng_chat_status_subscribers" : "lng_chat_status_members", info.member_count_);
  const auto join = Tr(info.creates_join_request_ ? "lng_group_request_to_join"
                       : channel                 ? "lng_profile_join_channel"
                                                 : "lng_profile_join_group");
  auto body = members;
  if (!info.description_.empty()) body += "\n\n" + info.description_;
  auto *dialog = adw_alert_dialog_new(info.title_.c_str(), body.c_str());
  adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", Tr("lng_cancel").c_str(), "join", join.c_str(),
                                 nullptr);
  adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "join", ADW_RESPONSE_SUGGESTED);
  adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
  Connect<void(AdwAlertDialog *, const char *)>(dialog, "response",
      [link, action = window.accountAction(), &window](AdwAlertDialog *, const char *response) {
    if (g_strcmp0(response, "join") != 0) return;
    action.send(api::make_object<api::joinChatByInviteLink>(link), [&window, action](Td::ObjectPtr object) {
      if (!object) return;
      if (object->get_id() == api::chat::ID) {
        window.openChat(action.context(), static_cast<api::chat &>(*object).id_);
      } else if (object->get_id() == api::error::ID) {
        // A chat that approves its members: the request went, and the server says so.
        ShowToast(static_cast<api::error &>(*object).message_);
      }
    });
  });
  if (DebugMode()) g_message("invite: title=\"%s\" body=\"%s\" join=\"%s\"", info.title_.c_str(),
                                            body.c_str(), join.c_str());
  adw_dialog_present(ADW_DIALOG(dialog), window.widget());
}

}  // namespace

std::size_t Utf8Offset(std::string_view text, int utf16Offset) {
  auto units = 0;
  auto index = std::size_t(0);
  while (index < text.size() && units < utf16Offset) {
    const auto lead = static_cast<unsigned char>(text[index]);
    const auto length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
    const auto width = length == 4 ? 2 : 1;  // Beyond the first plane: a surrogate pair.
    if (units + width > utf16Offset) break;
    units += width;
    index = std::min(index + length, text.size());
  }
  return index;
}

std::string ToMarkup(const api::formattedText &text, bool revealSpoilers, bool links) {
  return MarkupOf(text.text_, ShownTags(CollectTags(text), revealSpoilers, links));
}

GtkWidget *MakeTextLabel(const api::formattedText &text) {
  return MakeLabel(text.text_, CollectTags(text));
}

GtkWidget *MakeTextLabel(const std::string &text) {
  return MakeLabel(text, {});
}

void HandleLink(const std::string &href) {
  auto *window = GetApp().window;
  if (!window || !window->accountContext()) return;
  const auto context = window->accountContext();
  const auto open = [window, context](Td::api::chat &chat) { window->openChat(*context, chat.id_); };
  const auto failed = [](api::error &error) { ShowToast(error.message_); };
  if (href.starts_with("tg-mention:")) {
    auto name = href.substr(std::string_view("tg-mention:").size());
    if (name.starts_with('@')) name.erase(0, 1);
    window->startLinkAction().request<api::chat>(api::make_object<api::searchPublicChat>(name), open, failed);
  } else if (href.starts_with("tg-user:")) {
    const auto id = std::atoll(href.c_str() + std::string_view("tg-user:").size());
    window->startLinkAction().request<api::chat>(api::make_object<api::createPrivateChat>(id, false), open, failed);
  } else if (href.starts_with("tg-hashtag:")) {
    // As in 0.3.1: the chat list searches for it.
    window->searchChats(href.substr(std::string_view("tg-hashtag:").size()));
  } else if (href.starts_with("tg-command:")) {
    // Into the field, for the user to send: a tap alone doesn't write to the chat.
    if (auto *chat = window->chatView()) chat->putInField(href.substr(std::string_view("tg-command:").size()));
  } else {
    OpenWebLink(href, false);
  }
}

void OpenTelegramLink(const std::string &href) {
  auto *window = GetApp().window;
  if (!window || !window->store()) return;
  const auto action = window->startLinkAction();
  // What isn't routed here yet: a web link goes to the browser (which may hand it back), a tg:// one can't.
  const auto elsewhere = [href] {
    if (g_ascii_strncasecmp(href.c_str(), "tg:", 3) == 0) {
      ShowToast(Translated("This link can't be opened yet", "Эта ссылка пока не открывается",
                           "Це посилання поки не відкривається"));
    } else {
      OpenUri(href);
    }
  };
  const auto openChat = [window, action](api::chat &chat) { window->openChat(action.context(), chat.id_); };
  const auto failed = [](api::error &error) { ShowToast(error.message_); };
  action.send(
      api::make_object<api::getInternalLinkType>(href),
      [window, action, elsewhere, openChat, failed](Td::ObjectPtr object) {
        if (!object) return;
        switch (object->get_id()) {
          case api::internalLinkTypePublicChat::ID: {
            const auto &type = static_cast<api::internalLinkTypePublicChat &>(*object);
            action.request<api::chat>(api::make_object<api::searchPublicChat>(type.chat_username_),
                                      openChat, failed);
            break;
          }
          case api::internalLinkTypeBotStart::ID: {
            // The bot's chat opens; its start button is the user's to press.
            const auto &type = static_cast<api::internalLinkTypeBotStart &>(*object);
            action.request<api::chat>(api::make_object<api::searchPublicChat>(type.bot_username_),
                                      openChat, failed);
            break;
          }
          case api::internalLinkTypeMessage::ID: {
            const auto &type = static_cast<api::internalLinkTypeMessage &>(*object);
            action.request<api::messageLinkInfo>(
                api::make_object<api::getMessageLinkInfo>(type.url_),
                [window, action](api::messageLinkInfo &info) {
                  const auto message = info.message_ ? info.message_->id_ : 0;
                  const auto forum = info.topic_id_ && info.topic_id_->get_id() == api::messageTopicForum::ID
                                         ? static_cast<const api::messageTopicForum *>(info.topic_id_.get())
                                         : nullptr;
                  if (forum && forum->forum_topic_id_) {
                    window->openTopic(action.context(), info.chat_id_, forum->forum_topic_id_, message);
                  } else if (info.chat_id_) {
                    window->openChat(action.context(), info.chat_id_, message);
                  }
                },
                failed);
            break;
          }
          case api::internalLinkTypeUserPhoneNumber::ID: {
            const auto &type = static_cast<api::internalLinkTypeUserPhoneNumber &>(*object);
            action.request<api::user>(
                api::make_object<api::searchUserByPhoneNumber>(type.phone_number_, false),
                [action, openChat, failed](api::user &user) {
                  action.request<api::chat>(api::make_object<api::createPrivateChat>(user.id_, false),
                                            openChat, failed);
                },
                failed);
            break;
          }
          case api::internalLinkTypeChatInvite::ID: {
            const auto link = static_cast<api::internalLinkTypeChatInvite &>(*object).invite_link_;
            action.request<api::chatInviteLinkInfo>(
                api::make_object<api::checkChatInviteLink>(link),
                [window, link](api::chatInviteLinkInfo &info) { OpenInvite(*window, link, info); },
                [](api::error &) { ShowToast(Tr("lng_group_invite_bad_link")); });
            break;
          }
          case api::internalLinkTypeSettings::ID: window->openSettings(); break;
          case api::internalLinkTypeProxy::ID:
            ConfirmAddProxy(*window, std::move(static_cast<api::internalLinkTypeProxy &>(*object).proxy_));
            break;
          default: elsewhere(); break;
        }
      });
}

namespace {

// The question before a link the user hasn't seen whole: its whole address, to read, select or copy.
void AskToOpen(const std::string &url) {
  auto *window = GetApp().window;
  if (!window || !window->widget()) return;
  const auto shown = DisplayedLink(url);
  auto *address = gtk_label_new(shown.c_str());
  gtk_label_set_selectable(GTK_LABEL(address), TRUE);
  // Focused, it would open selected whole; it is selected with a finger, and copied with Copy Link.
  gtk_widget_set_focusable(address, FALSE);
  gtk_label_set_wrap(GTK_LABEL(address), TRUE);
  gtk_label_set_wrap_mode(GTK_LABEL(address), PANGO_WRAP_CHAR);
  // Pango puts a hyphen where it breaks a word: in an address it would look like a part of it.
  auto *attributes = pango_attr_list_new();
  pango_attr_list_insert(attributes, pango_attr_insert_hyphens_new(FALSE));
  gtk_label_set_attributes(GTK_LABEL(address), attributes);
  pango_attr_list_unref(attributes);
  gtk_label_set_xalign(GTK_LABEL(address), 0);
  // A long address scrolls inside the question instead of pushing its buttons off the screen.
  auto *scroll = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
  gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 240);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), address);
  auto *dialog = adw_alert_dialog_new(Tr("lng_open_this_link").c_str(), nullptr);
  adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), scroll);
  adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", Tr("lng_cancel").c_str(), "copy",
                                 Tr("lng_context_copy_link").c_str(), "open", Tr("lng_open_link").c_str(), nullptr);
  adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "open", ADW_RESPONSE_SUGGESTED);
  adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
  // Enter doesn't open.
  adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "cancel");
  Connect<void(AdwAlertDialog *, const char *)>(dialog, "response",
      [url, shown](AdwAlertDialog *dialog, const char *response) {
    if (g_strcmp0(response, "open") == 0) {
      OpenUri(url);
    } else if (g_strcmp0(response, "copy") == 0) {
      gdk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(dialog)), shown.c_str());
      ShowToast(Tr("lng_channel_public_link_copied"));
    }
  });
  adw_dialog_present(ADW_DIALOG(dialog), window->widget());
}

}  // namespace

bool LinkShownIn(const api::formattedText &text, const std::string &url) {
  for (const auto &entity : text.entities_) {
    if (!entity || !entity->type_ || entity->length_ <= 0 || entity->offset_ < 0) continue;
    const auto id = entity->type_->get_id();
    if (id != api::textEntityTypeUrl::ID && id != api::textEntityTypeTextUrl::ID) continue;
    const auto start = Utf8Offset(text.text_, entity->offset_);
    const auto end = EntityEnd(text.text_, *entity);
    if (start < end && !IsHiddenLink(std::string_view(text.text_).substr(start, end - start), url)) return true;
  }
  return false;
}

void OpenWebLink(const std::string &url, bool hidden) {
  if (url.empty()) return;
  if (IsTelegramLink(url)) {
    OpenTelegramLink(url);
  } else if (LinkNeedsQuestion(url, hidden)) {
    AskToOpen(url);
  } else {
    OpenUri(url);
  }
}

bool DebugTapLabel(GtkWidget *label, const std::string &part) {
  auto *data = static_cast<LabelText *>(g_object_get_data(G_OBJECT(label), "contrail-text"));
  if (!data || part.empty()) return false;
  const Tag *found = nullptr;
  for (const auto &tag : data->tags) {
    const auto hidden = tag.spoiler && !data->revealed;
    if ((!hidden && (tag.href.empty() || tag.spoiler))
        || data->text.substr(tag.start, tag.end - tag.start).find(part) == std::string::npos) {
      continue;
    }
    // A hidden spoiler over a link is a spoiler first, as for a finger.
    if (!found || hidden) found = &tag;
    if (hidden) break;
  }
  if (!found) return false;
  g_message("chat tap: %s \"%s\"", (found->spoiler && !data->revealed) ? "spoiler" : found->href.c_str(),
            data->text.substr(found->start, found->end - found->start).c_str());
  TapTag(label, data, *found);
  return true;
}

std::string ShortCount(std::int64_t count) {
  const auto shorten = [](std::int64_t value, std::int64_t unit, const char *suffix) {
    const auto tenths = value / (unit / 10);
    auto result = std::to_string(tenths / 10);
    if (tenths % 10) result += "." + std::to_string(tenths % 10);
    return result + suffix;
  };
  if (count >= 1'000'000) return shorten(count, 1'000'000, "M");
  if (count >= 1'000) return shorten(count, 1'000, "K");
  return std::to_string(count);
}

}  // namespace Contrail
