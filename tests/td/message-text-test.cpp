// Texts of messages, on made-up messages: no network, no account. The list below must follow TDLib's schema: a new
// type of content fails /message-text/schema until it is in the list and in the table of message_text.cpp.
#include "td/message_text.hpp"
#include "links.hpp"
#include "text.hpp"

#include <glib.h>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <limits>
#include <map>
#include <regex>
#include <set>
#include <string>

#define CONTENT_TYPES(X) \
  X(messageText) \
  X(messageRichMessage) \
  X(messageWidget) \
  X(messageAnimation) \
  X(messageAudio) \
  X(messageDocument) \
  X(messagePaidMedia) \
  X(messagePhoto) \
  X(messageSticker) \
  X(messageVideo) \
  X(messageVideoNote) \
  X(messageVoiceNote) \
  X(messageExpiredPhoto) \
  X(messageExpiredVideo) \
  X(messageExpiredVideoNote) \
  X(messageExpiredVoiceNote) \
  X(messageLiveLocation) \
  X(messageLocation) \
  X(messageVenue) \
  X(messageContact) \
  X(messageAnimatedEmoji) \
  X(messageDice) \
  X(messageGame) \
  X(messagePoll) \
  X(messageStakeDice) \
  X(messageStory) \
  X(messageChecklist) \
  X(messageInvoice) \
  X(messageCall) \
  X(messageGroupCall) \
  X(messageVideoChatScheduled) \
  X(messageVideoChatStarted) \
  X(messageVideoChatEnded) \
  X(messageInviteVideoChatParticipants) \
  X(messagePollOptionAdded) \
  X(messagePollOptionDeleted) \
  X(messageBasicGroupChatCreate) \
  X(messageSupergroupChatCreate) \
  X(messageChatChangeTitle) \
  X(messageChatChangePhoto) \
  X(messageChatDeletePhoto) \
  X(messageChatOwnerLeft) \
  X(messageChatOwnerChanged) \
  X(messageChatHasProtectedContentToggled) \
  X(messageChatHasProtectedContentDisableRequested) \
  X(messageChatAddMembers) \
  X(messageChatJoinByLink) \
  X(messageChatJoinByRequest) \
  X(messageChatJoinFromCommunity) \
  X(messageChatDeleteMember) \
  X(messageChatAddedToCommunity) \
  X(messageChatRemovedFromCommunity) \
  X(messageChatUpgradeTo) \
  X(messageChatUpgradeFrom) \
  X(messagePinMessage) \
  X(messageScreenshotTaken) \
  X(messageChatSetBackground) \
  X(messageChatSetTheme) \
  X(messageChatSetMessageAutoDeleteTime) \
  X(messageChatBoost) \
  X(messageForumTopicCreated) \
  X(messageForumTopicEdited) \
  X(messageForumTopicIsClosedToggled) \
  X(messageForumTopicIsHiddenToggled) \
  X(messageSuggestProfilePhoto) \
  X(messageSuggestBirthdate) \
  X(messageCustomServiceAction) \
  X(messageGameScore) \
  X(messageManagedBotCreated) \
  X(messageBotInvite) \
  X(messagePaymentSuccessful) \
  X(messagePaymentSuccessfulBot) \
  X(messagePaymentRefunded) \
  X(messageGiftedPremium) \
  X(messagePremiumGiftCode) \
  X(messageGiveawayCreated) \
  X(messageGiveaway) \
  X(messageGiveawayCompleted) \
  X(messageGiveawayWinners) \
  X(messageGiftedStars) \
  X(messageGiftedGrams) \
  X(messageGiveawayPrizeStars) \
  X(messageTonWalletTransfer) \
  X(messageTonConnectRequest) \
  X(messageGift) \
  X(messageUpgradedGift) \
  X(messageRefundedUpgradedGift) \
  X(messageUpgradedGiftPurchaseOffer) \
  X(messageUpgradedGiftPurchaseOfferRejected) \
  X(messageUpgradedGiftOnChainPurchaseOffer) \
  X(messagePaidMessagesRefunded) \
  X(messagePaidMessagePriceChanged) \
  X(messageDirectMessagePriceChanged) \
  X(messageUnpaidMessagesAllowedByLink) \
  X(messageChecklistTasksDone) \
  X(messageChecklistTasksAdded) \
  X(messageSuggestedPostApprovalFailed) \
  X(messageSuggestedPostApproved) \
  X(messageSuggestedPostDeclined) \
  X(messageSuggestedPostPaid) \
  X(messageSuggestedPostRefunded) \
  X(messageContactRegistered) \
  X(messageUsersShared) \
  X(messageChatShared) \
  X(messageBotWriteAccessAllowed) \
  X(messageWebAppDataSent) \
  X(messageWebAppDataReceived) \
  X(messagePassportDataSent) \
  X(messagePassportDataReceived) \
  X(messageProximityAlertTriggered) \
  X(messageUnsupported)

// g_assert_cmpstr keeps the pointer it is given: a temporary string would be gone by then.
#define CHECK_TEXT(actual, expected)                \
  do {                                              \
    const auto checked = std::string(actual);       \
    g_assert_cmpstr(checked.c_str(), ==, expected); \
  } while (false)

namespace Contrail {

// text.cpp reaches the main window, which restarts the program in main.cpp: never here.
void RestartWithoutWindow(const std::string &, const std::string &) {}
void RestartIntoUpdate() {}

namespace {

namespace api = Td::api;
using Td::ContentKind;

constexpr auto kSelf = std::int64_t(1);
constexpr auto kAnna = std::int64_t(2);
constexpr auto kBoris = std::int64_t(3);
constexpr auto kClara = std::int64_t(4);
constexpr auto kPrivate = std::int64_t(2);
constexpr auto kGroup = std::int64_t(-100);
constexpr auto kChannel = std::int64_t(-200);
constexpr auto kSaved = std::int64_t(1);

class SilentTransport final : public Td::Transport {
 public:
  explicit SilentTransport(Sink &sink) : _sink(sink) {}
  void start(Sink sink) override { _sink = std::move(sink); }
  void send(std::uint64_t id, Td::FunctionPtr function) override {}

 private:
  Sink &_sink;
};

struct Fixture {
  Td::Transport::Sink sink;
  Td::Client client;
  Td::Store store;

  Fixture()
      : client(std::make_unique<SilentTransport>(sink)),
        store(client, [](const api::message &) { return std::string(); }) {
    sink(0, api::make_object<api::updateOption>("my_id", api::make_object<api::optionValueInteger>(kSelf)));
    addUser(kSelf, "Me", "");
    addUser(kAnna, "Anna", "Smith");
    addUser(kBoris, "Boris", "");
    addUser(kClara, "Clara", "");
    addChat(kPrivate, "Anna Smith", api::make_object<api::chatTypePrivate>(kAnna));
    addChat(kSaved, "Saved", api::make_object<api::chatTypePrivate>(kSelf));
    addChat(kGroup, "Friends", api::make_object<api::chatTypeSupergroup>(100, false));
    addChat(kChannel, "News", api::make_object<api::chatTypeSupergroup>(200, true));
  }

  void addUser(std::int64_t id, const char *first, const char *last) {
    auto user = api::make_object<api::user>();
    user->id_ = id;
    user->first_name_ = first;
    user->last_name_ = last;
    sink(0, api::make_object<api::updateUser>(std::move(user)));
  }

  void addChat(std::int64_t id, const char *title, api::object_ptr<api::ChatType> type) {
    auto chat = api::make_object<api::chat>();
    chat->id_ = id;
    chat->title_ = title;
    chat->type_ = std::move(type);
    sink(0, api::make_object<api::updateNewChat>(std::move(chat)));
  }
};

[[nodiscard]] api::object_ptr<api::MessageSender> User(std::int64_t id) {
  return api::make_object<api::messageSenderUser>(id);
}

[[nodiscard]] api::object_ptr<api::formattedText> Formatted(const char *text) {
  return api::make_object<api::formattedText>(text, std::vector<api::object_ptr<api::textEntity>>());
}

[[nodiscard]] api::object_ptr<api::message> Message(api::object_ptr<api::MessageContent> content, std::int64_t chat,
                                                    std::int64_t from, bool outgoing = false) {
  auto message = api::make_object<api::message>();
  message->id_ = 10;
  message->chat_id_ = chat;
  if (from) message->sender_id_ = User(from);
  message->is_outgoing_ = outgoing;
  message->content_ = std::move(content);
  return message;
}

[[nodiscard]] api::object_ptr<api::message> Text(const char *text) {
  return Message(api::make_object<api::messageText>(Formatted(text), nullptr, nullptr), kGroup, kAnna);
}

template <typename Check>
void ForEachContent(Check check) {
#define X(type) check(#type, api::object_ptr<api::MessageContent>(api::make_object<api::type>()));
  CONTENT_TYPES(X)
#undef X
}

[[nodiscard]] std::set<std::string> SchemaTypes() {
  auto file = std::ifstream(TD_API_TL);
  g_assert_true(file.good());
  auto result = std::set<std::string>();
  const auto line = std::regex(R"(^(message[A-Za-z]*)\b.* = MessageContent;$)");
  for (auto text = std::string(); std::getline(file, text);) {
    if (text == "---functions---") break;
    if (auto match = std::smatch(); std::regex_match(text, match, line)) result.insert(match[1]);
  }
  return result;
}

void EveryTypeOfTheSchemaIsCovered() {
  auto listed = std::map<std::string, ContentKind>();
  ForEachContent([&](const char *name, api::object_ptr<api::MessageContent> content) {
    listed[name] = Td::ClassifyContent(*content);
  });
  const auto schema = SchemaTypes();
  g_assert_false(schema.empty());
  auto counts = std::map<ContentKind, int>();
  for (const auto &name : schema) {
    const auto found = listed.find(name);
    if (found == listed.end()) g_error("%s is in the schema but not in CONTENT_TYPES", name.c_str());
    if (found->second == ContentKind::Unknown) g_error("%s is missing from the table of message_text.cpp", name.c_str());
    ++counts[found->second];
  }
  for (const auto &[name, kind] : listed) {
    if (!schema.count(name)) g_error("%s is not in the schema any more", name.c_str());
  }
  g_print("# %d types: %d shown, %d service, %d fallback\n", int(schema.size()), counts[ContentKind::Shown],
          counts[ContentKind::Service], counts[ContentKind::Fallback]);
}

// Every field of a made-up object is empty or null, like the fields TDLib may leave out, from every kind of sender.
void EmptyFieldsAreSafe() {
  auto f = Fixture();
  ForEachContent([&](const char *name, api::object_ptr<api::MessageContent> content) {
    const auto service = Td::IsServiceMessage(*content);
    auto message = api::make_object<api::message>();
    message->content_ = std::move(content);
    const auto check = [&] {
      const auto text = Td::ServiceText(*message, f.store);
      const auto preview = Td::MessagePreview(*message, f.store);
      (void)Td::SenderPrefix(*message, f.store);
      if (!service) CHECK_TEXT(text, "");
      for (const auto &line : {text, preview}) {
        if (line.find("lng_") != std::string::npos) g_error("%s: no such string: %s", name, line.c_str());
        if (line.find('{') != std::string::npos) g_error("%s: left unfilled: %s", name, line.c_str());
      }
    };
    for (const auto chat : {std::int64_t(0), kPrivate, kSaved, kGroup, kChannel, std::int64_t(999)}) {
      message->chat_id_ = chat;
      for (const auto outgoing : {false, true}) {
        message->is_outgoing_ = outgoing;
        message->is_channel_post_ = (chat == kChannel);
        message->sender_id_ = nullptr;
        check();
        message->sender_id_ = User(kAnna);
        check();
        message->sender_id_ = User(999);
        check();
        message->sender_id_ = api::make_object<api::messageSenderChat>(chat);
        check();
      }
    }
    message->content_ = nullptr;
    check();
  });
  auto message = api::make_object<api::message>();
  auto lone = Td::MessagePreview(*message, f.store);
  CHECK_TEXT(lone, "");
}

void TextIsOneLine() {
  auto f = Fixture();
  const auto preview = Td::MessagePreview(*Text("  first\n\n  second\ttext "), f.store);
  CHECK_TEXT(preview, "first second text");
  const auto text = std::string(5000, 'a');
  const auto longer = Td::MessagePreview(*Text(text.c_str()), f.store);
  g_assert_cmpuint(longer.size(), <, 300);
}

void SpoilersStayHidden() {
  auto f = Fixture();
  auto entities = std::vector<api::object_ptr<api::textEntity>>();
  // UTF-16: the emoji takes two units.
  entities.push_back(api::make_object<api::textEntity>(7, 6, api::make_object<api::textEntityTypeSpoiler>()));
  auto text = api::make_object<api::formattedText>("\xF0\x9F\x98\x80 the secret end", std::move(entities));
  auto message = Message(api::make_object<api::messageText>(std::move(text), nullptr, nullptr), kPrivate, kAnna);
  const auto preview = Td::MessagePreview(*message, f.store);
  CHECK_TEXT(preview, "\xF0\x9F\x98\x80 the \xE2\x96\x92 end");
}

[[nodiscard]] api::object_ptr<api::RichText> Rich(const char *text) {
  return api::make_object<api::richTextPlain>(text);
}

// Shaped like the two posts seen as "Unsupported Message": a GIF with a paragraph, and a table with a button.
[[nodiscard]] api::object_ptr<api::richMessage> RichSample() {
  auto blocks = std::vector<api::object_ptr<api::PageBlock>>();
  blocks.push_back(api::make_object<api::pageBlockAnimation>(nullptr, nullptr, true, false));
  auto parts = std::vector<api::object_ptr<api::RichText>>();
  parts.push_back(api::make_object<api::richTextBold>(Rich("Hi")));
  parts.push_back(Rich(" there "));
  parts.push_back(api::make_object<api::richTextSpoiler>(Rich("secret")));
  parts.push_back(api::make_object<api::richTextCustomEmoji>(1, "\xF0\x9F\x8E\x89"));
  blocks.push_back(api::make_object<api::pageBlockParagraph>(api::make_object<api::richTexts>(std::move(parts))));
  blocks.push_back(api::make_object<api::pageBlockDivider>());
  auto cells = std::vector<std::vector<api::object_ptr<api::pageBlockTableCell>>>(2);
  const auto cell = [](const char *text, bool header) {
    return api::make_object<api::pageBlockTableCell>(Rich(text), header, 1, 1, nullptr, nullptr);
  };
  cells[0].push_back(cell("Name", true));
  cells[0].push_back(cell("Prize", true));
  cells[1].push_back(cell("Anna", false));
  cells[1].push_back(cell("A box", false));
  blocks.push_back(api::make_object<api::pageBlockTable>(nullptr, std::move(cells), false, false, false));
  auto buttons = std::vector<api::object_ptr<api::inlineButton>>();
  buttons.push_back(api::make_object<api::inlineButton>(
      Rich("Open"), nullptr, api::make_object<api::inlineKeyboardButtonTypeUrl>("https://example.org/")));
  blocks.push_back(api::make_object<api::pageBlockButtonRow>(std::move(buttons), nullptr));
  return api::make_object<api::richMessage>(std::move(blocks), false, true);
}

[[nodiscard]] bool HasEntity(const api::formattedText &text, std::int32_t type, const char *part) {
  // Entities count UTF-16 units.
  auto count = glong(0);
  auto *units = g_utf8_to_utf16(text.text_.c_str(), -1, nullptr, &count, nullptr);
  const auto found = std::any_of(text.entities_.begin(), text.entities_.end(), [&](const auto &entity) {
    if (entity->type_->get_id() != type || entity->offset_ + entity->length_ > count) return false;
    auto *covered = g_utf16_to_utf8(units + entity->offset_, entity->length_, nullptr, nullptr, nullptr);
    const auto same = (g_strcmp0(covered, part) == 0);
    g_free(covered);
    return same;
  });
  g_free(units);
  return found;
}

void RichMessagesAreText() {
  auto f = Fixture();
  auto message = Message(api::make_object<api::messageRichMessage>(RichSample()), kPrivate, kAnna);
  // One line, the spoiler hidden, no buttons; the GIF named first, as a caption would follow it.
  CHECK_TEXT(Td::MessagePreview(*message, f.store),
             "GIF, Hi there \xE2\x96\x92\xF0\x9F\x8E\x89 Name | Prize Anna | A box");
  g_assert_false(Td::IsServiceMessage(*message->content_));

  const auto text = Td::RichMessageText(*RichSample());
  CHECK_TEXT(text->text_,
             "GIF\n\nHi there secret\xF0\x9F\x8E\x89\n\nName | Prize\nAnna | A box\n\n[ Open ]");
  // HasEntity() counts UTF-16 units: the emoji before "Prize" takes two.
  g_assert_true(HasEntity(*text, api::textEntityTypeItalic::ID, "GIF"));
  g_assert_true(HasEntity(*text, api::textEntityTypeBold::ID, "Hi"));
  g_assert_true(HasEntity(*text, api::textEntityTypeSpoiler::ID, "secret"));
  g_assert_true(HasEntity(*text, api::textEntityTypeBold::ID, "Prize"));
  g_assert_true(HasEntity(*text, api::textEntityTypeTextUrl::ID, "Open"));
  g_assert_false(HasEntity(*text, api::textEntityTypeBold::ID, "Anna"));

  // A quote as a list item's first block stays on the mark's line, the line break outside the quote; an empty
  // table cell keeps its column.
  auto quoted = std::vector<api::object_ptr<api::PageBlock>>();
  quoted.push_back(api::make_object<api::pageBlockParagraph>(Rich("quoted")));
  auto inner = std::vector<api::object_ptr<api::PageBlock>>();
  inner.push_back(api::make_object<api::pageBlockBlockQuote>(std::move(quoted), nullptr));
  auto items = std::vector<api::object_ptr<api::pageBlockListItem>>();
  items.push_back(api::make_object<api::pageBlockListItem>(std::string(), std::move(inner), false, false, 0, std::string()));
  auto blocks = std::vector<api::object_ptr<api::PageBlock>>();
  blocks.push_back(api::make_object<api::pageBlockList>(std::move(items)));
  auto cells = std::vector<std::vector<api::object_ptr<api::pageBlockTableCell>>>(1);
  cells[0].push_back(api::make_object<api::pageBlockTableCell>(nullptr, false, 1, 1, nullptr, nullptr));
  cells[0].push_back(api::make_object<api::pageBlockTableCell>(Rich("B"), false, 1, 1, nullptr, nullptr));
  blocks.push_back(api::make_object<api::pageBlockTable>(nullptr, std::move(cells), false, false, false));
  const auto list = Td::RichMessageText(*api::make_object<api::richMessage>(std::move(blocks), false, true));
  CHECK_TEXT(list->text_, "\xE2\x80\xA2 quoted\n\n | B");
  g_assert_true(HasEntity(*list, api::textEntityTypeBlockQuote::ID, "quoted"));

  // Buttons are the chat's, not the chat list's, spaces between them included; a message of only buttons still
  // says something there.
  const auto buttons = [](bool text) {
    auto row = std::vector<api::object_ptr<api::inlineButton>>();
    for (const auto *name : {"Yes", "No"}) {
      row.push_back(api::make_object<api::inlineButton>(
          Rich(name), nullptr, api::make_object<api::inlineKeyboardButtonTypeUrl>("https://example.org/")));
    }
    auto blocks = std::vector<api::object_ptr<api::PageBlock>>();
    if (text) blocks.push_back(api::make_object<api::pageBlockParagraph>(Rich("Coming?")));
    blocks.push_back(api::make_object<api::pageBlockButtonRow>(std::move(row), nullptr));
    return api::make_object<api::richMessage>(std::move(blocks), false, true);
  };
  const auto preview = [&](bool text) {
    return Td::MessagePreview(*Message(api::make_object<api::messageRichMessage>(buttons(text)), kPrivate, kAnna),
                              f.store);
  };
  CHECK_TEXT(preview(true), "Coming?");
  CHECK_TEXT(preview(false), "Unsupported Message");
  CHECK_TEXT(Td::RichMessageText(*buttons(false))->text_, "[ Yes ]  [ No ]");
}

void MediaGoWithTheirCaption() {
  auto f = Fixture();
  const auto preview = [&](api::object_ptr<api::MessageContent> content) {
    return Td::MessagePreview(*Message(std::move(content), kPrivate, kAnna), f.store);
  };
  auto photo = api::make_object<api::messagePhoto>();
  CHECK_TEXT(preview(std::move(photo)), "Photo");
  photo = api::make_object<api::messagePhoto>();
  photo->caption_ = Formatted("at the sea");
  CHECK_TEXT(preview(std::move(photo)), "Photo, at the sea");
  photo = api::make_object<api::messagePhoto>();
  photo->caption_ = Formatted("once");
  photo->is_secret_ = true;
  CHECK_TEXT(preview(std::move(photo)), "Self-Destructing Photo");
  auto document = api::make_object<api::messageDocument>();
  document->document_ = api::make_object<api::document>();
  document->document_->file_name_ = "report.pdf";
  CHECK_TEXT(preview(std::move(document)), "report.pdf");
  auto audio = api::make_object<api::messageAudio>();
  audio->audio_ = api::make_object<api::audio>();
  audio->audio_->title_ = "Song";
  audio->audio_->performer_ = "Band";
  CHECK_TEXT(preview(std::move(audio)), "Band \xE2\x80\x93 Song");
  auto call = api::make_object<api::messageCall>();
  call->duration_ = 75;
  CHECK_TEXT(preview(std::move(call)), "Incoming call (1 min 15 s)");
  auto missed = api::make_object<api::messageCall>();
  missed->discard_reason_ = api::make_object<api::callDiscardReasonMissed>();
  CHECK_TEXT(preview(std::move(missed)), "Missed call");
  auto widget = api::make_object<api::messageWidget>();
  CHECK_TEXT(preview(std::move(widget)), "Widget");
  widget = api::make_object<api::messageWidget>();
  widget->caption_ = Formatted("Weather");
  CHECK_TEXT(preview(std::move(widget)), "Widget, Weather");
  CHECK_TEXT(Td::ServiceText(*Message(api::make_object<api::messageWidget>(), kPrivate, kAnna), f.store), "");
}

void ServiceLinesNameThePeople() {
  auto f = Fixture();
  const auto text = [&](api::object_ptr<api::MessageContent> content, std::int64_t from, std::int64_t chat = kGroup) {
    return Td::ServiceText(*Message(std::move(content), chat, from, from == kSelf), f.store);
  };
  using Ids = std::vector<std::int64_t>;
  CHECK_TEXT(text(api::make_object<api::messageChatAddMembers>(Ids{kBoris}), kAnna), "Anna Smith added Boris");
  CHECK_TEXT(text(api::make_object<api::messageChatAddMembers>(Ids{kAnna}), kAnna), "Anna Smith joined the group");
  CHECK_TEXT(text(api::make_object<api::messageChatAddMembers>(Ids{kBoris, kClara, kAnna}), kSelf), "Me added Boris, Clara and Anna Smith");
  CHECK_TEXT(text(api::make_object<api::messageChatDeleteMember>(kAnna), kAnna), "Anna Smith left the group");
  CHECK_TEXT(text(api::make_object<api::messageChatDeleteMember>(kBoris), kAnna), "Anna Smith removed Boris");
  CHECK_TEXT(text(api::make_object<api::messageChatDeleteMember>(555), kAnna), "Anna Smith removed Deleted Account");
  CHECK_TEXT(text(api::make_object<api::messageChatSetMessageAutoDeleteTime>(86400 * 2, 0), kSelf), "You set messages to auto-delete in 2 days");
  CHECK_TEXT(text(api::make_object<api::messageVideoChatEnded>(7200), kAnna), "Anna Smith ended the video chat (2 hours)");
  CHECK_TEXT(text(api::make_object<api::messageVideoChatEnded>(90), kAnna, kChannel), "Live stream finished (90 seconds)");
  CHECK_TEXT(text(api::make_object<api::messageScreenshotTaken>(), kSelf, kPrivate), "You took a screenshot!");
  CHECK_TEXT(text(api::make_object<api::messageChatChangeTitle>("Crew"), kAnna), "Anna Smith changed group name to \xC2\xAB" "Crew\xC2\xBB");
  CHECK_TEXT(text(api::make_object<api::messageContactRegistered>(), kAnna, kPrivate), "Anna Smith joined Telegram");
  CHECK_TEXT(text(api::make_object<api::messageChatUpgradeFrom>("Old", 5), kAnna), "");
  CHECK_TEXT(text(api::make_object<api::messageBotInvite>(kBoris), kAnna, kPrivate), "Boris invited you to this bot.");
}

void OnChainOffersSayWhatBecameOfThem() {
  auto f = Fixture();
  const auto text = [&](bool buyer, api::object_ptr<api::GiftOnChainPurchaseOfferState> state) {
    auto offer = api::make_object<api::messageUpgradedGiftOnChainPurchaseOffer>();
    offer->gift_ = api::make_object<api::upgradedGift>();
    offer->gift_->title_ = "Plush Pepe";
    offer->gift_->number_ = 7;
    offer->is_buyer_ = buyer;
    offer->state_ = std::move(state);
    offer->gram_amount_ = 1'500'000'000;
    return Td::ServiceText(*Message(std::move(offer), kPrivate, buyer ? kSelf : kAnna, buyer), f.store);
  };
  using namespace api;
  CHECK_TEXT(text(false, make_object<giftOnChainPurchaseOfferStatePending>()),
             "You were offered 1.5 Grams for Plush Pepe #7.");
  CHECK_TEXT(text(true, make_object<giftOnChainPurchaseOfferStatePending>()), "You offered 1.5 Grams for Plush Pepe #7.");
  CHECK_TEXT(text(true, nullptr), "You offered 1.5 Grams for Plush Pepe #7.");
  CHECK_TEXT(text(false, make_object<giftOnChainPurchaseOfferStateSettled>()),
             "You were offered 1.5 Grams for Plush Pepe #7. The sale is being completed.");
  CHECK_TEXT(text(true, make_object<giftOnChainPurchaseOfferStateAccepted>()), "You bought Plush Pepe #7 for 1.5 Grams.");
  CHECK_TEXT(text(false, make_object<giftOnChainPurchaseOfferStateAccepted>()), "You sold Plush Pepe #7 for 1.5 Grams.");
  CHECK_TEXT(text(true, make_object<giftOnChainPurchaseOfferStateDeclined>(1'500'000'000)),
             "You offered 1.5 Grams for Plush Pepe #7. The offer was declined. You were refunded 1.5 Grams.");
  CHECK_TEXT(text(false, make_object<giftOnChainPurchaseOfferStateDeclined>(1'500'000'000)),
             "You were offered 1.5 Grams for Plush Pepe #7. You declined the offer.");
  CHECK_TEXT(text(true, make_object<giftOnChainPurchaseOfferStateCanceled>(1'000'000'000, 500'000'000)),
             "You offered 1.5 Grams for Plush Pepe #7. The offer was withdrawn. You were refunded 1 Gram. "
             "A fine of 0.5 Grams was withheld.");
  CHECK_TEXT(text(true, make_object<giftOnChainPurchaseOfferStateExpired>(-1)),
             "You offered 1.5 Grams for Plush Pepe #7. The offer has expired. Your refund is on its way.");
  CHECK_TEXT(text(false, make_object<giftOnChainPurchaseOfferStateExpired>(-1)),
             "You were offered 1.5 Grams for Plush Pepe #7. The offer has expired.");
  // The chat list says the same in one line.
  auto offer = make_object<messageUpgradedGiftOnChainPurchaseOffer>();
  offer->gift_ = make_object<upgradedGift>();
  offer->gift_->title_ = "Plush Pepe";
  offer->gift_->number_ = 7;
  offer->gram_amount_ = 2'000'000'000;
  offer->state_ = make_object<giftOnChainPurchaseOfferStateExpired>(-1);
  CHECK_TEXT(Td::MessagePreview(*Message(std::move(offer), kPrivate, kAnna), f.store),
             "You were offered 2 Grams for Plush Pepe #7. The offer has expired.");
}

void MoneyHasItsUnits() {
  auto f = Fixture();
  const auto text = [&](api::object_ptr<api::MessageContent> content) {
    return Td::ServiceText(*Message(std::move(content), kPrivate, kSelf, true), f.store);
  };
  auto paid = api::make_object<api::messagePaymentSuccessful>();
  paid->currency_ = "USD";
  paid->total_amount_ = 1250;
  CHECK_TEXT(text(std::move(paid)), "You successfully transferred $12.50 to Anna Smith");
  paid = api::make_object<api::messagePaymentSuccessful>();
  paid->currency_ = "JPY";
  paid->total_amount_ = 500;
  paid->invoice_name_ = "Tea";
  CHECK_TEXT(text(std::move(paid)), "You successfully transferred \xC2\xA5" "500 to Anna Smith for Tea");
  paid = api::make_object<api::messagePaymentSuccessful>();
  paid->currency_ = "XTR";
  paid->total_amount_ = 7;
  CHECK_TEXT(text(std::move(paid)), "You successfully transferred 7 Stars to Anna Smith");
  auto grams = api::make_object<api::messageGiftedGrams>();
  grams->gram_amount_ = 1'500'000'000;
  CHECK_TEXT(text(std::move(grams)), "You sent a gift for 1.5 Grams");
}

void APinQuotesWhatItPinned() {
  auto f = Fixture();
  auto pin = Message(api::make_object<api::messagePinMessage>(5), kGroup, kAnna);
  auto service = Td::ServiceText(*pin, f.store);
  CHECK_TEXT(service, "Anna Smith pinned a message");
  auto pinned = Text("short one");
  pinned->id_ = 5;
  service = Td::ServiceText(*pin, f.store, pinned.get());
  CHECK_TEXT(service, "Anna Smith pinned \"short one\"");
  pinned = Text("a very long pinned message goes here");
  pinned->id_ = 5;
  service = Td::ServiceText(*pin, f.store, pinned.get());
  CHECK_TEXT(service, "Anna Smith pinned \"a very long pinn\xE2\x80\xA6\"");
  auto media = Message(api::make_object<api::messagePhoto>(), kGroup, kAnna);
  media->id_ = 5;
  service = Td::ServiceText(*pin, f.store, media.get());
  CHECK_TEXT(service, "Anna Smith pinned a photo");
  auto gone = Message(api::make_object<api::messagePinMessage>(0), kGroup, kAnna);
  service = Td::ServiceText(*gone, f.store);
  CHECK_TEXT(service, "Anna Smith pinned Deleted message");
}

void AStoryMentionIsAServiceLine() {
  auto f = Fixture();
  auto story = api::make_object<api::messageStory>();
  g_assert_false(Td::IsServiceMessage(*story));
  story->via_mention_ = true;
  g_assert_true(Td::IsServiceMessage(*story));
  const auto text = Td::ServiceText(*Message(std::move(story), kPrivate, kAnna), f.store);
  CHECK_TEXT(text, "Anna mentioned you in a story");
}

void PrefixFollowsTheChat() {
  auto f = Fixture();
  const auto prefix = [&](std::int64_t chat, std::int64_t from) {
    auto content = api::make_object<api::messageText>(Formatted("hi"), nullptr, nullptr);
    return Td::SenderPrefix(*Message(std::move(content), chat, from, from == kSelf), f.store);
  };
  CHECK_TEXT(prefix(kGroup, kAnna), "Anna");
  CHECK_TEXT(prefix(kGroup, kSelf), "You");
  CHECK_TEXT(prefix(kPrivate, kAnna), "");
  CHECK_TEXT(prefix(kChannel, kAnna), "");
  CHECK_TEXT(prefix(999, kAnna), "");
  auto joined = Message(api::make_object<api::messageChatJoinByLink>(), kGroup, kAnna);
  CHECK_TEXT(Td::SenderPrefix(*joined, f.store), "");
  auto saved = Message(api::make_object<api::messageText>(Formatted("hi"), nullptr, nullptr), kSaved, kSelf);
  saved->forward_info_ = api::make_object<api::messageForwardInfo>();
  saved->forward_info_->origin_ = api::make_object<api::messageOriginUser>(kBoris);
  CHECK_TEXT(Td::SenderPrefix(*saved, f.store), "Boris");
}

void TodayIsToday() {
  auto f = Fixture();
  const auto now = g_get_real_time() / G_USEC_PER_SEC;
  const auto text = Td::ServiceText(*Message(api::make_object<api::messageVideoChatScheduled>(1, now), kGroup, kAnna),
                                    f.store);
  g_assert_true(g_str_has_prefix(text.c_str(), "Anna Smith scheduled a video chat for today at "));
}

// Which links ask before they open (#36): a text saying something else, a bot's, a look-alike address; not
// Telegram's own, not one whose text is its address.
void LinksAskWhenTheyHideWhereTheyLead() {
  g_assert_false(IsHiddenLink("example.org", "https://example.org/"));
  g_assert_false(IsHiddenLink("HTTPS://Example.org", "http://example.org"));
  g_assert_true(IsHiddenLink("Click here", "https://example.org"));
  g_assert_true(IsHiddenLink("example.org", "https://example.org.evil.test"));

  g_assert_false(IsSuspiciousLink("https://example.org/page?q=1"));
  g_assert_false(IsSuspiciousLink("https://\xD0\xBF\xD1\x80\xD0\xB8\xD0\xBC\xD0\xB5\xD1\x80.\xD1\x80\xD1\x84/"));
  g_assert_false(IsSuspiciousLink("mailto:anna@example.org"));
  g_assert_false(IsSuspiciousLink("tel:+15551234"));
  g_assert_false(IsSuspiciousLink("https://192.0.2.1/"));
  // A Cyrillic "а" in a .com, a Latin "e" in a .рф, the same in punycode, a user before the host.
  g_assert_true(IsSuspiciousLink("https://\xD0\xB0pple.com/login"));
  g_assert_true(IsSuspiciousLink("https://\xD0\xBF\xD1\x80\xD0\xB8\xD0\xBC" "e\xD1\x80.\xD1\x80\xD1\x84/"));
  g_assert_true(IsSuspiciousLink("https://xn--pple-43d.com/"));
  g_assert_true(IsSuspiciousLink("https://t.me@example.org/"));
  g_assert_true(IsSuspiciousLink("file:///etc/passwd"));
  g_assert_true(IsSuspiciousLink("javascript:alert(1)"));

  CHECK_TEXT(DisplayedLink("https://\xD0\xB0pple.com/login"), "https://xn--pple-43d.com/login");
  CHECK_TEXT(DisplayedLink("https://\xD0\xBF\xD1\x80\xD0\xB8\xD0\xBC\xD0\xB5\xD1\x80.\xD1\x80\xD1\x84/a"),
             "https://\xD0\xBF\xD1\x80\xD0\xB8\xD0\xBC\xD0\xB5\xD1\x80.\xD1\x80\xD1\x84/a");
  // A right-to-left override and a zero width space show as what they are.
  CHECK_TEXT(DisplayedLink("https://example.org/\xE2\x80\xAEgpj.exe\xE2\x80\x8B"),
             "https://example.org/%E2%80%AEgpj.exe%E2%80%8B");
  // Unreadable for GLib (a port that isn't one): its host can't go into punycode, so nothing but ASCII shows.
  CHECK_TEXT(DisplayedLink("https://\xD0\xB0pple.com:x/"), "https://%D0%B0pple.com:x/");

  g_assert_false(LinkNeedsQuestion("https://example.org/page", false));
  g_assert_true(LinkNeedsQuestion("https://example.org/page", true));
  g_assert_true(LinkNeedsQuestion("https://\xD0\xB0pple.com", false));
  g_assert_true(LinkNeedsQuestion("https://t.me.example.org/x", true));
  g_assert_false(LinkNeedsQuestion("https://t.me/friend1/5", true));
  g_assert_false(LinkNeedsQuestion("tg://resolve?domain=friend2", true));
  g_assert_false(LinkNeedsQuestion("https://telegram.dog/x", true));
  g_assert_true(LinkNeedsQuestion("https://http://t.me/x", true));
}

[[nodiscard]] api::formattedText OneEntity(const char *text, std::int32_t offset, std::int32_t length,
                                          api::object_ptr<api::TextEntityType> type) {
  auto entities = std::vector<api::object_ptr<api::textEntity>>();
  entities.push_back(api::make_object<api::textEntity>(offset, length, std::move(type)));
  return api::formattedText(text, std::move(entities));
}

// Entities and amounts no honest server sends (#42): nothing overflows, an entity stops at the end of the text.
void ExtremeValuesStayInRange() {
  constexpr auto kMaxInt = std::numeric_limits<std::int32_t>::max();
  constexpr auto kMin = std::numeric_limits<std::int64_t>::min();
  constexpr auto kMax = std::numeric_limits<std::int64_t>::max();
  const auto bold = [](const char *text, std::int32_t offset, std::int32_t length) {
    return ToMarkup(OneEntity(text, offset, length, api::make_object<api::textEntityTypeBold>()));
  };
  CHECK_TEXT(bold("hello", 1, 3), "h<b>ell</b>o");
  CHECK_TEXT(bold("hello", kMaxInt, 1), "hello");
  CHECK_TEXT(bold("hello", kMaxInt, kMaxInt), "hello");
  CHECK_TEXT(bold("hello", 2, kMaxInt), "he<b>llo</b>");
  CHECK_TEXT(bold("hello", kMaxInt - 1, 2), "hello");
  CHECK_TEXT(bold("hello", 7, 3), "hello");
  CHECK_TEXT(bold("hello", 1, -3), "hello");
  CHECK_TEXT(bold("hello", -1, 3), "hello");
  CHECK_TEXT(bold("hello", 1, std::numeric_limits<std::int32_t>::min()), "hello");
  g_assert_true(LinkShownIn(OneEntity("example.org", 0, kMaxInt, api::make_object<api::textEntityTypeUrl>()),
                            "https://example.org"));
  g_assert_false(LinkShownIn(OneEntity("example.org", kMaxInt, kMaxInt, api::make_object<api::textEntityTypeUrl>()),
                             "https://example.org"));

  auto f = Fixture();
  const auto preview = [&](std::int32_t offset, std::int32_t length) {
    auto text = api::make_object<api::formattedText>(
        OneEntity("the secret", offset, length, api::make_object<api::textEntityTypeSpoiler>()));
    auto message = Message(api::make_object<api::messageText>(std::move(text), nullptr, nullptr), kPrivate, kAnna);
    return Td::MessagePreview(*message, f.store);
  };
  CHECK_TEXT(preview(4, kMaxInt), "the \xE2\x96\x92");
  CHECK_TEXT(preview(kMaxInt, kMaxInt), "the secret");
  CHECK_TEXT(preview(4, -6), "the secret");

  CHECK_TEXT(ShortCount(999), "999");
  CHECK_TEXT(ShortCount(1'000), "1K");
  CHECK_TEXT(ShortCount(1'250), "1.2K");
  CHECK_TEXT(ShortCount(999'999), "999.9K");
  CHECK_TEXT(ShortCount(1'250'000), "1.2M");
  CHECK_TEXT(ShortCount(kMax), "9223372036854.7M");
  CHECK_TEXT(ShortCount(kMin), "-9223372036854775808");
  CHECK_TEXT(ShortCount(-5'000), "-5000");

  const auto service = [&](api::object_ptr<api::MessageContent> content) {
    return Td::ServiceText(*Message(std::move(content), kPrivate, kSelf, true), f.store);
  };
  for (const auto amount : {kMin, kMax}) {
    auto grams = api::make_object<api::messageGiftedGrams>();
    grams->gram_amount_ = amount;
    CHECK_TEXT(service(std::move(grams)), "You sent a gift for 9223372036.854775807 Grams");
    auto paid = api::make_object<api::messagePaymentSuccessful>();
    paid->currency_ = "USD";
    paid->total_amount_ = amount;
    CHECK_TEXT(service(std::move(paid)), amount < 0
                                             ? "You successfully transferred \xE2\x88\x92$92233720368547758.07 to Anna Smith"
                                             : "You successfully transferred $92233720368547758.07 to Anna Smith");
    paid = api::make_object<api::messagePaymentSuccessful>();
    paid->currency_ = "XTR";
    paid->total_amount_ = amount;
    CHECK_TEXT(service(std::move(paid)), "You successfully transferred 9223372036854775807 Stars to Anna Smith");
    auto transfer = api::make_object<api::messageTonWalletTransfer>();
    transfer->amount_ = amount;
    g_assert_true(service(std::move(transfer)).find("9223372036.854775807 Grams") != std::string::npos);
  }
}

// A reply's quote has no links to tap (#57): not even a text link to nowhere.
void QuotesHaveNoLinks() {
  const auto quote = [](const char *url) {
    return ToMarkup(OneEntity("<=<", 2, 1, api::make_object<api::textEntityTypeTextUrl>(url)), false, false);
  };
  CHECK_TEXT(quote(""), "&lt;=&lt;");
  CHECK_TEXT(quote("https://example.org"), "&lt;=&lt;");
  const auto mention = ToMarkup(OneEntity("hi @anna", 3, 5, api::make_object<api::textEntityTypeMention>()), false, false);
  CHECK_TEXT(mention, "hi @anna");
  // A spoiler stays hidden in a quote, without a link to reveal it.
  const auto spoiler = ToMarkup(OneEntity("a secret", 2, 6, api::make_object<api::textEntityTypeSpoiler>()), false, false);
  g_assert_true(spoiler.find("<a ") == std::string::npos);
  g_assert_true(spoiler.find("<span ") != std::string::npos);
  // With links on, a link to nowhere stays a link that asks before it opens anything.
  const auto link = ToMarkup(OneEntity("<=<", 2, 1, api::make_object<api::textEntityTypeTextUrl>("")));
  CHECK_TEXT(link, "&lt;=<a href=\"\">&lt;</a>");
  g_assert_true(LinkNeedsQuestion("", false));
}

}  // namespace
}  // namespace Contrail

int main(int argc, char **argv) {
  using namespace Contrail;
  g_test_init(&argc, &argv, nullptr);
  g_test_add_func("/message-text/schema", EveryTypeOfTheSchemaIsCovered);
  g_test_add_func("/message-text/empty-fields", EmptyFieldsAreSafe);
  g_test_add_func("/message-text/one-line", TextIsOneLine);
  g_test_add_func("/message-text/spoilers", SpoilersStayHidden);
  g_test_add_func("/message-text/media", MediaGoWithTheirCaption);
  g_test_add_func("/message-text/rich", RichMessagesAreText);
  g_test_add_func("/message-text/service", ServiceLinesNameThePeople);
  g_test_add_func("/message-text/money", MoneyHasItsUnits);
  g_test_add_func("/message-text/onchain-offer", OnChainOffersSayWhatBecameOfThem);
  g_test_add_func("/message-text/pin", APinQuotesWhatItPinned);
  g_test_add_func("/message-text/story-mention", AStoryMentionIsAServiceLine);
  g_test_add_func("/message-text/prefix", PrefixFollowsTheChat);
  g_test_add_func("/message-text/today", TodayIsToday);
  g_test_add_func("/message-text/links", LinksAskWhenTheyHideWhereTheyLead);
  g_test_add_func("/message-text/extreme-values", ExtremeValuesStayInRange);
  g_test_add_func("/message-text/quote-links", QuotesHaveNoLinks);
  return g_test_run();
}
