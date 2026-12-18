#include "td/scenario.hpp"

#include "td/privacy.hpp"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib.h>
#include <glib/gstdio.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <gio/gio.h>
#include <optional>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Contrail::Td {
namespace {

constexpr auto kSelfId = std::int64_t(1000);
constexpr auto kChatCount = 40;
constexpr auto kNow = 1793500000;
// CONTRAIL_SCENARIO=list: everything the chat list can show, and a long account that loads page by page.
constexpr auto kLoadedChats = 2000;
constexpr auto kLoadedChatIds = std::int64_t(100000);
constexpr auto kArchivedChats = 6;
constexpr auto kArchivedChatIds = std::int64_t(5000);
constexpr auto kGroupId = std::int64_t(-100);
constexpr auto kChannelId = std::int64_t(-200);
constexpr auto kPublicChatId = std::int64_t(-300);
// A group with topics, below the friends: General, a pinned closed one, one with unread messages and a mention, a
// muted one. Sending "/in N text" in it brings "text" from somebody into topic N, "/unforum" turns the topics off,
// "/pin N" has an admin pin message N of the topic it is sent in.
constexpr auto kForumId = std::int64_t(-400);
constexpr auto kForumGroupId = std::int64_t(400);
constexpr auto kForumOrder = std::int64_t(1) << 31;
constexpr auto kTopicMessages = 30;
constexpr auto kForumUsers = std::int64_t(2001);
constexpr auto kPinnedOrder = std::int64_t(1) << 62;
constexpr auto kNewMessageEveryMs = 5000;
// Message ids in TDLib are server ids shifted by 20 bits.
constexpr auto kIdStep = std::int64_t(1) << 20;
// Pinned messages: three in Friend 1's chat (the middle one a photo, whatever CONTRAIL_SCENARIO_PHOTOS says), one in
// Friend 2's, one in the group's topic Random. Nobody but its admins may pin in the group: there the bar can only be
// hidden.
constexpr auto kPinnedPhoto = 70;
// Reactions: some messages of the friends' chats have them (a 👍 from the friend, a ❤ of this account's), Friend 1's
// three custom emoji ones (a still sticker, an animated one with a still thumbnail, one with nothing still), Friend
// 2's newest an unread
// 🔥. In the group with topics they come with the people who reacted. A channel below the group has many on every
// post, and while it is open somebody reacts to its posts all the time, as in a busy channel.
constexpr auto kReactionsChannelId = std::int64_t(-500);
constexpr auto kReactionsChannelGroupId = std::int64_t(500);
constexpr auto kReactionsChannelOrder = std::int64_t(1) << 30;
constexpr auto kCustomStill = std::int64_t(5000000001);
constexpr auto kCustomAnimated = std::int64_t(5000000002);
constexpr auto kCustomNoStill = std::int64_t(5000000003);  // Animated, its thumbnail too: shown as its emoji.
constexpr auto kCustomStillFile = 2000001;
constexpr auto kCustomThumbnailFile = 2000002;
constexpr auto kCustomAnimatedFile = 2000003;
// CONTRAIL_SCENARIO_AVATARS (with the photos): each friend's chat has a picture, not on the disk until asked for.
constexpr auto kAvatarFileBase = 2100000;
constexpr auto kUnreadReactionChat = std::int64_t(2);
// Friend 6: two unread mentions and an unread reaction far above the end of the chat, for the buttons that jump to
// them (FarMentionIndexes, FarReactionIndex).
constexpr auto kUnreadFarChat = std::int64_t(6);
constexpr auto kReactionBurstMs = 150u;
// A channel below the reactions one with a post of every kind the chat shows: text with entities among emoji, a
// video, a GIF, a sticker, polls, a contact, a link preview with a picture, a file, a photo, service messages; and a
// sponsored message after the newest post. Its video, GIF and file come in steps once asked for
// (cancelDownloadFile stops them). Anywhere, sending "/fail text" fails and can be sent again, "/flood text" fails
// later with a long FLOOD_WAIT, "/reject error" is refused at once with that error, "/slow text" is confirmed after a
// while. Friend 3's newest message has a bot command and a mention.
constexpr auto kShowcaseId = std::int64_t(-600);
constexpr auto kShowcaseGroupId = std::int64_t(600);
constexpr auto kShowcaseOrder = std::int64_t(1) << 29;
constexpr auto kShowcaseMessages = 20;
constexpr auto kShowcaseVideoFile = 3000001;
constexpr auto kShowcaseGifFile = 3000002;
constexpr auto kShowcaseStickerFile = 3000003;
constexpr auto kShowcaseDocumentFile = 3000004;
constexpr auto kSponsoredMessageId = std::int64_t(5);
constexpr auto kDownloadStepMs = 200u;
constexpr auto kDownloadStep = std::int64_t(128 * 1024);
constexpr auto kSlowSendMs = 1500u;
constexpr auto kCommandChat = std::int64_t(3);
// "Places": a group with a place, a venue and live locations (locations, the shared map, the chat's card).
constexpr auto kPlacesId = std::int64_t(-700);
constexpr auto kPlacesGroupId = std::int64_t(700);
constexpr auto kPlacesOrder = std::int64_t(1) << 28;
constexpr auto kPlacesUsers = std::int64_t(3001);  // Anna and Boris.
constexpr auto kVenueBotId = std::int64_t(3100);
constexpr auto kMapFileIds = 4300000;
// Section media-view: a chat with voice messages and songs that play. Two voice messages one after the other (the
// first downloaded in steps, the second here from the start), a song downloaded slower than it plays, another song
// after it. Their sound is a tone in WAV: FFmpeg goes by what a file holds. A download asked for from an offset goes
// on from there, as TDLib's does.
constexpr auto kMediaId = std::int64_t(3201);
constexpr auto kMediaOrder = (std::int64_t(1) << 28) - 1;  // Under "Places".
// Bots, under Mira: "Helper Bot" with three commands, a welcome with an inline keyboard (a link, callbacks, a text to
// copy, a login, a disabled button) and a reply keyboard it takes away for "Weather" and gives again, one-time, for
// "/news"; "Fresh Bot" with nothing in its chat yet and blocked (Restart), whose start brings a keyboard.
constexpr auto kBotId = std::int64_t(3301);
constexpr auto kFreshBotId = std::int64_t(3302);
constexpr auto kBotOrder = kMediaOrder - 1;
constexpr auto kFreshBotOrder = kMediaOrder - 2;
// A bot's chat with the kinds of messages TDLib 1.8.72 brought: an invitation, a widget, an on-chain gift offer and,
// newest and pinned, a rich message. The last of the list, so the places of the others stay.
constexpr auto kWidgetBotId = std::int64_t(3303);
constexpr auto kWidgetBotOrder = kMediaOrder - 3;
constexpr auto kWidgetBotMessages = 4;
constexpr auto kWidgetBotRich = 4;
constexpr auto kBotMessages = 3;
constexpr auto kBotReplyMs = 200u;
constexpr auto kMediaMessages = 6;
constexpr auto kMediaVoiceFile = 4000001;
constexpr auto kMediaVoice2File = 4000002;
constexpr auto kMediaSongFile = 4000003;
constexpr auto kMediaSong2File = 4000004;
constexpr auto kMediaStep = std::int64_t(8 * 1024);
constexpr auto kMediaStepMs = 200u;
constexpr auto kSentVoiceFiles = 4100000;
// Section media-send: files sent are uploaded one after another in steps, as TDLib's queue does, and their message
// is confirmed once its file is up (an album once all of it is). Deleting a message being sent stops its upload.
constexpr auto kSentFiles = 4200000;
constexpr auto kUploadStep = std::int64_t(64 * 1024);
constexpr auto kUploadStepMs = 200u;

// CONTRAIL_SCENARIO=3000 gives a chat that long: enough to walk away from what is held.
int MessagesInChat() {
  static const auto result = [] {
    const auto value = g_getenv("CONTRAIL_SCENARIO");
    return value ? std::max(std::atoi(value), 120) : 120;
  }();
  return result;
}

// The messages of Friend 6 that mention the user, and the one with the unread reaction: screens above the end.
std::vector<int> FarMentionIndexes() { return {MessagesInChat() / 6, MessagesInChat() / 2}; }
int FarReactionIndex() { return MessagesInChat() / 4; }

bool IsBotChat(std::int64_t chat) { return chat == kBotId || chat == kFreshBotId; }

int Count(std::int64_t chat) {
  if (chat == kMediaId) return kMediaMessages;
  if (chat == kBotId) return kBotMessages;
  if (chat == kFreshBotId) return 0;
  if (chat == kWidgetBotId) return kWidgetBotMessages;
  return chat == kShowcaseId ? kShowcaseMessages : MessagesInChat();
}

// CONTRAIL_SCENARIO_MARKUP=1: names, titles and texts end with what Pango markup would read as tags
// (tools/td-ui-test.sh): they must show as they are, with no warnings.
std::string Risky(const std::string &text) {
  static const auto on = g_getenv("CONTRAIL_SCENARIO_MARKUP") != nullptr;
  return on && !text.empty() ? text + " > ^ \u2022 ^ < & <b>x</b>" : text;
}

api::object_ptr<api::formattedText> Formatted(const std::string &text) {
  return api::make_object<api::formattedText>(Risky(text), std::vector<api::object_ptr<api::textEntity>>());
}

api::object_ptr<api::user> MakeUser(std::int64_t id, const std::string &first, const std::string &last) {
  auto user = api::make_object<api::user>();
  user->id_ = id;
  user->first_name_ = Risky(first);
  user->last_name_ = last;
  user->type_ = api::make_object<api::userTypeRegular>();
  user->status_ = api::make_object<api::userStatusOffline>(kNow - 3600);
  return user;
}

api::object_ptr<api::message> MakeMessage(std::int64_t chatId, std::int64_t id, std::int64_t senderId, int date,
                                          const std::string &text) {
  auto message = api::make_object<api::message>();
  message->id_ = id;
  message->chat_id_ = chatId;
  message->sender_id_ = api::make_object<api::messageSenderUser>(senderId);
  message->is_outgoing_ = senderId == kSelfId;
  message->can_be_saved_ = true;
  message->date_ = date;
  auto content = api::make_object<api::messageText>();
  content->text_ = Formatted(text);
  message->content_ = std::move(content);
  return message;
}

// CONTRAIL_SCENARIO_PHOTOS=1: every fourth message is a photo, as large as Telegram sends them, to measure
// what pictures cost (tools/mem-scenario.sh). Eight pictures in ~/.cache/contrail-scenario, made once; every
// message still has file ids of its own, so each one is decoded as a different photo would be.
constexpr auto kScenarioPictures = 8;

bool WithPhotos() {
  static const auto result = g_getenv("CONTRAIL_SCENARIO_PHOTOS") != nullptr;
  return result;
}

bool WithAvatars() {
  static const auto result = WithPhotos() && g_getenv("CONTRAIL_SCENARIO_AVATARS") != nullptr;
  return result;
}

std::string PhotoFile(int picture, int width, int height) {
  auto *name = g_strdup_printf("%d-%dx%d.jpg", picture, width, height);
  auto *path = g_build_filename(g_get_user_cache_dir(), "contrail-scenario", name, nullptr);
  auto result = std::string(path);
  g_free(path);
  g_free(name);
  if (g_file_test(result.c_str(), G_FILE_TEST_EXISTS)) return result;
  auto *directory = g_path_get_dirname(result.c_str());
  g_mkdir_with_parents(directory, 0700);
  g_free(directory);
  auto *pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, width, height);
  if (!pixbuf) {
    g_warning("Scenario: no memory for a %dx%d picture", width, height);
    return result;
  }
  auto *pixels = gdk_pixbuf_get_pixels(pixbuf);
  const auto stride = gdk_pixbuf_get_rowstride(pixbuf);
  for (auto y = 0; y < height; ++y) {
    for (auto x = 0; x < width; ++x) {
      auto *pixel = pixels + y * stride + x * 3;
      pixel[0] = guchar(x * 255 / width);
      pixel[1] = guchar(y * 255 / height);
      pixel[2] = guchar((picture * 40 + (x ^ y)) & 0xff);  // Some detail, so the JPEG is not tiny.
    }
  }
  gchar *buffer = nullptr;
  gsize length = 0;
  GError *error = nullptr;
  // Written whole or not at all: two scenarios may start at once, and one may be killed while writing.
  if (!gdk_pixbuf_save_to_buffer(pixbuf, &buffer, &length, "jpeg", &error, "quality", "85", nullptr)
      || !g_file_set_contents(result.c_str(), buffer, gssize(length), &error)) {
    g_warning("Scenario: picture %s not made: %s", result.c_str(), error ? error->message : "?");
    g_clear_error(&error);
  }
  g_free(buffer);
  g_object_unref(pixbuf);
  return result;
}

// The picture of a custom emoji: a PNG in the cache, as small as Telegram's (100 px).
std::string EmojiFile(const char *name, guint32 color) {
  auto *path = g_build_filename(g_get_user_cache_dir(), "contrail-scenario", name, nullptr);
  auto result = std::string(path);
  g_free(path);
  if (g_file_test(result.c_str(), G_FILE_TEST_EXISTS)) return result;
  auto *directory = g_path_get_dirname(result.c_str());
  g_mkdir_with_parents(directory, 0700);
  g_free(directory);
  auto *pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, 100, 100);
  gdk_pixbuf_fill(pixbuf, color);
  auto *error = static_cast<GError *>(nullptr);
  // Written whole or not at all, as the photos are.
  gchar *buffer = nullptr;
  gsize length = 0;
  if (!gdk_pixbuf_save_to_buffer(pixbuf, &buffer, &length, "png", &error, nullptr)
      || !g_file_set_contents(result.c_str(), buffer, gssize(length), &error)) {
    g_warning("Scenario: %s not made: %s", result.c_str(), error ? error->message : "?");
    g_clear_error(&error);
  }
  g_free(buffer);
  g_object_unref(pixbuf);
  return result;
}

api::object_ptr<api::file> EmojiFileObject(std::int32_t id, const std::string &path, bool complete) {
  auto local = api::make_object<api::localFile>();
  local->path_ = complete ? path : std::string();
  local->is_downloading_completed_ = complete;
  local->downloaded_size_ = complete ? 1000 : 0;
  auto file = api::make_object<api::file>();
  file->id_ = id;
  file->size_ = 1000;
  file->local_ = std::move(local);
  file->remote_ = api::make_object<api::remoteFile>();
  return file;
}

std::string CustomStillPath() {
  return EmojiFile("emoji-still.png", 0xf08020ff);
}

std::string CustomThumbnailPath() {
  return EmojiFile("emoji-thumbnail.png", 0x20a0f0ff);
}

// Made before anything is shown, so that measurements don't include encoding them.
void MakePhotoFiles() {
  for (auto picture = 0; picture < kScenarioPictures; ++picture) {
    PhotoFile(picture, 320, 240);
    PhotoFile(picture, 2560, 1920);
  }
}

api::object_ptr<api::photoSize> PhotoSize(int index, const char *type, int width, int height) {
  const auto path = PhotoFile(index % kScenarioPictures, width, height);
  GStatBuf info;
  const auto length = g_stat(path.c_str(), &info) == 0 ? std::int64_t(info.st_size) : std::int64_t(0);
  auto local = api::make_object<api::localFile>();
  local->path_ = path;
  local->is_downloading_completed_ = length > 0;
  local->downloaded_size_ = length;
  auto file = api::make_object<api::file>();
  file->id_ = 1000000 + index * 10 + (width > 1000 ? 1 : 0);
  file->size_ = std::int64_t(length);
  file->local_ = std::move(local);
  file->remote_ = api::make_object<api::remoteFile>();
  auto size = api::make_object<api::photoSize>();
  size->type_ = type;
  size->photo_ = std::move(file);
  size->width_ = width;
  size->height_ = height;
  return size;
}

// The blurred picture a message carries: a JPEG of a few hundred bytes.
api::object_ptr<api::minithumbnail> MiniThumbnail() {
  auto *pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 40, 30);
  gdk_pixbuf_fill(pixbuf, 0x3080c0ff);
  gchar *buffer = nullptr;
  gsize length = 0;
  auto result = api::object_ptr<api::minithumbnail>();
  if (gdk_pixbuf_save_to_buffer(pixbuf, &buffer, &length, "jpeg", nullptr, "quality", "40", nullptr)) {
    result = api::make_object<api::minithumbnail>(40, 30, std::string(buffer, length));
  }
  g_free(buffer);
  g_object_unref(pixbuf);
  return result;
}

api::object_ptr<api::MessageContent> PhotoContent(int index) {
  auto photo = api::make_object<api::photo>();
  photo->sizes_.push_back(PhotoSize(index, "m", 320, 240));
  photo->sizes_.push_back(PhotoSize(index, "w", 2560, 1920));
  auto content = api::make_object<api::messagePhoto>();
  content->photo_ = std::move(photo);
  content->caption_ = Formatted(std::string());
  return content;
}

// UTF-16 units, as TDLib counts the entities.
int Utf16Length(std::string_view text) {
  auto units = 0;
  for (const auto c : text) {
    const auto byte = static_cast<unsigned char>(c);
    if ((byte & 0xC0) != 0x80) units += (byte >= 0xF0) ? 2 : 1;
  }
  return units;
}

// `text` with the entities given to parts of it.
class Marked {
 public:
  explicit Marked(std::string text) : _text(Formatted(text)) {}
  Marked &&mark(const std::string &part, api::object_ptr<api::TextEntityType> type) && {
    const auto at = _text->text_.find(part);
    if (at != std::string::npos) {
      _text->entities_.push_back(api::make_object<api::textEntity>(Utf16Length(_text->text_.substr(0, at)),
                                                                   Utf16Length(part), std::move(type)));
    }
    return std::move(*this);
  }
  api::object_ptr<api::formattedText> take() && { return std::move(_text); }

 private:
  api::object_ptr<api::formattedText> _text;
};

api::object_ptr<api::MessageContent> TextContent(api::object_ptr<api::formattedText> text) {
  auto content = api::make_object<api::messageText>();
  content->text_ = std::move(text);
  return content;
}

std::int64_t ShowcaseSize(std::int32_t file) {
  switch (file) {
    case kShowcaseVideoFile: return 3 * 1024 * 1024;
    case kShowcaseGifFile: return 800 * 1024;
    case kShowcaseDocumentFile: return 1536 * 1024;
    default: return 30 * 1024;
  }
}

// What a download of the showcase ends with: nothing plays it here, so what it holds doesn't matter. The sticker is
// a real picture.
std::string ShowcasePath(std::int32_t file) {
  if (file == kShowcaseStickerFile) return EmojiFile("sticker.png", 0x60c060ff);
  if (file == kShowcaseVideoFile) {
    if (const auto path = g_getenv("CONTRAIL_SCENARIO_VIDEO_FILE")) return path;
  }
  auto *name = g_strdup_printf("showcase-%d.bin", file);
  auto *path = g_build_filename(g_get_user_cache_dir(), "contrail-scenario", name, nullptr);
  auto result = std::string(path);
  g_free(path);
  g_free(name);
  if (!g_file_test(result.c_str(), G_FILE_TEST_EXISTS)) g_file_set_contents(result.c_str(), "scenario", -1, nullptr);
  return result;
}

// The tones of the media chat: seconds, samples a second, the pitch.
struct MediaTone {
  int seconds = 0;
  int rate = 0;
  int pitch = 0;
};

MediaTone MediaToneOf(std::int32_t file) {
  switch (file) {
    case kMediaVoiceFile: return {3, 16000, 440};
    case kMediaVoice2File: return {2, 16000, 660};
    case kMediaSongFile: return {12, 22050, 330};
    default: return {4, 8000, 550};
  }
}

std::int64_t MediaSize(std::int32_t file) {
  const auto tone = MediaToneOf(file);
  return 44 + std::int64_t(tone.seconds) * tone.rate * 2;
}

// Parts of a file, start to end, joined where they touch.
void AddPart(std::map<std::int64_t, std::int64_t> &parts, std::int64_t start, std::int64_t end) {
  auto it = parts.upper_bound(start);
  if (it != parts.begin() && std::prev(it)->second >= start) {
    --it;
    start = it->first;
    end = std::max(end, it->second);
    it = parts.erase(it);
  }
  while (it != parts.end() && it->first <= end) {
    end = std::max(end, it->second);
    it = parts.erase(it);
  }
  parts[start] = end;
}

std::string MediaPath(std::int32_t file) {
  auto *name = g_strdup_printf("media-%d.wav", file);
  auto *path = g_build_filename(g_get_user_cache_dir(), "contrail-scenario", name, nullptr);
  auto result = std::string(path);
  g_free(path);
  g_free(name);
  if (g_file_test(result.c_str(), G_FILE_TEST_EXISTS)) return result;
  auto *directory = g_path_get_dirname(result.c_str());
  g_mkdir_with_parents(directory, 0700);
  g_free(directory);
  const auto tone = MediaToneOf(file);
  const auto samples = std::uint32_t(tone.seconds * tone.rate);
  auto data = std::string();
  const auto put = [&](std::uint32_t value, int bytes) {
    for (auto i = 0; i < bytes; ++i) data.push_back(char((value >> (8 * i)) & 0xff));
  };
  // 16-bit mono PCM.
  data += "RIFF";
  put(36 + samples * 2, 4);
  data += "WAVEfmt ";
  put(16, 4), put(1, 2), put(1, 2), put(tone.rate, 4), put(tone.rate * 2, 4), put(2, 2), put(16, 2);
  data += "data";
  put(samples * 2, 4);
  for (auto i = std::uint32_t(0); i < samples; ++i) {
    put(std::uint16_t(std::int16_t(8000 * std::sin(2 * G_PI * tone.pitch * i / tone.rate))), 2);
  }
  g_file_set_contents(result.c_str(), data.data(), gssize(data.size()), nullptr);
  return result;
}

api::object_ptr<api::poll> MakePoll(bool voted) {
  auto poll = api::make_object<api::poll>();
  poll->id_ = voted ? 2 : 1;
  poll->question_ = Formatted(voted ? "Which one do you carry?" : "Which phone runs Contrail best?");
  const char *answers[] = {"FLX1s", "PinePhone", "Librem 5"};
  const int percents[] = {50, 30, 20};
  for (auto i = 0; i < 3; ++i) {
    auto option = api::make_object<api::pollOption>();
    option->id_ = std::to_string(i);
    option->text_ = Formatted(answers[i]);
    option->voter_count_ = voted ? percents[i] / 10 : 0;
    option->vote_percentage_ = voted ? percents[i] : 0;
    option->is_chosen_ = voted && i == 0;
    poll->options_.push_back(std::move(option));
  }
  poll->total_voter_count_ = voted ? 10 : 12;
  poll->is_anonymous_ = true;
  poll->type_ = api::make_object<api::pollTypeRegular>();
  return poll;
}

std::string MessageText(int index) {
  switch (index % 5) {
    case 0: return "Message " + std::to_string(index);
    case 1: return "A longer message that has to wrap on the narrow screen of a phone, number " + std::to_string(index);
    case 2: return "With an emoji 😀 in the middle, number " + std::to_string(index);
    case 3: return "Первая строка\nВторая строка " + std::to_string(index);
    default: return "ok";
  }
}

api::object_ptr<api::ChatList> ListObject(bool archive) {
  if (archive) return api::make_object<api::chatListArchive>();
  return api::make_object<api::chatListMain>();
}

unsigned LinkDelayMs = 0;

class ScenarioTransport final : public Transport {
 public:
  // `instance`: which client of the process this is. Accounts after the first are "Vlad 2", "Vlad 3"...; from the
  // third on the client asks for a phone number first, as a new account does. CONTRAIL_SCENARIO_SIGNED_OUT=1: the
  // first two ask too, as on a first start; =steps: after the number every client asks for a code, a password and
  // a name, each page of a sign-in.
  explicit ScenarioTransport(int instance)
      : _instance(instance), _fullList(g_strcmp0(g_getenv("CONTRAIL_SCENARIO"), "list") == 0) {}

  [[nodiscard]] std::string selfLast() const { return _instance > 1 ? std::to_string(_instance) : std::string(); }
  [[nodiscard]] std::string selfTitle() const { return _instance > 1 ? "Vlad " + std::to_string(_instance) : "Vlad"; }

  ~ScenarioTransport() override {
    if (_source) g_source_remove(_source);
    if (_ticker) g_source_remove(_ticker);
    if (_burst) g_source_remove(_burst);
    if (_downloadTicker) g_source_remove(_downloadTicker);
    if (_mediaTicker) g_source_remove(_mediaTicker);
    if (_uploadTicker) g_source_remove(_uploadTicker);
    for (auto *later : std::set<Later *>(_later)) g_source_remove(later->source);
  }

  void start(Sink sink) override {
    _sink = std::move(sink);
    _source = g_idle_add_once(+[](gpointer data) {
      auto *self = static_cast<ScenarioTransport *>(data);
      self->_source = 0;
      self->authorization(api::make_object<api::authorizationStateWaitTdlibParameters>());
    }, this);
  }

  void send(std::uint64_t id, FunctionPtr function) override {
    if (galleryRequest(id, *function)) return;
    if (mediaRequest(id, *function)) return;
    if (botRequest(id, *function)) return;
    if (sendingRequest(id, *function)) return;
    if (callRequest(id, *function) || placesRequest(id, *function) || showcaseRequest(id, *function)
        || forumRequest(id, *function) || pinnedRequest(id, *function) || reactionRequest(id, *function)
        || privacyRequest(id, *function) || backgroundRequest(id, *function)) {
      return;
    }
    switch (function->get_id()) {
      case api::setTdlibParameters::ID:
        if (g_strcmp0(g_getenv("CONTRAIL_SCENARIO"), "db-error") == 0) {
          answer(id, api::make_object<api::error>(401, "Wrong database encryption key"));
          break;
        }
        answer(id, api::make_object<api::ok>());
        if (_instance >= 3 || g_getenv("CONTRAIL_SCENARIO_SIGNED_OUT")) {
          authorization(api::make_object<api::authorizationStateWaitPhoneNumber>());
          break;
        }
        authorization(api::make_object<api::authorizationStateReady>());
        fill();
        break;
      case api::setAuthenticationPhoneNumber::ID: {
        // The sign-in of an account added: the number is enough here.
        const auto &phone = static_cast<api::setAuthenticationPhoneNumber &>(*function).phone_number_;
        g_message("Scenario: phone number %s", phone.c_str());
        answer(id, api::make_object<api::ok>());
        if (g_strcmp0(g_getenv("CONTRAIL_SCENARIO_SIGNED_OUT"), "steps") == 0) {
          auto info = api::make_object<api::authenticationCodeInfo>();
          info->phone_number_ = phone;
          info->type_ = api::make_object<api::authenticationCodeTypeSms>(5);
          authorization(api::make_object<api::authorizationStateWaitCode>(std::move(info)));
          break;
        }
        authorization(api::make_object<api::authorizationStateReady>());
        fill();
        break;
      }
      case api::checkAuthenticationCode::ID:
        answer(id, api::make_object<api::ok>());
        authorization(api::make_object<api::authorizationStateWaitPassword>());
        break;
      case api::checkAuthenticationPassword::ID:
        answer(id, api::make_object<api::ok>());
        authorization(api::make_object<api::authorizationStateWaitRegistration>());
        break;
      case api::registerUser::ID:
        answer(id, api::make_object<api::ok>());
        authorization(api::make_object<api::authorizationStateReady>());
        fill();
        break;
      case api::destroy::ID:
        // A sign-in given up: the client closes and its data goes, without a logout.
        answer(id, api::make_object<api::ok>());
        authorization(api::make_object<api::authorizationStateClosing>());
        later(100, [this] { authorization(api::make_object<api::authorizationStateClosed>()); });
        break;
      case api::getAuthorizationState::ID:
        // As TDLib: the state it is in (not yet set up counts as signed in, as the scenario always was).
        if (_authorizationState == api::authorizationStateWaitPhoneNumber::ID) {
          answer(id, api::make_object<api::authorizationStateWaitPhoneNumber>());
        } else {
          answer(id, api::make_object<api::authorizationStateReady>());
        }
        break;
      case api::loadChats::ID:
        answer(id, loadChats(static_cast<api::loadChats &>(*function)));
        break;
      case api::getChat::ID:
        answer(id, makeChat(static_cast<api::getChat &>(*function).chat_id_));
        break;
      case api::createPrivateChat::ID: {
        const auto user = static_cast<api::createPrivateChat &>(*function).user_id_;
        // Saved Messages, never used yet: TDLib tells about the chat before the answer, as about any new one.
        if (user == kSelfId && !_selfAdded) {
          _selfAdded = true;
          update(api::make_object<api::updateNewChat>(
              api::move_object_as<api::chat>(makeChat(kSelfId))));
        }
        answerLink(id, makeChat(user));
        break;
      }
      case api::forwardMessages::ID:
        answer(id, forwarded(static_cast<api::forwardMessages &>(*function)));
        break;
      case api::searchChatsOnServer::ID:
        answer(id, api::make_object<api::chats>(0, std::vector<std::int64_t>()));
        break;
      case api::searchPublicChats::ID:
        answer(id, publicChats(static_cast<api::searchPublicChats &>(*function)));
        break;
      case api::toggleChatIsPinned::ID:
        pin(static_cast<api::toggleChatIsPinned &>(*function));
        answer(id, api::make_object<api::ok>());
        break;
      case api::setChatNotificationSettings::ID: {
        auto &request = static_cast<api::setChatNotificationSettings &>(*function);
        update(api::make_object<api::updateChatNotificationSettings>(request.chat_id_,
                                                                     std::move(request.notification_settings_)));
        answer(id, api::make_object<api::ok>());
        break;
      }
      case api::addChatToList::ID:
        move(static_cast<api::addChatToList &>(*function));
        answer(id, api::make_object<api::ok>());
        break;
      case api::deleteChatHistory::ID:
        remove(static_cast<api::deleteChatHistory &>(*function).chat_id_);
        answer(id, api::make_object<api::ok>());
        break;
      case api::leaveChat::ID:
        remove(static_cast<api::leaveChat &>(*function).chat_id_);
        answer(id, api::make_object<api::ok>());
        break;
      case api::readAllChatMentions::ID: {
        const auto chat = static_cast<api::readAllChatMentions &>(*function).chat_id_;
        if (chat == kUnreadFarChat) {
          for (const auto index : FarMentionIndexes()) _farMentionsRead.insert(index);
        }
        update(api::make_object<api::updateChatUnreadMentionCount>(chat, 0));
        answer(id, api::make_object<api::ok>());
        break;
      }
      case api::readAllChatReactions::ID: {
        const auto chat = static_cast<api::readAllChatReactions &>(*function).chat_id_;
        if (chat == kUnreadFarChat) _farReactionRead = true;
        if (chat == kUnreadReactionChat) _reactionRead = true;
        update(api::make_object<api::updateChatUnreadReactionCount>(chat, 0));
        answer(id, api::make_object<api::ok>());
        break;
      }
      case api::toggleChatIsMarkedAsUnread::ID: {
        auto &request = static_cast<api::toggleChatIsMarkedAsUnread &>(*function);
        update(api::make_object<api::updateChatIsMarkedAsUnread>(request.chat_id_, request.is_marked_as_unread_));
        answer(id, api::make_object<api::ok>());
        break;
      }
      case api::viewMessages::ID: {
        auto &request = static_cast<api::viewMessages &>(*function);
        if (_fullList && !request.message_ids_.empty()) {
          update(api::make_object<api::updateChatReadInbox>(request.chat_id_, request.message_ids_.back(), 0));
        }
        answer(id, api::make_object<api::ok>());
        break;
      }
      case api::getChatHistory::ID:
        answer(id, history(static_cast<api::getChatHistory &>(*function)));
        break;
      case api::sendMessage::ID:
        answer(id, sent(static_cast<api::sendMessage &>(*function)));
        break;
      case api::getChatMessageByDate::ID: {
        const auto &request = static_cast<api::getChatMessageByDate &>(*function);
        const auto index = MessagesInChat() - (kNow - request.date_) / 600;
        if (index < 1) answer(id, api::make_object<api::error>(404, "Not Found"));
        else answer(id, messageAt(request.chat_id_, std::min(index, MessagesInChat())));
        break;
      }
      case api::getRepliedMessage::ID: {
        const auto &request = static_cast<api::getRepliedMessage &>(*function);
        answer(id, messageAt(request.chat_id_, int(request.message_id_ / kIdStep) - 1));
        break;
      }
      case api::getMessage::ID: {
        const auto &request = static_cast<api::getMessage &>(*function);
        answer(id, messageAt(request.chat_id_, int(request.message_id_ / kIdStep)));
        break;
      }
      case api::getMessageProperties::ID: {
        auto properties = api::make_object<api::messageProperties>();
        properties->can_be_edited_ = true;
        properties->can_be_forwarded_ = true;
        properties->can_be_copied_ = true;
        properties->can_be_saved_ = true;
        properties->can_be_replied_ = true;
        properties->can_be_deleted_for_all_users_ = true;
        properties->can_be_deleted_only_for_self_ = true;
        const auto chat = static_cast<api::getMessageProperties &>(*function).chat_id_;
        properties->can_be_pinned_ = chat != kForumId && chat != kChannelId;
        answer(id, std::move(properties));
        break;
      }
      case api::editMessageText::ID: {
        auto &request = static_cast<api::editMessageText &>(*function);
        auto text = std::string();
        if (request.input_message_content_->get_id() == api::inputMessageText::ID) {
          text = static_cast<api::inputMessageText &>(*request.input_message_content_).text_->text_;
        }
        auto content = api::make_object<api::messageText>();
        content->text_ = Formatted(text);
        update(api::make_object<api::updateMessageContent>(request.chat_id_, request.message_id_, std::move(content)));
        update(api::make_object<api::updateMessageEdited>(request.chat_id_, request.message_id_, kNow, nullptr));
        answer(id, MakeMessage(request.chat_id_, request.message_id_, kSelfId, kNow, text));
        break;
      }
      case api::editMessageCaption::ID: {
        const auto &request = static_cast<const api::editMessageCaption &>(*function);
        const auto entry = _entries.find({request.chat_id_, request.message_id_});
        if (entry == _entries.end() || !entry->second.sentFile) {
          answer(id, api::make_object<api::error>(400, "Message has no editable caption"));
          break;
        }
        _sentFiles.at(entry->second.sentFile).caption = request.caption_ ? request.caption_->text_ : std::string();
        auto message = messageAt(request.chat_id_, int(request.message_id_ / kIdStep));
        message->edit_date_ = kNow;
        // The response also carries the edit when no separate update reaches the open chat.
        answer(id, std::move(message));
        break;
      }
      case api::deleteMessages::ID: {
        auto &request = static_cast<api::deleteMessages &>(*function);
        update(api::make_object<api::updateDeleteMessages>(request.chat_id_, std::move(request.message_ids_), true, false));
        answer(id, api::make_object<api::ok>());
        break;
      }
      case api::getLanguagePackStrings::ID:
        // CONTRAIL_SCENARIO_PACK_SILENT: as TDLib offline with no pack cached, no answer at all (TM-094).
        if (g_getenv("CONTRAIL_SCENARIO_PACK_SILENT")) break;
        answer(id, api::make_object<api::error>(400, "The scenario has no language pack"));
        break;
      case api::openMessageContent::ID:
        g_message("scenario: content opened %lld", (long long)(static_cast<api::openMessageContent &>(*function).message_id_ >> 20));
        answer(id, api::make_object<api::ok>());
        break;
      case api::setChatDraftMessage::ID: {
        auto &request = static_cast<api::setChatDraftMessage &>(*function);
        if (!request.topic_id_) {
          update(api::make_object<api::updateChatDraftMessage>(request.chat_id_, std::move(request.draft_message_),
              std::vector<api::object_ptr<api::chatPosition>>()));
        }
        answer(id, api::make_object<api::ok>());
        break;
      }
      case api::setOption::ID:
      case api::openChat::ID:
      case api::closeChat::ID:
      case api::sendChatAction::ID:
      case api::downloadFile::ID:
        answer(id, api::make_object<api::ok>());
        break;
      default:
        answer(id, api::make_object<api::error>(400, "Not in the scenario"));
        break;
    }
  }

 private:
  void answer(std::uint64_t id, ObjectPtr object) { _sink(id, std::move(object)); }
  void answerLink(std::uint64_t id, ObjectPtr object) {
    if (!LinkDelayMs) {
      answer(id, std::move(object));
      return;
    }
    auto pending = std::make_shared<ObjectPtr>(std::move(object));
    later(LinkDelayMs, [this, id, pending] { answer(id, std::move(*pending)); });
  }
  void update(api::object_ptr<api::Update> update) { _sink(0, std::move(update)); }
  void authorization(api::object_ptr<api::AuthorizationState> state) {
    _authorizationState = state->get_id();
    update(api::make_object<api::updateAuthorizationState>(std::move(state)));
  }

  void fill() {
    if (WithPhotos()) MakePhotoFiles();
    update(api::make_object<api::updateOption>("my_id", api::make_object<api::optionValueInteger>(kSelfId)));
    update(api::make_object<api::updateUser>(MakeUser(kSelfId, "Vlad", selfLast())));
    for (auto i = 1; i <= kChatCount; ++i) {
      const auto id = std::int64_t(i);
      update(api::make_object<api::updateUser>(MakeUser(id, "Friend", std::to_string(i))));
      auto chat = api::make_object<api::chat>();
      chat->id_ = id;
      chat->type_ = api::make_object<api::chatTypePrivate>(id);
      chat->title_ = Risky("Friend " + std::to_string(i));
      chat->unread_count_ = i % 4 == 0 ? i : 0;
      chat->last_read_inbox_message_id_ = (MessagesInChat() - chat->unread_count_) * kIdStep;
      chat->notification_settings_ = api::make_object<api::chatNotificationSettings>();
      chat->last_message_ = messageAt(id, MessagesInChat());
      if (id == kUnreadReactionChat) chat->unread_reaction_count_ = 1;
      if (id == kUnreadFarChat) {
        chat->unread_mention_count_ = int(FarMentionIndexes().size());
        chat->unread_reaction_count_ = 1;
      }
      chat->positions_.push_back(api::make_object<api::chatPosition>(
          api::make_object<api::chatListMain>(), std::int64_t(kChatCount - i + 1) << 32, i == 1, nullptr));
      if (_fullList) decorate(*chat, i);
      if (WithAvatars()) {
        chat->photo_ = api::make_object<api::chatPhotoInfo>(
            EmojiFileObject(kAvatarFileBase + i, PhotoFile(i % kScenarioPictures, 320, 240), false), nullptr, nullptr,
            false, false);
      }
      _orders[id] = {std::int64_t(kChatCount - i + 1) << 32, false};
      update(api::make_object<api::updateNewChat>(std::move(chat)));
    }
    addForum();
    addReactionsChannel();
    addShowcase();
    addPlaces();
    addMedia();
    addBots();
    update(api::make_object<api::updateDefaultReactionType>(api::make_object<api::reactionTypeEmoji>("\xE2\x9D\xA4")));
    if (!_fullList) return;
    addOtherChats();
    _ticker = g_timeout_add(kNewMessageEveryMs, +[](gpointer data) -> gboolean {
      static_cast<ScenarioTransport *>(data)->newMessage();
      return G_SOURCE_CONTINUE;
    }, this);
  }

  // One friend for every way a row can look.
  void decorate(api::chat &chat, int index) {
    const auto id = chat.id_;
    const auto outgoing = [&](api::object_ptr<api::MessageSendingState> state) {
      chat.last_message_ = MakeMessage(id, MessagesInChat() * kIdStep, kSelfId, kNow - 60, "Outgoing message");
      chat.last_message_->sending_state_ = std::move(state);
    };
    switch (index) {
      case 2: {
        auto content = api::make_object<api::draftMessageContentText>();
        content->text_ = Formatted("A draft\nof two lines");
        chat.draft_message_ = api::make_object<api::draftMessage>();
        chat.draft_message_->content_ = std::move(content);
        break;
      }
      case 3:
        chat.unread_count_ = 5;
        chat.notification_settings_->mute_for_ = 1000000;
        break;
      case 4:
        chat.unread_count_ = 2;
        chat.unread_mention_count_ = 1;
        break;
      case 5: chat.unread_reaction_count_ = 1; break;
      case 6: chat.is_marked_as_unread_ = true; break;
      case 7:
        outgoing(nullptr);
        chat.last_read_outbox_message_id_ = MessagesInChat() * kIdStep;
        break;
      case 8: outgoing(nullptr); break;
      case 9: outgoing(api::make_object<api::messageSendingStatePending>(0)); break;
      case 10: outgoing(api::make_object<api::messageSendingStateFailed>()); break;
      default: break;
    }
  }

  void addChat(std::int64_t id, api::object_ptr<api::ChatType> type, const std::string &title, std::int64_t order,
               bool archive, const std::string &text, std::int64_t sender) {
    auto chat = api::make_object<api::chat>();
    chat->id_ = id;
    chat->type_ = std::move(type);
    chat->title_ = Risky(title);
    chat->notification_settings_ = api::make_object<api::chatNotificationSettings>();
    if (!text.empty()) chat->last_message_ = MakeMessage(id, kIdStep, sender, kNow - 7200, text);
    if (order) {
      chat->positions_.push_back(api::make_object<api::chatPosition>(ListObject(archive), order, false, nullptr));
      _orders[id] = {order, archive};
    }
    update(api::make_object<api::updateNewChat>(std::move(chat)));
  }

  void addOtherChats() {
    update(api::make_object<api::updateUser>(MakeUser(2000, "Anna", "Long")));
    _selfAdded = true;
    addChat(kSelfId, api::make_object<api::chatTypePrivate>(kSelfId), selfTitle(), std::int64_t(100) << 32, false,
            "Saved note", kSelfId);
    addChat(kGroupId, api::make_object<api::chatTypeBasicGroup>(100), "Team", std::int64_t(99) << 32, false,
            "Lunch at one?", 2000);
    addChat(kChannelId, api::make_object<api::chatTypeSupergroup>(200, true), "News", std::int64_t(98) << 32, false,
            "Today's post", 2000);
    update(api::make_object<api::updateChatAction>(1, nullptr, api::make_object<api::messageSenderUser>(1),
                                                   api::make_object<api::chatActionTyping>()));
  }

  // Page by page like the real thing: an account with far more chats than one answer.
  ObjectPtr loadChats(api::loadChats &request) {
    if (!_fullList) return api::make_object<api::error>(404, "Not Found");
    if (request.chat_list_ && request.chat_list_->get_id() == api::chatListArchive::ID) {
      if (_archiveLoaded) return api::make_object<api::error>(404, "Not Found");
      _archiveLoaded = true;
      for (auto i = 1; i <= kArchivedChats; ++i) {
        const auto id = kArchivedChatIds + i;
        update(api::make_object<api::updateUser>(MakeUser(id, "Old", std::to_string(i))));
        addChat(id, api::make_object<api::chatTypePrivate>(id), "Old " + std::to_string(i),
                std::int64_t(kArchivedChats - i + 1) << 32, true, "Archived message", id);
      }
      update(api::make_object<api::updateUnreadChatCount>(ListObject(true), 2, 2, 0, 0, 0));
      return api::make_object<api::ok>();
    }
    if (_loaded >= kLoadedChats) return api::make_object<api::error>(404, "Not Found");
    for (auto i = 0; i < request.limit_ && _loaded < kLoadedChats; ++i) {
      ++_loaded;
      const auto id = kLoadedChatIds + _loaded;
      update(api::make_object<api::updateUser>(MakeUser(id, "Person", std::to_string(_loaded))));
      addChat(id, api::make_object<api::chatTypePrivate>(id), "Person " + std::to_string(_loaded),
              kLoadedChats - _loaded + 1, false, "Older message " + std::to_string(_loaded), id);
    }
    return api::make_object<api::ok>();
  }

  ObjectPtr makeChat(std::int64_t id) {
    auto chat = api::make_object<api::chat>();
    chat->id_ = id;
    chat->type_ = api::make_object<api::chatTypePrivate>(id);
    chat->title_ = Risky(id == kSelfId ? selfTitle() : "Chat " + std::to_string(id));
    chat->notification_settings_ = api::make_object<api::chatNotificationSettings>();
    chat->notification_settings_->sound_id_ = 1;
    return chat;
  }

  ObjectPtr publicChats(api::searchPublicChats &request) {
    auto ids = std::vector<std::int64_t>();
    if (_fullList && request.query_.find("pub") != std::string::npos) {
      if (!_publicAdded) {
        _publicAdded = true;
        auto group = api::make_object<api::supergroup>();
        group->id_ = 300;
        auto names = api::make_object<api::usernames>();
        names->editable_username_ = "public_news";
        names->active_usernames_.push_back("public_news");
        group->usernames_ = std::move(names);
        update(api::make_object<api::updateSupergroup>(std::move(group)));
        addChat(kPublicChatId, api::make_object<api::chatTypeSupergroup>(300, true), "Public Channel", 0, false, "", 0);
      }
      ids.push_back(kPublicChatId);
    }
    return api::make_object<api::chats>(int(ids.size()), std::move(ids));
  }

  void position(std::int64_t id, std::int64_t order, bool archive, bool pinned = false) {
    update(api::make_object<api::updateChatPosition>(
        id, api::make_object<api::chatPosition>(ListObject(archive), order, pinned, nullptr)));
  }

  void pin(api::toggleChatIsPinned &request) {
    const auto archive = request.chat_list_ && request.chat_list_->get_id() == api::chatListArchive::ID;
    const auto id = request.chat_id_;
    position(id, request.is_pinned_ ? kPinnedOrder + (++_pins) : _orders[id].first, archive, request.is_pinned_);
  }

  void move(api::addChatToList &request) {
    const auto id = request.chat_id_;
    const auto archive = request.chat_list_ && request.chat_list_->get_id() == api::chatListArchive::ID;
    auto &known = _orders[id];
    position(id, 0, known.second);
    known.second = archive;
    position(id, known.first, archive);
  }

  void remove(std::int64_t id) {
    position(id, 0, _orders[id].second);
    _orders.erase(id);
  }

  // Something happens while a person reads another chat. Always somebody down the list: the row has to come up.
  void newMessage() {
    const auto id = std::int64_t(20 + (_ticks % 10));
    const auto index = MessagesInChat() + 1000 + (++_ticks);
    auto positions = std::vector<api::object_ptr<api::chatPosition>>();
    _orders[id].first = std::int64_t(1000 + _ticks) << 32;
    positions.push_back(api::make_object<api::chatPosition>(ListObject(false), _orders[id].first, false, nullptr));
    update(api::make_object<api::updateChatReadInbox>(id, 0, _ticks));
    update(api::make_object<api::updateChatLastMessage>(
        id, MakeMessage(id, index * kIdStep, id, kNow, "New message " + std::to_string(_ticks)), std::move(positions)));
  }

  api::object_ptr<api::message> messageAt(std::int64_t chatId, int index) {
    if (chatId == kShowcaseId) return showcaseMessage(index);
    if (chatId == kMediaId) return mediaMessage(index);
    if (IsBotChat(chatId)) return botMessage(chatId, index);
    if (chatId == kWidgetBotId) return widgetBotMessage(index);
    const auto sender = index % 3 == 0 ? kSelfId : chatId;
    auto message = MakeMessage(chatId, index * kIdStep, sender, kNow - (MessagesInChat() - index) * 600, MessageText(index));
    if (chatId == kReactionsChannelId) {
      message->sender_id_ = api::make_object<api::messageSenderChat>(chatId);
      message->is_outgoing_ = false;
      message->is_channel_post_ = true;
      auto content = api::make_object<api::messageText>();
      content->text_ = Formatted("Post " + std::to_string(index));
      message->content_ = std::move(content);
    }
    if (WithPhotos() && index % 4 == 1) message->content_ = PhotoContent(index);
    if (chatId == kCommandChat && index == MessagesInChat()) {
      message->content_ = TextContent(Marked("Try /help, or ask @friend1")
                                          .mark("/help", api::make_object<api::textEntityTypeBotCommand>())
                                          .mark("@friend1", api::make_object<api::textEntityTypeMention>())
                                          .take());
    }
    if (chatId == 1 && index == kPinnedPhoto) {
      auto photo = api::move_object_as<api::messagePhoto>(PhotoContent(index));
      photo->photo_->minithumbnail_ = MiniThumbnail();
      photo->caption_ = Formatted("Pinned photo");
      message->content_ = std::move(photo);
    }
    // Every seventh message answers the one before it.
    if (index % 7 == 0) {
      message->reply_to_ = api::make_object<api::messageReplyToMessage>(
          chatId, (index - 1) * kIdStep, nullptr, 0, std::string(), nullptr, 0, nullptr);
    }
    applyEntry(*message);
    message->is_pinned_ = isPinned(chatId, message->id_);
    applyReactions(*message);
    message->contains_unread_mention_ = unreadMention(chatId, message->id_);
    return message;
  }

  ObjectPtr history(api::getChatHistory &request) {
    auto result = api::make_object<api::messages>();
    const auto chatId = request.chat_id_;
    const auto count = Count(chatId);
    auto newest = request.from_message_id_ ? int(request.from_message_id_ / kIdStep) : count + 1;
    // from_message_id itself is included only with a negative offset, as in TDLib.
    newest -= request.offset_;
    if (request.offset_ == 0) --newest;
    if (newest > count + _sentExtra[chatId]) newest = count + _sentExtra[chatId];
    // Messages that failed to go stay at the end of the chat, as TDLib keeps them, until they are sent again.
    if (!request.from_message_id_) {
      for (auto it = _failed.rbegin(); it != _failed.rend() && int(result->messages_.size()) < request.limit_; ++it) {
        if (it->first.first == chatId) result->messages_.push_back(failedMessage(chatId, it->first.second, it->second));
      }
    }
    for (auto index = newest; index >= 1 && int(result->messages_.size()) < request.limit_; --index) {
      result->messages_.push_back(messageAt(chatId, index));
    }
    result->total_count_ = count;
    return result;
  }

  ObjectPtr sent(api::sendMessage &request) {
    auto text = std::string();
    if (request.input_message_content_
        && request.input_message_content_->get_id() == api::inputMessageText::ID) {
      text = static_cast<api::inputMessageText &>(*request.input_message_content_).text_->text_;
    }
    if (request.input_message_content_
        && request.input_message_content_->get_id() == api::inputMessageVoiceNote::ID) {
      return outgoing(request.chat_id_, voiceEntry(static_cast<api::inputMessageVoiceNote &>(*request.input_message_content_)));
    }
    if (request.input_message_content_) {
      if (auto entry = fileEntry(*request.input_message_content_, 0)) return uploading(request.chat_id_, *entry);
    }
    if (text.starts_with("/fail ")) return failing(request.chat_id_, text.substr(6), 400, "Scenario: not sent");
    // As TDLib tells a long FLOOD_WAIT; later than /fail, with time to switch accounts before it comes.
    if (text.starts_with("/flood ")) {
      return failing(request.chat_id_, text.substr(7), 429, "Too Many Requests: retry after 125", kSlowSendMs);
    }
    // Refused at once, with this error.
    if (text.starts_with("/reject ")) return api::make_object<api::error>(400, text.substr(8));
    if (text.starts_with("/slow ")) return outgoing(request.chat_id_, Entry{.text = text.substr(6)}, kSlowSendMs);
    return outgoing(request.chat_id_, Entry{.text = text});
  }

  // A message that fails to be sent, a moment after it was: it stays with its error until it is sent again.
  api::object_ptr<api::message> failing(std::int64_t chatId, const std::string &text, std::int32_t code,
                                        const std::string &error, unsigned delay = 300) {
    const auto temporary = (Count(chatId) + _sentExtra[chatId] + 1) * kIdStep + 1 + 2 * (++_failures);
    const auto pending = [=] {
      auto message = MakeMessage(chatId, temporary, kSelfId, kNow, text);
      message->sending_state_ = api::make_object<api::messageSendingStatePending>(0);
      return message;
    };
    update(api::make_object<api::updateNewMessage>(pending()));
    later(delay, [this, chatId, temporary, failure = Failure{text, code, error}] {
      _failed[{chatId, temporary + 1}] = failure;
      update(api::make_object<api::updateMessageSendFailed>(failedMessage(chatId, temporary + 1, failure), temporary,
                                                            api::make_object<api::error>(failure.code, failure.error)));
    });
    return pending();
  }

  struct Failure {
    std::string text;
    std::int32_t code = 0;
    std::string error;
  };

  static api::object_ptr<api::message> failedMessage(std::int64_t chatId, std::int64_t id, const Failure &failure) {
    auto message = MakeMessage(chatId, id, kSelfId, kNow, failure.text);
    auto state = api::make_object<api::messageSendingStateFailed>();
    state->error_ = api::make_object<api::error>(failure.code, failure.error);
    state->can_retry_ = true;
    message->sending_state_ = std::move(state);
    return message;
  }

  // As TDLib does: the failed message goes, and a new one is sent in its place.
  ObjectPtr resend(api::resendMessages &request) {
    auto result = api::make_object<api::messages>();
    for (const auto id : request.message_ids_) {
      const auto it = _failed.find({request.chat_id_, id});
      if (it == _failed.end()) continue;
      const auto text = it->second.text;
      _failed.erase(it);
      update(api::make_object<api::updateDeleteMessages>(request.chat_id_, std::vector<std::int64_t>{id}, true, false));
      result->messages_.push_back(outgoing(request.chat_id_, Entry{.text = text}));
    }
    result->total_count_ = int(result->messages_.size());
    return result;
  }

  // Once, `ms` from now, unless the scenario has gone.
  struct Later {
    ScenarioTransport *self = nullptr;
    std::function<void()> callback;
    guint source = 0;
  };
  void later(guint ms, std::function<void()> callback) {
    auto *data = new Later{this, std::move(callback), 0};
    data->source = g_timeout_add_full(
        G_PRIORITY_DEFAULT, ms,
        +[](gpointer pointer) -> gboolean {
          auto *later = static_cast<Later *>(pointer);
          later->self->_later.erase(later);
          later->callback();
          return G_SOURCE_REMOVE;
        },
        data, +[](gpointer pointer) { delete static_cast<Later *>(pointer); });
    _later.insert(data);
  }

  // --- what this account sent or forwarded ---------------------------------------

  // Who a forwarded message was written by.
  struct Origin {
    std::int64_t user = 0;
    std::int64_t chat = 0;
    std::string hidden;
  };
  struct Entry {
    std::string text;
    int photo = -1;  // The scenario's photo of this index, with `text` as its caption.
    bool forwarded = false;
    Origin origin;
    // Section media-view: a voice message recorded here, the file as it was sent.
    std::string voice;
    int voiceDuration = 0;
    std::string waveform;
    // Section media-send: a file sent (its id in _sentFiles), and the album it went in.
    std::int32_t sentFile = 0;
    std::int64_t album = 0;
    // Bots: a message from the bot (its id) instead of one sent, and the keyboard it brings (BotKeyboard).
    std::int64_t fromBot = 0;
    int keyboard = 0;
  };
  enum BotKeyboard { kNoKeyboard, kReplyKeyboard, kOneTimeKeyboard, kRemoveKeyboard };

  // A message sent or forwarded here: it stays as sent when the chat is opened again.
  void applyEntry(api::message &message) {
    const auto it = _entries.find({message.chat_id_, message.id_ - message.id_ % kIdStep});
    if (it == _entries.end()) return;
    const auto &entry = it->second;
    message.sender_id_ = api::make_object<api::messageSenderUser>(entry.fromBot ? entry.fromBot : kSelfId);
    message.is_outgoing_ = !entry.fromBot;
    message.reply_markup_ = botKeyboard(entry.keyboard);
    message.date_ = kNow;
    message.reply_to_ = nullptr;
    message.media_album_id_ = entry.album;
    if (entry.sentFile) {
      message.content_ = sentContent(entry.sentFile);
    } else if (!entry.voice.empty()) {
      message.content_ = sentVoice(message.id_ / kIdStep, entry);
    } else if (entry.photo >= 0) {
      auto content = api::move_object_as<api::messagePhoto>(PhotoContent(entry.photo));
      content->caption_ = Formatted(entry.text);
      message.content_ = std::move(content);
    } else {
      auto content = api::make_object<api::messageText>();
      content->text_ = Formatted(entry.text);
      message.content_ = std::move(content);
    }
    message.forward_info_ = nullptr;
    if (!entry.forwarded) return;
    auto origin = api::object_ptr<api::MessageOrigin>();
    if (entry.origin.user) {
      origin = api::make_object<api::messageOriginUser>(entry.origin.user);
    } else if (entry.origin.chat) {
      origin = api::make_object<api::messageOriginChat>(entry.origin.chat, std::string());
    } else {
      origin = api::make_object<api::messageOriginHiddenUser>(entry.origin.hidden);
    }
    message.forward_info_ = api::make_object<api::messageForwardInfo>(std::move(origin), kNow - 3600, nullptr,
                                                                      std::string());
  }

  // `delay`: the server confirms it that much later.
  api::object_ptr<api::message> outgoing(std::int64_t chatId, Entry entry, guint delay = 0) {
    const auto index = Count(chatId) + ++_sentExtra[chatId];
    const auto id = index * kIdStep;
    _entries[{chatId, id}] = std::move(entry);
    const auto temporary = id + 1;
    auto pending = messageAt(chatId, index);
    pending->id_ = temporary;
    pending->sending_state_ = api::make_object<api::messageSendingStatePending>(0);
    auto shown = messageAt(chatId, index);
    shown->id_ = temporary;
    shown->sending_state_ = api::make_object<api::messageSendingStatePending>(0);
    update(api::make_object<api::updateNewMessage>(std::move(shown)));
    const auto succeeded = [this, chatId, index, temporary] {
      update(api::make_object<api::updateMessageSendSucceeded>(messageAt(chatId, index), temporary));
      update(api::make_object<api::updateChatLastMessage>(chatId, messageAt(chatId, index),
                                                          std::vector<api::object_ptr<api::chatPosition>>()));
    };
    if (delay) later(delay, succeeded);
    else succeeded();
    return pending;
  }

  // A message as the chat has it now, null when there is none.
  api::object_ptr<api::message> existing(std::int64_t chatId, std::int64_t id) {
    if (chatId == kForumId) {
      const auto topic = findTopic(TopicOfId(id));
      const auto index = IndexOfId(id);
      if (!topic || index < 1 || index > topic->last) return nullptr;
      return topicMessage(topic->id, index, index > kTopicMessages ? _sentTexts[id] : "");
    }
    const auto index = int(id / kIdStep);
    if (index < 1 || index > Count(chatId) + _sentExtra[chatId]) return nullptr;
    return messageAt(chatId, index);
  }

  // As Telegram does: with the senders' names the copies say whose they were (of a forwarded one, whose it was
  // first); without them they are this account's own messages.
  ObjectPtr forwarded(api::forwardMessages &request) {
    auto result = api::make_object<api::messages>();
    const auto topicId = request.topic_id_ && request.topic_id_->get_id() == api::messageTopicForum::ID
        ? static_cast<api::messageTopicForum &>(*request.topic_id_).forum_topic_id_ : 1;
    for (const auto id : request.message_ids_) {
      auto source = existing(request.from_chat_id_, id);
      if (!source) {
        result->messages_.push_back(nullptr);
        continue;
      }
      auto entry = Entry();
      if (const auto text = source->content_->get_id() == api::messageText::ID
              ? static_cast<const api::messageText &>(*source->content_).text_.get() : nullptr) {
        entry.text = text->text_;
      } else if (source->content_->get_id() == api::messagePhoto::ID) {
        const auto &photo = static_cast<const api::messagePhoto &>(*source->content_);
        entry.photo = int(source->id_ / kIdStep);
        if (!request.remove_caption_ && photo.caption_) entry.text = photo.caption_->text_;
      }
      if (!request.send_copy_) {
        entry.forwarded = true;
        const auto origin = source->forward_info_ ? source->forward_info_->origin_.get() : nullptr;
        if (origin && origin->get_id() == api::messageOriginUser::ID) {
          entry.origin.user = static_cast<const api::messageOriginUser &>(*origin).sender_user_id_;
        } else if (origin && origin->get_id() == api::messageOriginChat::ID) {
          entry.origin.chat = static_cast<const api::messageOriginChat &>(*origin).sender_chat_id_;
        } else if (origin && origin->get_id() == api::messageOriginHiddenUser::ID) {
          entry.origin.hidden = static_cast<const api::messageOriginHiddenUser &>(*origin).sender_name_;
        } else if (source->sender_id_->get_id() == api::messageSenderUser::ID) {
          entry.origin.user = static_cast<const api::messageSenderUser &>(*source->sender_id_).user_id_;
        } else {
          entry.origin.chat = static_cast<const api::messageSenderChat &>(*source->sender_id_).chat_id_;
        }
      }
      if (request.chat_id_ == kForumId) {
        const auto into = findTopic(topicId);
        if (!into) return api::make_object<api::error>(400, "TOPIC_ID_INVALID");
        result->messages_.push_back(forumOutgoing(*into, std::move(entry)));
      } else {
        result->messages_.push_back(outgoing(request.chat_id_, std::move(entry)));
      }
    }
    result->total_count_ = int(result->messages_.size());
    return result;
  }


  // --- pinned messages -----------------------------------------------------------

  bool isPinned(std::int64_t chat, std::int64_t id) const {
    const auto it = _pinned.find(chat);
    return it != _pinned.end() && it->second.contains(id);
  }

  api::object_ptr<api::message> anyMessage(std::int64_t chat, std::int64_t id) {
    if (chat == kForumId) {
      const auto topic = TopicOfId(id);
      const auto index = IndexOfId(id);
      return topicMessage(topic, index, index > kTopicMessages ? _sentTexts[id] : "");
    }
    return messageAt(chat, int(id / kIdStep));
  }

  void setPinned(std::int64_t chat, std::int64_t id, bool pinned) {
    auto &ids = _pinned[chat];
    if (pinned ? !ids.insert(id).second : !ids.erase(id)) return;
    update(api::make_object<api::updateMessageIsPinned>(chat, id, pinned));
  }

  // Newest first, as TDLib answers; from_message_id itself is left out.
  ObjectPtr searchPinned(const api::searchChatMessages &request) {
    auto ids = std::vector<std::int64_t>();
    if (const auto it = _pinned.find(request.chat_id_); it != _pinned.end()) {
      const auto topic = request.topic_id_ && request.topic_id_->get_id() == api::messageTopicForum::ID
          ? static_cast<const api::messageTopicForum &>(*request.topic_id_).forum_topic_id_ : 0;
      for (const auto id : it->second) {
        if (!topic || TopicOfId(id) == topic) ids.push_back(id);
      }
    }
    std::ranges::sort(ids, std::greater<>());
    auto result = api::make_object<api::foundChatMessages>();
    result->total_count_ = int(ids.size());
    for (const auto id : ids) {
      if (request.from_message_id_ && id >= request.from_message_id_) continue;
      if (int(result->messages_.size()) == request.limit_) {
        result->next_from_message_id_ = result->messages_.back()->id_;
        break;
      }
      result->messages_.push_back(anyMessage(request.chat_id_, id));
    }
    return result;
  }

  bool pinnedRequest(std::uint64_t id, api::Function &function) {
    switch (function.get_id()) {
      case api::searchChatMessages::ID: {
        auto &request = static_cast<api::searchChatMessages &>(function);
        if (!request.filter_ || request.filter_->get_id() != api::searchMessagesFilterPinned::ID) return false;
        answer(id, searchPinned(request));
        return true;
      }
      case api::getChatPinnedMessage::ID: {
        const auto chat = static_cast<api::getChatPinnedMessage &>(function).chat_id_;
        const auto it = _pinned.find(chat);
        if (it == _pinned.end() || it->second.empty()) answer(id, api::make_object<api::error>(404, "Not Found"));
        else answer(id, anyMessage(chat, *it->second.rbegin()));
        return true;
      }
      case api::pinChatMessage::ID: {
        const auto &request = static_cast<api::pinChatMessage &>(function);
        if (request.chat_id_ == kForumId || request.chat_id_ == kChannelId) {
          answer(id, api::make_object<api::error>(400, "CHAT_ADMIN_REQUIRED"));
          return true;
        }
        setPinned(request.chat_id_, request.message_id_, true);
        answer(id, api::make_object<api::ok>());
        return true;
      }
      case api::unpinChatMessage::ID: {
        const auto &request = static_cast<api::unpinChatMessage &>(function);
        setPinned(request.chat_id_, request.message_id_, false);
        answer(id, api::make_object<api::ok>());
        return true;
      }
      case api::unpinAllChatMessages::ID: {
        const auto chat = static_cast<api::unpinAllChatMessages &>(function).chat_id_;
        const auto ids = _pinned[chat];
        for (const auto message : ids) setPinned(chat, message, false);
        answer(id, api::make_object<api::ok>());
        return true;
      }
      case api::unpinAllForumTopicMessages::ID: {
        const auto &request = static_cast<api::unpinAllForumTopicMessages &>(function);
        const auto ids = _pinned[request.chat_id_];
        for (const auto message : ids) {
          if (TopicOfId(message) == request.forum_topic_id_) setPinned(request.chat_id_, message, false);
        }
        answer(id, api::make_object<api::ok>());
        return true;
      }
      default:
        return false;
    }
  }

  // --- reactions -----------------------------------------------------------------

  struct Reaction {
    std::string key;  // The emoji, or "custom:ID".
    int count = 0;
    bool chosen = false;
    std::vector<std::int64_t> recent;  // Users, newest first; none in the channel.
  };
  using Reactions = std::vector<Reaction>;

  static api::object_ptr<api::ReactionType> ReactionType(const std::string &key) {
    if (key.starts_with("custom:")) return api::make_object<api::reactionTypeCustomEmoji>(std::atoll(key.c_str() + 7));
    return api::make_object<api::reactionTypeEmoji>(key);
  }

  static std::string ReactionKey(const api::ReactionType *type) {
    if (!type) return {};
    if (type->get_id() == api::reactionTypeEmoji::ID) return static_cast<const api::reactionTypeEmoji &>(*type).emoji_;
    if (type->get_id() == api::reactionTypeCustomEmoji::ID) {
      return "custom:" + std::to_string(static_cast<const api::reactionTypeCustomEmoji &>(*type).custom_emoji_id_);
    }
    return "paid";
  }

  // What a message has before anybody here does anything.
  static Reactions InitialReactions(std::int64_t chat, std::int64_t id) {
    auto result = Reactions();
    const auto thumbs = "\xF0\x9F\x91\x8D", heart = "\xE2\x9D\xA4", fire = "\xF0\x9F\x94\xA5", party = "\xF0\x9F\x8E\x89";
    if (chat == kReactionsChannelId) {
      const auto index = int(id / kIdStep);
      result.push_back({thumbs, 5 + index * 37 % 900});
      result.push_back({heart, 1 + index % 50 + (index % 4 == 0), index % 4 == 0});
      if (index % 7) result.push_back({fire, index % 7});
      if (index % 6 == 0) result.push_back({"custom:" + std::to_string(kCustomStill), 3});
      return result;
    }
    if (chat == kForumId) {
      const auto index = IndexOfId(id), topic = TopicOfId(id);
      if (index % 4 == 1) result.push_back({thumbs, 2, false, {kForumUsers + topic % 3, kForumUsers + (topic + 1) % 3}});
      if (index % 8 == 1) result.push_back({party, 1, true, {kSelfId}});
      return result;
    }
    if (chat < 1 || chat > kChatCount) return result;
    const auto index = int(id / kIdStep);
    if (index > MessagesInChat()) return result;
    if (index % 5 == 2) result.push_back({thumbs, 1, false, {chat}});
    if (index % 10 == 2) result.push_back({heart, 1, true, {kSelfId}});
    if (chat == 1 && index == MessagesInChat() - 3) result.push_back({"custom:" + std::to_string(kCustomStill), 1, false, {chat}});
    if (chat == 1 && index == MessagesInChat() - 4) result.push_back({"custom:" + std::to_string(kCustomAnimated), 1, false, {chat}});
    if (chat == 1 && index == MessagesInChat() - 5) result.push_back({"custom:" + std::to_string(kCustomNoStill), 1, false, {chat}});
    if (chat == kUnreadReactionChat && index == MessagesInChat()) result.push_back({fire, 1, false, {chat}});
    if (chat == kUnreadFarChat && index == FarReactionIndex()) result.push_back({fire, 1, false, {chat}});
    return result;
  }

  Reactions &reactionsOf(std::int64_t chat, std::int64_t id) {
    const auto key = std::make_pair(chat, id);
    auto it = _reactions.find(key);
    if (it == _reactions.end()) it = _reactions.emplace(key, InitialReactions(chat, id)).first;
    return it->second;
  }

  api::object_ptr<api::messageInteractionInfo> interactionInfo(std::int64_t chat, std::int64_t id) {
    auto info = api::make_object<api::messageInteractionInfo>();
    if (chat == kReactionsChannelId) info->view_count_ = 1000 + int(id / kIdStep);
    const auto &list = reactionsOf(chat, id);
    if (!list.empty()) {
      auto reactions = api::make_object<api::messageReactions>();
      // As TDLib: who reacted is told in groups, not in private chats or channels.
      reactions->can_get_added_reactions_ = chat == kForumId;
      for (const auto &reaction : list) {
        auto recent = std::vector<api::object_ptr<api::MessageSender>>();
        for (const auto user : reaction.recent) recent.push_back(api::make_object<api::messageSenderUser>(user));
        reactions->reactions_.push_back(api::make_object<api::messageReaction>(
            ReactionType(reaction.key), reaction.count, reaction.chosen,
            reaction.chosen ? api::make_object<api::messageSenderUser>(kSelfId) : nullptr, std::move(recent)));
      }
      info->reactions_ = std::move(reactions);
    }
    return info;
  }

  bool unreadReaction(std::int64_t chat, std::int64_t id) const {
    if (chat == kUnreadFarChat) return id == FarReactionIndex() * kIdStep && !_farReactionRead;
    return !_reactionRead && chat == kUnreadReactionChat && id == MessagesInChat() * kIdStep;
  }

  bool unreadMention(std::int64_t chat, std::int64_t id) const {
    const auto index = int(id / kIdStep);
    const auto far = FarMentionIndexes();
    return chat == kUnreadFarChat && std::ranges::find(far, index) != far.end() && !_farMentionsRead.contains(index);
  }

  int unreadMentionsLeft() const {
    return int(std::ranges::count_if(FarMentionIndexes(), [&](int index) { return !_farMentionsRead.contains(index); }));
  }

  // Seen on the screen (viewMessages), or all of them read: TDLib tells the chat's counts by the message.
  void readMention(std::int64_t chat, std::int64_t id) {
    if (!unreadMention(chat, id)) return;
    _farMentionsRead.insert(int(id / kIdStep));
    update(api::make_object<api::updateMessageMentionRead>(chat, id, unreadMentionsLeft()));
  }

  void readReaction(std::int64_t chat, std::int64_t id) {
    if (!unreadReaction(chat, id)) return;
    (chat == kUnreadFarChat ? _farReactionRead : _reactionRead) = true;
    update(api::make_object<api::updateMessageUnreadReactions>(
        chat, id, std::vector<api::object_ptr<api::unreadReaction>>(), 0));
  }

  // Newest first, as TDLib answers; from_message_id itself is left out.
  ObjectPtr searchUnread(const api::searchChatMessages &request, bool mentions) {
    auto ids = std::vector<std::int64_t>();
    const auto chat = request.chat_id_;
    if (mentions) {
      for (const auto index : FarMentionIndexes()) {
        if (unreadMention(chat, index * kIdStep)) ids.push_back(index * kIdStep);
      }
    } else {
      for (const auto id : {FarReactionIndex() * kIdStep, MessagesInChat() * kIdStep}) {
        if (unreadReaction(chat, id)) ids.push_back(id);
      }
    }
    std::ranges::sort(ids, std::greater<>());
    auto result = api::make_object<api::foundChatMessages>();
    result->total_count_ = int(ids.size());
    for (const auto id : ids) {
      if (request.from_message_id_ && id >= request.from_message_id_) continue;
      if (int(result->messages_.size()) == request.limit_) {
        result->next_from_message_id_ = result->messages_.back()->id_;
        break;
      }
      result->messages_.push_back(anyMessage(chat, id));
    }
    return result;
  }

  void applyReactions(api::message &message) {
    message.interaction_info_ = interactionInfo(message.chat_id_, message.id_);
    if (unreadReaction(message.chat_id_, message.id_)) {
      message.unread_reactions_.push_back(api::make_object<api::unreadReaction>(
          ReactionType("\xF0\x9F\x94\xA5"), api::make_object<api::messageSenderUser>(message.chat_id_), false));
    }
  }

  void reactionsChanged(std::int64_t chat, std::int64_t id) {
    update(api::make_object<api::updateMessageInteractionInfo>(chat, id, interactionInfo(chat, id)));
  }

  // Which reactions may be set: in the channel only a few, in Saved Messages tags (Telegram Premium).
  std::vector<std::string> available(std::int64_t chat) const {
    if (chat == kReactionsChannelId) {
      return {"\xF0\x9F\x91\x8D", "\xE2\x9D\xA4", "\xF0\x9F\x94\xA5", "\xF0\x9F\x8E\x89", "\xF0\x9F\x98\x81"};
    }
    return {"\xF0\x9F\x91\x8D", "\xE2\x9D\xA4", "\xF0\x9F\x94\xA5", "\xF0\x9F\xA5\xB0", "\xF0\x9F\x91\x8F",
            "\xF0\x9F\x98\x81", "\xF0\x9F\xA4\x94", "\xF0\x9F\xA4\xAF", "\xF0\x9F\x98\xB1", "\xF0\x9F\x8E\x89"};
  }

  ObjectPtr addReaction(const api::addMessageReaction &request) {
    const auto key = ReactionKey(request.reaction_type_.get());
    if (!std::ranges::count(available(request.chat_id_), key)) return api::make_object<api::error>(400, "REACTION_INVALID");
    auto &list = reactionsOf(request.chat_id_, request.message_id_);
    // One reaction without Telegram Premium: the one chosen before goes, as TDLib does.
    for (auto &reaction : list) {
      if (!reaction.chosen || reaction.key == key) continue;
      reaction.chosen = false;
      --reaction.count;
      std::erase(reaction.recent, kSelfId);
    }
    std::erase_if(list, [](const Reaction &reaction) { return reaction.count <= 0; });
    auto it = std::ranges::find(list, key, &Reaction::key);
    if (it == list.end()) {
      list.push_back({key});
      it = list.end() - 1;
    }
    if (!it->chosen) {
      it->chosen = true;
      ++it->count;
      if (request.chat_id_ != kReactionsChannelId) it->recent.insert(it->recent.begin(), kSelfId);
      if (it->recent.size() > 3) it->recent.resize(3);
    }
    reactionsChanged(request.chat_id_, request.message_id_);
    return api::make_object<api::ok>();
  }

  ObjectPtr removeReaction(const api::removeMessageReaction &request) {
    const auto key = ReactionKey(request.reaction_type_.get());
    auto &list = reactionsOf(request.chat_id_, request.message_id_);
    const auto it = std::ranges::find(list, key, &Reaction::key);
    if (it == list.end() || !it->chosen) return api::make_object<api::ok>();
    it->chosen = false;
    --it->count;
    std::erase(it->recent, kSelfId);
    std::erase_if(list, [](const Reaction &reaction) { return reaction.count <= 0; });
    reactionsChanged(request.chat_id_, request.message_id_);
    return api::make_object<api::ok>();
  }

  // Everybody who reacted: the recent ones, then the group's other members.
  ObjectPtr addedReactions(const api::getMessageAddedReactions &request) {
    if (request.chat_id_ != kForumId) return api::make_object<api::error>(400, "MESSAGE_ID_INVALID");
    const auto filter = ReactionKey(request.reaction_type_.get());
    auto result = api::make_object<api::addedReactions>();
    for (const auto &reaction : reactionsOf(request.chat_id_, request.message_id_)) {
      if (!filter.empty() && reaction.key != filter) continue;
      auto users = reaction.recent;
      for (auto other = kForumUsers; int(users.size()) < reaction.count; ++other) {
        if (!std::ranges::count(users, other)) users.push_back(other);
      }
      for (const auto user : users) {
        result->reactions_.push_back(api::make_object<api::addedReaction>(
            ReactionType(reaction.key), api::make_object<api::messageSenderUser>(user), user == kSelfId, kNow - 60));
      }
    }
    result->total_count_ = int(result->reactions_.size());
    return result;
  }

  ObjectPtr customEmojiStickers(const api::getCustomEmojiStickers &request) {
    auto result = api::make_object<api::stickers>();
    for (const auto id : request.custom_emoji_ids_) {
      auto sticker = api::make_object<api::sticker>();
      sticker->id_ = id;
      sticker->width_ = sticker->height_ = 100;
      sticker->full_type_ = api::make_object<api::stickerFullTypeCustomEmoji>(id, false);
      if (id == kCustomStill) {
        sticker->emoji_ = "\xF0\x9F\x8D\x8A";
        sticker->format_ = api::make_object<api::stickerFormatWebp>();
        sticker->sticker_ = EmojiFileObject(kCustomStillFile, CustomStillPath(), _customDownloaded);
      } else if (id == kCustomAnimated) {
        sticker->emoji_ = "\xF0\x9F\x90\xB3";
        sticker->format_ = api::make_object<api::stickerFormatTgs>();
        sticker->thumbnail_ = api::make_object<api::thumbnail>(api::make_object<api::thumbnailFormatWebp>(), 100, 100,
                                                              EmojiFileObject(kCustomThumbnailFile, CustomThumbnailPath(),
                                                                              _customDownloaded));
        sticker->sticker_ = EmojiFileObject(kCustomAnimatedFile, std::string(), false);
      } else if (id == kCustomNoStill) {
        sticker->emoji_ = "\xF0\x9F\x90\x9F";
        sticker->format_ = api::make_object<api::stickerFormatTgs>();
        sticker->thumbnail_ = api::make_object<api::thumbnail>(api::make_object<api::thumbnailFormatTgs>(), 100, 100,
                                                              EmojiFileObject(kCustomAnimatedFile + 1, std::string(), false));
        sticker->sticker_ = EmojiFileObject(kCustomAnimatedFile + 2, std::string(), false);
      } else {
        continue;
      }
      result->stickers_.push_back(std::move(sticker));
    }
    return result;
  }

  void addReactionsChannel() {
    auto group = api::make_object<api::supergroup>();
    group->id_ = kReactionsChannelGroupId;
    group->member_count_ = 25000;
    group->is_channel_ = true;
    group->status_ = api::make_object<api::chatMemberStatusMember>(0);
    update(api::make_object<api::updateSupergroup>(std::move(group)));
    auto chat = api::make_object<api::chat>();
    chat->id_ = kReactionsChannelId;
    chat->type_ = api::make_object<api::chatTypeSupergroup>(kReactionsChannelGroupId, true);
    chat->title_ = "Reactions";
    chat->notification_settings_ = api::make_object<api::chatNotificationSettings>();
    chat->last_message_ = messageAt(kReactionsChannelId, MessagesInChat());
    chat->last_read_inbox_message_id_ = MessagesInChat() * kIdStep;
    chat->positions_.push_back(
        api::make_object<api::chatPosition>(ListObject(false), kReactionsChannelOrder, false, nullptr));
    _orders[kReactionsChannelId] = {kReactionsChannelOrder, false};
    update(api::make_object<api::updateNewChat>(std::move(chat)));
  }

  // Somebody reacts to three posts of the channel every 150 ms while it is open.
  void burst() {
    for (auto i = 0; i < 3; ++i) {
      _burstSeed = _burstSeed * 1103515245 + 12345;
      const auto index = 1 + int((_burstSeed >> 8) % unsigned(MessagesInChat()));
      const auto id = index * kIdStep;
      auto &list = reactionsOf(kReactionsChannelId, id);
      if (!list.empty()) ++list.front().count;
      reactionsChanged(kReactionsChannelId, id);
      ++_burstUpdates;
    }
    if (_burstUpdates % 300 == 0) g_message("Scenario: %d reaction updates in the channel", _burstUpdates);
  }

  bool reactionRequest(std::uint64_t id, api::Function &function) {
    switch (function.get_id()) {
      case api::addMessageReaction::ID:
        answer(id, addReaction(static_cast<api::addMessageReaction &>(function)));
        return true;
      case api::removeMessageReaction::ID:
        answer(id, removeReaction(static_cast<api::removeMessageReaction &>(function)));
        return true;
      case api::getMessageAvailableReactions::ID: {
        const auto chat = static_cast<api::getMessageAvailableReactions &>(function).chat_id_;
        auto result = api::make_object<api::availableReactions>();
        for (const auto &key : available(chat)) {
          result->top_reactions_.push_back(api::make_object<api::availableReaction>(ReactionType(key), false));
        }
        result->are_tags_ = chat == kSelfId;
        answer(id, std::move(result));
        return true;
      }
      case api::getMessageAddedReactions::ID:
        answer(id, addedReactions(static_cast<api::getMessageAddedReactions &>(function)));
        return true;
      case api::getCustomEmojiStickers::ID:
        answer(id, customEmojiStickers(static_cast<api::getCustomEmojiStickers &>(function)));
        return true;
      case api::downloadFile::ID: {
        // The custom emoji pictures are not here until asked for.
        const auto file = static_cast<api::downloadFile &>(function).file_id_;
        if (WithAvatars() && file > kAvatarFileBase && file <= kAvatarFileBase + kChatCount) {
          answer(id, EmojiFileObject(file, PhotoFile((file - kAvatarFileBase) % kScenarioPictures, 320, 240), true));
          return true;
        }
        if (file != kCustomStillFile && file != kCustomThumbnailFile) return false;
        _customDownloaded = true;
        answer(id, EmojiFileObject(file, file == kCustomStillFile ? CustomStillPath() : CustomThumbnailPath(), true));
        return true;
      }
      case api::viewMessages::ID: {
        // Seen on the screen: its new reaction and its mention are read, as TDLib tells of a message it holds.
        const auto &request = static_cast<api::viewMessages &>(function);
        for (const auto message : request.message_ids_) {
          readReaction(request.chat_id_, message);
          readMention(request.chat_id_, message);
        }
        return false;
      }
      case api::searchChatMessages::ID: {
        const auto &request = static_cast<api::searchChatMessages &>(function);
        const auto filter = request.filter_ ? request.filter_->get_id() : 0;
        if (filter != api::searchMessagesFilterUnreadMention::ID
            && filter != api::searchMessagesFilterUnreadReaction::ID) {
          return false;
        }
        answer(id, searchUnread(request, filter == api::searchMessagesFilterUnreadMention::ID));
        return true;
      }
      case api::openChat::ID:
        if (static_cast<api::openChat &>(function).chat_id_ == kReactionsChannelId && !_burst) {
          _burst = g_timeout_add(kReactionBurstMs, +[](gpointer data) -> gboolean {
            static_cast<ScenarioTransport *>(data)->burst();
            return G_SOURCE_CONTINUE;
          }, this);
        }
        return false;
      case api::closeChat::ID:
        if (static_cast<api::closeChat &>(function).chat_id_ == kReactionsChannelId && _burst) {
          g_source_remove(_burst);
          _burst = 0;
        }
        return false;
      default:
        return false;
    }
  }

  // --- bots -----------------------------------------------------------------------

  static api::object_ptr<api::user> MakeBot(std::int64_t id, const std::string &name, const std::string &username) {
    auto bot = MakeUser(id, name, "Bot");
    bot->type_ = api::make_object<api::userTypeBot>();
    bot->usernames_ = api::make_object<api::usernames>();
    bot->usernames_->active_usernames_.push_back(username);
    bot->usernames_->editable_username_ = username;
    return bot;
  }

  static std::string BotName(std::int64_t id) {
    return id == kBotId ? "Helper Bot" : id == kWidgetBotId ? "Widget Bot" : "Fresh Bot";
  }

  void addBots() {
    update(api::make_object<api::updateUser>(MakeBot(kBotId, "Helper", "helperbot")));
    update(api::make_object<api::updateUser>(MakeBot(kFreshBotId, "Fresh", "freshbot")));
    update(api::make_object<api::updateUser>(MakeBot(kWidgetBotId, "Widget", "widgetbot")));
    const auto add = [&](std::int64_t id, std::int64_t order) {
      auto chat = api::make_object<api::chat>();
      chat->id_ = id;
      chat->type_ = api::make_object<api::chatTypePrivate>(id);
      chat->title_ = BotName(id);
      chat->notification_settings_ = api::make_object<api::chatNotificationSettings>();
      if (const auto count = Count(id)) {
        chat->last_message_ = messageAt(id, count);
        chat->last_read_inbox_message_id_ = count * kIdStep;
        if (IsBotChat(id)) chat->reply_markup_message_id_ = count * kIdStep;
      }
      chat->positions_.push_back(api::make_object<api::chatPosition>(ListObject(false), order, false, nullptr));
      _orders[id] = {order, false};
      update(api::make_object<api::updateNewChat>(std::move(chat)));
    };
    add(kBotId, kBotOrder);
    add(kFreshBotId, kFreshBotOrder);
    add(kWidgetBotId, kWidgetBotOrder);
  }

  // Friend 2 invited this account; the bot sent a widget; someone offered Grams for a gift (here, for the test).
  api::object_ptr<api::message> widgetBotMessage(int index) {
    const auto chatId = kWidgetBotId;
    if (index > kWidgetBotMessages) {
      // Sent here.
      auto message = MakeMessage(chatId, index * kIdStep, kSelfId, kNow, "");
      applyEntry(*message);
      return message;
    }
    auto message = MakeMessage(chatId, index * kIdStep, chatId, kNow - (kWidgetBotMessages - index) * 600, "");
    switch (index) {
      case 1: message->content_ = api::make_object<api::messageBotInvite>(2); break;
      case 2: {
        auto widget = api::make_object<api::messageWidget>();
        widget->width_ = 320;
        widget->height_ = 200;
        widget->html_ = "<p>Sunny</p>";
        widget->caption_ = Formatted("Weather in Berlin");
        message->content_ = std::move(widget);
        break;
      }
      case kWidgetBotRich: message->content_ = api::make_object<api::messageRichMessage>(WidgetBotRich()); break;
      default: {
        auto offer = api::make_object<api::messageUpgradedGiftOnChainPurchaseOffer>();
        offer->gift_ = api::make_object<api::upgradedGift>();
        offer->gift_->title_ = "Plush Pepe";
        offer->gift_->number_ = 7;
        offer->state_ = api::make_object<api::giftOnChainPurchaseOfferStatePending>();
        offer->gram_amount_ = 1'500'000'000;
        message->content_ = std::move(offer);
        break;
      }
    }
    message->is_pinned_ = isPinned(chatId, message->id_);
    return message;
  }

  // A heading, a paragraph with bold and with what looks like markup, a list, a last paragraph.
  static api::object_ptr<api::richMessage> WidgetBotRich() {
    const auto plain = [](const std::string &text) { return api::make_object<api::richTextPlain>(text); };
    auto blocks = std::vector<api::object_ptr<api::PageBlock>>();
    blocks.push_back(api::make_object<api::pageBlockTitle>(plain("Weekly forecast")));
    auto parts = std::vector<api::object_ptr<api::RichText>>();
    parts.push_back(plain("Rain on "));
    parts.push_back(api::make_object<api::richTextBold>(plain("Friday")));
    parts.push_back(plain(", <b>sun</b> & wind after."));
    blocks.push_back(api::make_object<api::pageBlockParagraph>(api::make_object<api::richTexts>(std::move(parts))));
    auto items = std::vector<api::object_ptr<api::pageBlockListItem>>();
    for (const auto *text : {"Umbrella", "Sunscreen"}) {
      auto item = std::vector<api::object_ptr<api::PageBlock>>();
      item.push_back(api::make_object<api::pageBlockParagraph>(plain(text)));
      items.push_back(api::make_object<api::pageBlockListItem>(std::string(), std::move(item), false, false, 0, std::string()));
    }
    blocks.push_back(api::make_object<api::pageBlockList>(std::move(items)));
    blocks.push_back(api::make_object<api::pageBlockParagraph>(plain("See you next week.")));
    return api::make_object<api::richMessage>(std::move(blocks), false, true);
  }

  static api::object_ptr<api::ReplyMarkup> botKeyboard(int kind) {
    const auto row = [](std::initializer_list<const char *> texts) {
      auto result = std::vector<api::object_ptr<api::keyboardButton>>();
      for (const auto *text : texts) {
        result.push_back(api::make_object<api::keyboardButton>(text, 0, nullptr, api::make_object<api::keyboardButtonTypeText>()));
      }
      return result;
    };
    switch (kind) {
      case kReplyKeyboard: {
        auto markup = api::make_object<api::replyMarkupShowKeyboard>();
        markup->rows_.push_back(row({"Weather", "News"}));
        markup->rows_.push_back(row({"Help"}));
        markup->resize_keyboard_ = true;
        return markup;
      }
      case kOneTimeKeyboard: {
        auto markup = api::make_object<api::replyMarkupShowKeyboard>();
        markup->rows_.push_back(row({"More", "Done"}));
        markup->one_time_ = true;
        return markup;
      }
      case kRemoveKeyboard:
        return api::make_object<api::replyMarkupRemoveKeyboard>(false);
      default:
        return nullptr;
    }
  }

  // Helper Bot's welcome: every kind of inline button the chat shows.
  static api::object_ptr<api::ReplyMarkup> inlineKeyboard() {
    const auto button = [](const char *text, api::object_ptr<api::InlineKeyboardButtonType> type) {
      return api::make_object<api::inlineKeyboardButton>(text, 0, nullptr, std::move(type));
    };
    auto markup = api::make_object<api::replyMarkupInlineKeyboard>();
    auto &rows = markup->rows_;
    rows.emplace_back();
    rows.back().push_back(button("Open", api::make_object<api::inlineKeyboardButtonTypeUrl>("https://example.org/bot")));
    rows.back().push_back(button("Hello", api::make_object<api::inlineKeyboardButtonTypeCallback>("hello")));
    rows.emplace_back();
    rows.back().push_back(button("Copy", api::make_object<api::inlineKeyboardButtonTypeCopyText>("copied text")));
    rows.back().push_back(button("Login", api::make_object<api::inlineKeyboardButtonTypeLoginUrl>("https://example.org/login", 7, std::string())));
    rows.emplace_back();
    rows.back().push_back(button("Alert", api::make_object<api::inlineKeyboardButtonTypeCallback>("alert")));
    rows.back().push_back(button("Disabled", api::make_object<api::inlineKeyboardButtonTypeDisabled>()));
    return markup;
  }

  api::object_ptr<api::message> botMessage(std::int64_t chatId, int index) {
    const auto count = Count(chatId);
    if (index > count) {
      // Sent here, or the bot's answer.
      auto message = MakeMessage(chatId, index * kIdStep, kSelfId, kNow, "");
      applyEntry(*message);
      return message;
    }
    const auto date = kNow - (count - index) * 600;
    switch (index) {
      case 1: {
        auto message = MakeMessage(chatId, kIdStep, chatId, date, "Welcome! Tap a button.");
        message->reply_markup_ = inlineKeyboard();
        return message;
      }
      case 2:
        return MakeMessage(chatId, 2 * kIdStep, kSelfId, date, "/start");
      default: {
        auto message = MakeMessage(chatId, 3 * kIdStep, chatId, date, "Choose:");
        message->reply_markup_ = botKeyboard(kReplyKeyboard);
        return message;
      }
    }
  }

  // The bot's message `ms` from now; with a keyboard, TDLib tells the chat about it as updateChatReplyMarkup.
  void botAnswers(std::int64_t chatId, const std::string &text, int keyboard, guint ms = kBotReplyMs) {
    later(ms, [this, chatId, text, keyboard] {
      const auto index = Count(chatId) + ++_sentExtra[chatId];
      _entries[{chatId, index * kIdStep}] = Entry{.text = text, .fromBot = chatId, .keyboard = keyboard};
      g_message("Scenario: %s answers \"%s\" keyboard=%d", BotName(chatId).c_str(), text.c_str(), keyboard);
      update(api::make_object<api::updateNewMessage>(messageAt(chatId, index)));
      update(api::make_object<api::updateChatLastMessage>(chatId, messageAt(chatId, index),
                                                          std::vector<api::object_ptr<api::chatPosition>>()));
      if (keyboard != kNoKeyboard) update(api::make_object<api::updateChatReplyMarkup>(chatId, messageAt(chatId, index)));
    });
  }

  // The same three commands for both bots; Fresh Bot is blocked until Restart.
  api::object_ptr<api::userFullInfo> botFullInfo(std::int64_t user) const {
    auto full = api::make_object<api::userFullInfo>();
    if (user == kFreshBotId && !_freshBotUnblocked) full->block_list_ = api::make_object<api::blockListMain>();
    auto info = api::make_object<api::botInfo>();
    info->short_description_ = "I help with tests.";
    info->description_ = user == kBotId ? "I help with tests: commands, keyboards and buttons." : "Start me.";
    const auto command = [&](const char *name, const char *description) {
      info->commands_.push_back(api::make_object<api::botCommand>(name, description, false));
    };
    command("help", "Show help");
    command("weather", "Weather today");
    command("news", "Latest news");
    full->bot_info_ = std::move(info);
    return full;
  }

  bool botRequest(std::uint64_t id, api::Function &function) {
    switch (function.get_id()) {
      case api::getUserFullInfo::ID: {
        const auto user = static_cast<api::getUserFullInfo &>(function).user_id_;
        if (!IsBotChat(user) && user != kWidgetBotId) return false;
        answer(id, botFullInfo(user));
        return true;
      }
      case api::setMessageSenderBlockList::ID: {
        const auto &request = static_cast<api::setMessageSenderBlockList &>(function);
        const auto sender = request.sender_id_ && request.sender_id_->get_id() == api::messageSenderUser::ID
            ? static_cast<const api::messageSenderUser &>(*request.sender_id_).user_id_ : 0;
        if (sender != kFreshBotId) return false;
        _freshBotUnblocked = !request.block_list_;
        g_message("Scenario: Fresh Bot %s", _freshBotUnblocked ? "unblocked" : "blocked");
        answer(id, api::make_object<api::ok>());
        // As TDLib tells it: the full info again, without the block.
        update(api::make_object<api::updateUserFullInfo>(kFreshBotId, botFullInfo(kFreshBotId)));
        return true;
      }
      case api::sendBotStartMessage::ID: {
        const auto &request = static_cast<api::sendBotStartMessage &>(function);
        if (!IsBotChat(request.chat_id_)) return false;
        g_message("Scenario: %s started \"%s\"", BotName(request.chat_id_).c_str(), request.parameter_.c_str());
        answer(id, outgoing(request.chat_id_, Entry{.text = "/start"}));
        botAnswers(request.chat_id_, "Hi! I'm " + BotName(request.chat_id_) + ". Pick:", kReplyKeyboard);
        return true;
      }
      case api::sendMessage::ID: {
        auto &request = static_cast<api::sendMessage &>(function);
        if (!IsBotChat(request.chat_id_)) return false;
        auto text = std::string();
        if (request.input_message_content_ && request.input_message_content_->get_id() == api::inputMessageText::ID) {
          text = static_cast<api::inputMessageText &>(*request.input_message_content_).text_->text_;
        }
        g_message("Scenario: sent to %s: \"%s\"", BotName(request.chat_id_).c_str(), text.c_str());
        answer(id, outgoing(request.chat_id_, Entry{.text = text}));
        if (text == "Weather") botAnswers(request.chat_id_, "Sunny, +20", kRemoveKeyboard);
        else if (text == "/news") botAnswers(request.chat_id_, "Nothing new. More?", kOneTimeKeyboard);
        else if (text.starts_with("/")) botAnswers(request.chat_id_, "Command " + text + " received", kNoKeyboard);
        else botAnswers(request.chat_id_, "You said: " + text, kNoKeyboard);
        return true;
      }
      case api::getCallbackQueryAnswer::ID: {
        const auto &request = static_cast<api::getCallbackQueryAnswer &>(function);
        if (!IsBotChat(request.chat_id_)) return false;
        const auto payload = request.payload_ && request.payload_->get_id() == api::callbackQueryPayloadData::ID
            ? static_cast<const api::callbackQueryPayloadData &>(*request.payload_).data_ : std::string();
        g_message("Scenario: callback \"%s\" on %lld", payload.c_str(), (long long)(request.message_id_ / kIdStep));
        auto result = api::make_object<api::callbackQueryAnswer>();
        if (payload == "hello") {
          result->text_ = Risky("Hello back!");
        } else if (payload == "alert") {
          result->text_ = "An alert from the bot";
          result->show_alert_ = true;
        }
        answer(id, std::move(result));
        return true;
      }
      case api::getLoginUrlInfo::ID: {
        const auto &request = static_cast<api::getLoginUrlInfo &>(function);
        if (!IsBotChat(request.chat_id_)) return false;
        g_message("Scenario: login info for button %lld", (long long)request.button_id_);
        answer(id, api::make_object<api::loginUrlInfoRequestConfirmation>("https://example.org/login", "example.org",
                                                                          kBotId, true));
        return true;
      }
      case api::getLoginUrl::ID: {
        const auto &request = static_cast<api::getLoginUrl &>(function);
        if (!IsBotChat(request.chat_id_)) return false;
        if (request.message_id_ != kIdStep) {
          answer(id, api::make_object<api::error>(400, "Message not found"));
          return true;
        }
        g_message("Scenario: login url for button %lld allow=%d", (long long)request.button_id_,
                  int(request.allow_write_access_));
        answer(id, api::make_object<api::httpUrl>("https://example.org/login?token=1"));
        return true;
      }
      default:
        return false;
    }
  }

  // --- section media-view: voice messages and songs ---------------------------

  void addMedia() {
    update(api::make_object<api::updateUser>(MakeUser(kMediaId, "Mira", "Sound")));
    auto chat = api::make_object<api::chat>();
    chat->id_ = kMediaId;
    chat->type_ = api::make_object<api::chatTypePrivate>(kMediaId);
    chat->title_ = "Mira Sound";
    chat->notification_settings_ = api::make_object<api::chatNotificationSettings>();
    chat->last_message_ = messageAt(kMediaId, kMediaMessages);
    chat->last_read_inbox_message_id_ = kMediaMessages * kIdStep;
    chat->positions_.push_back(api::make_object<api::chatPosition>(ListObject(false), kMediaOrder, false, nullptr));
    _orders[kMediaId] = {kMediaOrder, false};
    update(api::make_object<api::updateNewChat>(std::move(chat)));
  }

  // As TDLib has it: where the parts are kept once a download started, the part without a gap from its offset.
  api::object_ptr<api::file> mediaFile(std::int32_t id) {
    const auto size = MediaSize(id);
    auto &download = _mediaDownloads[id];
    if (id == kMediaVoice2File) download.have = {{0, size}};
    auto downloaded = std::int64_t(0);
    for (const auto &[start, end] : download.have) downloaded += end - start;
    auto prefix = std::int64_t(0);
    for (const auto &[start, end] : download.have) {
      if (start <= download.offset && end > download.offset) prefix = end - download.offset;
    }
    const auto complete = downloaded >= size;
    auto local = api::make_object<api::localFile>();
    local->path_ = (complete || download.active || downloaded > 0) ? MediaPath(id) : std::string();
    local->can_be_downloaded_ = true;
    local->is_downloading_active_ = download.active && !complete;
    local->is_downloading_completed_ = complete;
    local->download_offset_ = complete ? 0 : download.offset;
    local->downloaded_prefix_size_ = complete ? size : prefix;
    local->downloaded_size_ = downloaded;
    auto file = api::make_object<api::file>();
    file->id_ = id;
    file->size_ = size;
    file->local_ = std::move(local);
    file->remote_ = api::make_object<api::remoteFile>();
    return file;
  }

  api::object_ptr<api::message> mediaMessage(int index) {
    if (index > kMediaMessages) {
      // Sent here.
      auto message = MakeMessage(kMediaId, index * kIdStep, kSelfId, kNow, "");
      applyEntry(*message);
      return message;
    }
    const auto outgoing = index == 3;
    auto message = MakeMessage(kMediaId, index * kIdStep, outgoing ? kSelfId : kMediaId,
                               kNow - (kMediaMessages - index) * 600, "");
    const auto audio = [&](std::int32_t file, const char *title) {
      auto song = api::make_object<api::audio>();
      song->duration_ = MediaToneOf(file).seconds;
      song->title_ = title;
      song->performer_ = "Contrail";
      song->file_name_ = std::string(title) + ".wav";
      song->mime_type_ = "audio/x-wav";
      song->audio_ = mediaFile(file);
      return api::make_object<api::messageAudio>(std::move(song), Formatted(""));
    };
    const auto voice = [&](std::int32_t file) {
      auto note = api::make_object<api::voiceNote>();
      note->duration_ = MediaToneOf(file).seconds;
      note->mime_type_ = "audio/ogg";
      note->voice_ = mediaFile(file);
      return api::make_object<api::messageVoiceNote>(std::move(note), Formatted(""), false);
    };
    switch (index) {
      case 1: message->content_ = TextContent(Formatted("Voice messages and songs")); break;
      case 2: message->content_ = voice(kMediaVoiceFile); break;
      case 3: message->content_ = voice(kMediaVoice2File); break;
      case 4: message->content_ = audio(kMediaSongFile, "Slow Tone"); break;
      case 5: message->content_ = audio(kMediaSong2File, "Next Tone"); break;
      default: message->content_ = TextContent(Formatted("That's all")); break;
    }
    return message;
  }

  // A voice message this account recorded: its file is where the recorder left it, uploaded at once.
  Entry voiceEntry(api::inputMessageVoiceNote &content) {
    auto entry = Entry();
    const auto &note = content.voice_note_;
    if (note && note->voice_note_ && note->voice_note_->get_id() == api::inputFileLocal::ID) {
      entry.voice = static_cast<const api::inputFileLocal &>(*note->voice_note_).path_;
      entry.voiceDuration = note->duration_;
      entry.waveform = note->waveform_;
    }
    auto size = std::int64_t(0);
    GStatBuf info;
    if (!entry.voice.empty() && g_stat(entry.voice.c_str(), &info) == 0) size = info.st_size;
    g_message("Scenario: voice message sent: duration=%d waveform=%zu size=%lld", entry.voiceDuration,
              entry.waveform.size(), (long long)size);
    return entry;
  }

  api::object_ptr<api::MessageContent> sentVoice(std::int64_t index, const Entry &entry) {
    const auto id = kSentVoiceFiles + std::int32_t(index);
    _sentVoices[id] = entry.voice;
    auto note = api::make_object<api::voiceNote>();
    note->duration_ = entry.voiceDuration;
    note->waveform_ = entry.waveform;
    note->mime_type_ = "audio/ogg";
    note->voice_ = sentVoiceFile(id);
    return api::make_object<api::messageVoiceNote>(std::move(note), Formatted(""), false);
  }

  api::object_ptr<api::file> sentVoiceFile(std::int32_t id) {
    const auto &path = _sentVoices[id];
    GStatBuf info;
    const auto size = g_stat(path.c_str(), &info) == 0 ? std::int64_t(info.st_size) : 0;
    auto local = api::make_object<api::localFile>();
    local->path_ = path;
    local->is_downloading_completed_ = true;
    local->downloaded_prefix_size_ = size;
    local->downloaded_size_ = size;
    auto remote = api::make_object<api::remoteFile>();
    remote->is_uploading_completed_ = true;
    remote->uploaded_size_ = size;
    auto file = api::make_object<api::file>();
    file->id_ = id;
    file->size_ = size;
    file->local_ = std::move(local);
    file->remote_ = std::move(remote);
    return file;
  }

  void mediaTick() {
    auto any = false;
    for (auto &[file, download] : _mediaDownloads) {
      if (!download.active) continue;
      const auto size = MediaSize(file);
      // On from the end of the part at the offset; past the end of the file, from the first gap.
      auto from = download.offset;
      for (const auto &[start, end] : download.have) {
        if (start <= from && end > from) from = end;
      }
      if (from >= size) {
        from = 0;
        for (const auto &[start, end] : download.have) {
          if (start > from) break;
          from = std::max(from, end);
        }
        download.offset = from;
      }
      // The song comes at half the speed it plays.
      const auto step = file == kMediaSongFile ? kMediaStep / 2 : kMediaStep;
      if (from < size) AddPart(download.have, from, std::min(from + step, size));
      auto downloaded = std::int64_t(0);
      for (const auto &[start, end] : download.have) downloaded += end - start;
      download.active = downloaded < size;
      any = any || download.active;
      update(api::make_object<api::updateFile>(mediaFile(file)));
    }
    if (!any && _mediaTicker) {
      g_source_remove(_mediaTicker);
      _mediaTicker = 0;
    }
  }

  bool mediaRequest(std::uint64_t id, api::Function &function) {
    switch (function.get_id()) {
      case api::downloadFile::ID: {
        const auto &request = static_cast<api::downloadFile &>(function);
        const auto file = request.file_id_;
        if (_sentVoices.contains(file)) {
          answer(id, sentVoiceFile(file));
          return true;
        }
        if (file < kMediaVoiceFile || file > kMediaSong2File) return false;
        auto &download = _mediaDownloads[file];
        download.offset = request.offset_;
        if (file != kMediaVoice2File) {
          download.active = true;
          if (!_mediaTicker) {
            _mediaTicker = g_timeout_add(kMediaStepMs, +[](gpointer data) -> gboolean {
              static_cast<ScenarioTransport *>(data)->mediaTick();
              return G_SOURCE_CONTINUE;
            }, this);
          }
        }
        g_message("Scenario: media file %d asked from %lld", file, (long long)request.offset_);
        answer(id, mediaFile(file));
        return true;
      }
      case api::cancelDownloadFile::ID: {
        const auto file = static_cast<api::cancelDownloadFile &>(function).file_id_;
        if (file < kMediaVoiceFile || file > kMediaSong2File) return false;
        _mediaDownloads[file].active = false;
        update(api::make_object<api::updateFile>(mediaFile(file)));
        answer(id, api::make_object<api::ok>());
        return true;
      }
      default:
        return false;
    }
  }

  // --- section media-send: files sent and their uploads --------------------------

  struct SentFile {
    std::int32_t content = 0;  // The input content's id, as TDLib's constructors number them.
    std::string path;
    std::string name;
    std::string mime;
    std::int64_t size = 0;
    std::int64_t uploaded = 0;
    int width = 0;
    int height = 0;
    int duration = 0;
    bool streaming = false;
    bool thumbnail = false;
    std::string title;
    std::string performer;
    std::string caption;
  };
  struct Upload {
    std::int64_t chat = 0;
    int index = 0;
    std::int64_t temporary = 0;
    std::int32_t file = 0;
    std::int64_t album = 0;
  };

  // A file of a photo, a video, a GIF, music or a document; nothing for other content.
  std::optional<Entry> fileEntry(const api::InputMessageContent &content, std::int64_t album) {
    auto file = SentFile();
    file.content = content.get_id();
    const auto local = [&](const api::InputFile *input) {
      if (input && input->get_id() == api::inputFileLocal::ID) {
        file.path = static_cast<const api::inputFileLocal &>(*input).path_;
      }
    };
    const auto caption = [&](const api::formattedText *text) {
      if (text) file.caption = text->text_;
    };
    switch (content.get_id()) {
      case api::inputMessagePhoto::ID: {
        const auto &photo = static_cast<const api::inputMessagePhoto &>(content);
        local(photo.photo_->photo_.get());
        file.width = photo.photo_->width_;
        file.height = photo.photo_->height_;
        caption(photo.caption_.get());
        break;
      }
      case api::inputMessageVideo::ID: {
        const auto &video = static_cast<const api::inputMessageVideo &>(content);
        local(video.video_->video_.get());
        file.width = video.video_->width_;
        file.height = video.video_->height_;
        file.duration = video.video_->duration_;
        file.streaming = video.video_->supports_streaming_;
        file.thumbnail = video.video_->thumbnail_ != nullptr;
        caption(video.caption_.get());
        break;
      }
      case api::inputMessageAnimation::ID: {
        const auto &animation = static_cast<const api::inputMessageAnimation &>(content);
        local(animation.animation_->animation_.get());
        file.width = animation.animation_->width_;
        file.height = animation.animation_->height_;
        caption(animation.caption_.get());
        break;
      }
      case api::inputMessageAudio::ID: {
        const auto &audio = static_cast<const api::inputMessageAudio &>(content);
        local(audio.audio_->audio_.get());
        file.duration = audio.audio_->duration_;
        file.title = audio.audio_->title_;
        file.performer = audio.audio_->performer_;
        caption(audio.caption_.get());
        break;
      }
      case api::inputMessageDocument::ID: {
        const auto &document = static_cast<const api::inputMessageDocument &>(content);
        local(document.document_->document_.get());
        file.thumbnail = document.document_->thumbnail_ != nullptr;
        caption(document.caption_.get());
        break;
      }
      default: return std::nullopt;
    }
    GStatBuf info;
    if (file.path.empty() || g_stat(file.path.c_str(), &info) != 0) return std::nullopt;
    file.size = info.st_size;
    auto *name = g_path_get_basename(file.path.c_str());
    file.name = name;
    g_free(name);
    auto *type = g_content_type_guess(file.path.c_str(), nullptr, 0, nullptr);
    auto *mime = type ? g_content_type_get_mime_type(type) : nullptr;
    file.mime = mime ? mime : "application/octet-stream";
    g_free(mime);
    g_free(type);
    const auto kind = content.get_id() == api::inputMessagePhoto::ID       ? "photo"
                      : content.get_id() == api::inputMessageVideo::ID     ? "video"
                      : content.get_id() == api::inputMessageAnimation::ID ? "animation"
                      : content.get_id() == api::inputMessageAudio::ID     ? "audio"
                                                                           : "document";
    g_message("Scenario: sent %s name=%s size=%lld %dx%d duration=%d thumbnail=%d album=%lld caption=\"%s\"", kind,
              file.name.c_str(), (long long)file.size, file.width, file.height, file.duration, int(file.thumbnail),
              (long long)album, file.caption.c_str());
    const auto id = kSentFiles + std::int32_t(_sentFiles.size()) + 1;
    _sentFiles[id] = std::move(file);
    auto entry = Entry();
    entry.sentFile = id;
    entry.album = album;
    return entry;
  }

  api::object_ptr<api::file> sentFileObject(std::int32_t id) {
    const auto &sent = _sentFiles[id];
    auto local = api::make_object<api::localFile>();
    local->path_ = sent.path;
    local->is_downloading_completed_ = true;
    local->downloaded_prefix_size_ = sent.size;
    local->downloaded_size_ = sent.size;
    auto remote = api::make_object<api::remoteFile>();
    remote->is_uploading_completed_ = sent.uploaded >= sent.size;
    remote->is_uploading_active_ = !remote->is_uploading_completed_ && std::ranges::any_of(
        _uploads, [&](const Upload &upload) { return upload.file == id; });
    remote->uploaded_size_ = std::min(sent.uploaded, sent.size);
    auto file = api::make_object<api::file>();
    file->id_ = id;
    file->size_ = sent.size;
    file->local_ = std::move(local);
    file->remote_ = std::move(remote);
    return file;
  }

  api::object_ptr<api::MessageContent> sentContent(std::int32_t id) {
    const auto &sent = _sentFiles[id];
    auto caption = Formatted(sent.caption);
    switch (sent.content) {
      case api::inputMessagePhoto::ID: {
        auto photo = api::make_object<api::photo>();
        photo->sizes_.push_back(
            api::make_object<api::photoSize>("y", sentFileObject(id), sent.width, sent.height, std::vector<std::int32_t>()));
        return api::make_object<api::messagePhoto>(std::move(photo), nullptr, std::move(caption), false, false, false);
      }
      case api::inputMessageVideo::ID: {
        auto video = api::make_object<api::video>(sent.duration, sent.width, sent.height, sent.name, sent.mime, false,
                                                  sent.streaming, nullptr, nullptr, sentFileObject(id));
        return api::make_object<api::messageVideo>(std::move(video), std::vector<api::object_ptr<api::alternativeVideo>>(),
                                                   std::vector<api::object_ptr<api::videoStoryboard>>(), nullptr, 0,
                                                   std::move(caption), false, false, false);
      }
      case api::inputMessageAnimation::ID: {
        auto animation = api::make_object<api::animation>(sent.duration, sent.width, sent.height, sent.name, sent.mime,
                                                          false, nullptr, nullptr, sentFileObject(id));
        return api::make_object<api::messageAnimation>(std::move(animation), std::move(caption), false, false, false);
      }
      case api::inputMessageAudio::ID: {
        auto audio = api::make_object<api::audio>(sent.duration, sent.title, sent.performer, sent.name, sent.mime, nullptr,
                                                  nullptr, std::vector<api::object_ptr<api::thumbnail>>(),
                                                  sentFileObject(id));
        return api::make_object<api::messageAudio>(std::move(audio), std::move(caption));
      }
      default: {
        auto document = api::make_object<api::document>(sent.name, sent.mime, nullptr, nullptr, sentFileObject(id));
        return api::make_object<api::messageDocument>(std::move(document), std::move(caption));
      }
    }
  }

  // As outgoing(), but confirmed once its upload is done.
  api::object_ptr<api::message> uploading(std::int64_t chatId, const Entry &entry) {
    if (chatId == kPlacesId) placesSlowMode(30);
    const auto index = Count(chatId) + ++_sentExtra[chatId];
    const auto id = index * kIdStep;
    _entries[{chatId, id}] = entry;
    const auto temporary = id + 1;
    _uploads.push_back({chatId, index, temporary, entry.sentFile, entry.album});
    const auto pending = [&] {
      auto message = messageAt(chatId, index);
      message->id_ = temporary;
      message->sending_state_ = api::make_object<api::messageSendingStatePending>(0);
      return message;
    };
    update(api::make_object<api::updateNewMessage>(pending()));
    if (!_uploadTicker) {
      _uploadTicker = g_timeout_add(kUploadStepMs, +[](gpointer data) -> gboolean {
        static_cast<ScenarioTransport *>(data)->uploadTick();
        return G_SOURCE_CONTINUE;
      }, this);
    }
    return pending();
  }

  void confirmUpload(const Upload &upload) {
    update(api::make_object<api::updateMessageSendSucceeded>(messageAt(upload.chat, upload.index), upload.temporary));
    update(api::make_object<api::updateChatLastMessage>(upload.chat, messageAt(upload.chat, upload.index),
                                                        std::vector<api::object_ptr<api::chatPosition>>()));
  }

  void uploadTick() {
    if (_uploads.empty()) {
      g_source_remove(_uploadTicker);
      _uploadTicker = 0;
      return;
    }
    const auto upload = _uploads.front();
    auto &sent = _sentFiles[upload.file];
    sent.uploaded = std::min(sent.uploaded + kUploadStep, sent.size);
    if (sent.uploaded < sent.size) {
      update(api::make_object<api::updateFile>(sentFileObject(upload.file)));
      return;
    }
    _uploads.pop_front();
    update(api::make_object<api::updateFile>(sentFileObject(upload.file)));
    // An album goes when all of it is up, in its order.
    if (!upload.album) {
      confirmUpload(upload);
      return;
    }
    _uploaded.push_back(upload);
    if (std::ranges::any_of(_uploads, [&](const Upload &next) { return next.album == upload.album; })) return;
    for (const auto &done : _uploaded) {
      if (done.album == upload.album) confirmUpload(done);
    }
    std::erase_if(_uploaded, [&](const Upload &done) { return done.album == upload.album; });
  }

  bool sendingRequest(std::uint64_t id, api::Function &function) {
    switch (function.get_id()) {
      case api::sendMessageAlbum::ID: {
        auto &request = static_cast<api::sendMessageAlbum &>(function);
        const auto album = ++_albums;
        auto result = api::make_object<api::messages>();
        for (const auto &content : request.input_message_contents_) {
          if (auto entry = content ? fileEntry(*content, album) : std::nullopt) {
            result->messages_.push_back(uploading(request.chat_id_, *entry));
          }
        }
        result->total_count_ = int(result->messages_.size());
        answer(id, std::move(result));
        return true;
      }
      case api::deleteMessages::ID: {
        // A message being sent: its upload stops. The deletion itself is the scenario's as usual.
        const auto &request = static_cast<api::deleteMessages &>(function);
        for (const auto message : request.message_ids_) {
          const auto it = std::ranges::find_if(_uploads, [&](const Upload &upload) {
            return upload.chat == request.chat_id_ && upload.temporary == message;
          });
          if (it == _uploads.end()) continue;
          g_message("Scenario: upload of file %d stopped at %lld", it->file, (long long)_sentFiles[it->file].uploaded);
          _uploads.erase(it);
        }
        return false;
      }
      case api::downloadFile::ID: {
        const auto file = static_cast<api::downloadFile &>(function).file_id_;
        if (!_sentFiles.contains(file)) return false;
        answer(id, sentFileObject(file));
        return true;
      }
      default:
        return false;
    }
  }

  // --- the showcase channel, sponsored messages, links, downloads ------------------

  void addShowcase() {
    auto group = api::make_object<api::supergroup>();
    group->id_ = kShowcaseGroupId;
    group->member_count_ = 1200;
    group->is_channel_ = true;
    group->status_ = api::make_object<api::chatMemberStatusMember>(0);
    update(api::make_object<api::updateSupergroup>(std::move(group)));
    auto chat = api::make_object<api::chat>();
    chat->id_ = kShowcaseId;
    chat->type_ = api::make_object<api::chatTypeSupergroup>(kShowcaseGroupId, true);
    chat->title_ = "Showcase";
    chat->notification_settings_ = api::make_object<api::chatNotificationSettings>();
    chat->last_message_ = messageAt(kShowcaseId, kShowcaseMessages);
    chat->last_read_inbox_message_id_ = kShowcaseMessages * kIdStep;
    chat->positions_.push_back(api::make_object<api::chatPosition>(ListObject(false), kShowcaseOrder, false, nullptr));
    _orders[kShowcaseId] = {kShowcaseOrder, false};
    update(api::make_object<api::updateNewChat>(std::move(chat)));
  }

  // As TDLib has it now: the sticker is here from the start, the rest once its download has come.
  api::object_ptr<api::file> showcaseFile(std::int32_t id) {
    const auto size = ShowcaseSize(id);
    const auto it = _downloads.find(id);
    const auto downloaded = (id == kShowcaseStickerFile) ? size : (it == _downloads.end() ? 0 : it->second.downloaded);
    const auto complete = downloaded >= size;
    auto local = api::make_object<api::localFile>();
    local->path_ = complete ? ShowcasePath(id) : std::string();
    local->can_be_downloaded_ = true;
    local->is_downloading_active_ = it != _downloads.end() && it->second.active;
    local->is_downloading_completed_ = complete;
    local->downloaded_size_ = downloaded;
    local->downloaded_prefix_size_ = downloaded;
    auto file = api::make_object<api::file>();
    file->id_ = id;
    file->size_ = size;
    file->local_ = std::move(local);
    file->remote_ = api::make_object<api::remoteFile>();
    return file;
  }

  api::object_ptr<api::message> showcaseMessage(int index) {
    auto message = MakeMessage(kShowcaseId, index * kIdStep, kSelfId, kNow - (kShowcaseMessages - index) * 600, "");
    message->sender_id_ = api::make_object<api::messageSenderChat>(kShowcaseId);
    message->is_outgoing_ = false;
    message->is_channel_post_ = true;
    if (g_getenv("CONTRAIL_SCENARIO_GALLERY") && (index == 17 || index == 19)) {
      auto photo = api::move_object_as<api::messagePhoto>(PhotoContent(index));
      photo->has_spoiler_ = index == 19;
      message->content_ = std::move(photo);
      return message;
    }
    const auto user = [&](std::int64_t id) {
      message->sender_id_ = api::make_object<api::messageSenderUser>(id);
      message->is_channel_post_ = false;
    };
    switch (index) {
      case 1: message->content_ = api::make_object<api::messageSupergroupChatCreate>("Showcase"); break;
      case 2:
        message->content_ = TextContent(
            Marked("😀 Bold, italic and a link; 👍 then @friend1, #contrail, /help, t.me/friend1/5 and a tg link")
                .mark("Bold", api::make_object<api::textEntityTypeBold>())
                .mark("italic", api::make_object<api::textEntityTypeItalic>())
                .mark("a link", api::make_object<api::textEntityTypeTextUrl>("https://example.org/page"))
                .mark("@friend1", api::make_object<api::textEntityTypeMention>())
                .mark("#contrail", api::make_object<api::textEntityTypeHashtag>())
                .mark("/help", api::make_object<api::textEntityTypeBotCommand>())
                .mark("t.me/friend1/5", api::make_object<api::textEntityTypeUrl>())
                .mark("a tg link", api::make_object<api::textEntityTypeTextUrl>("tg://resolve?domain=friend2"))
                .take());
        break;
      case 3: message->content_ = api::make_object<api::messageChatChangeTitle>("Showcase"); break;
      case 4: {
        auto video = api::make_object<api::video>();
        video->duration_ = 42;
        video->width_ = 1280;
        video->height_ = 720;
        video->file_name_ = "clip.mp4";
        video->mime_type_ = "video/mp4";
        video->minithumbnail_ = MiniThumbnail();
        video->video_ = showcaseFile(kShowcaseVideoFile);
        auto content = api::make_object<api::messageVideo>();
        content->video_ = std::move(video);
        content->caption_ = Formatted("A video");
        message->content_ = std::move(content);
        break;
      }
      case 5: {
        auto animation = api::make_object<api::animation>();
        animation->duration_ = 3;
        animation->width_ = 320;
        animation->height_ = 240;
        animation->file_name_ = "loop.mp4";
        animation->mime_type_ = "video/mp4";
        animation->minithumbnail_ = MiniThumbnail();
        animation->animation_ = showcaseFile(kShowcaseGifFile);
        auto content = api::make_object<api::messageAnimation>();
        content->animation_ = std::move(animation);
        content->caption_ = Formatted(std::string());
        message->content_ = std::move(content);
        break;
      }
      case 6: {
        auto sticker = api::make_object<api::sticker>();
        sticker->id_ = 77;
        sticker->width_ = 512;
        sticker->height_ = 512;
        sticker->emoji_ = "😀";
        sticker->format_ = api::make_object<api::stickerFormatWebp>();
        sticker->full_type_ = api::make_object<api::stickerFullTypeRegular>(nullptr);
        sticker->sticker_ = showcaseFile(kShowcaseStickerFile);
        message->content_ = api::make_object<api::messageSticker>(std::move(sticker), false);
        break;
      }
      case 7:
      case 8: {
        auto content = api::make_object<api::messagePoll>();
        content->poll_ = MakePoll(index == 8);
        content->description_ = Formatted(std::string());
        message->content_ = std::move(content);
        break;
      }
      case 9:
        message->content_ = api::make_object<api::messageContact>(
            api::make_object<api::contact>("491701234567", "Anna", "K", std::string(), 0));
        break;
      case 10: {
        auto content = api::move_object_as<api::messageText>(TextContent(
            Marked("Read https://example.org/article")
                .mark("https://example.org/article", api::make_object<api::textEntityTypeUrl>())
                .take()));
        auto photo = api::make_object<api::photo>();
        photo->minithumbnail_ = MiniThumbnail();
        photo->sizes_.push_back(PhotoSize(3, "m", 320, 240));
        photo->sizes_.push_back(PhotoSize(3, "w", 2560, 1920));
        auto page = api::make_object<api::linkPreview>();
        page->url_ = "https://example.org/article";
        page->display_url_ = "example.org/article";
        page->site_name_ = "Example";
        page->title_ = "A page with a picture";
        page->description_ = Formatted("Its picture comes with the preview, and the chat goes on scrolling.");
        page->type_ = api::make_object<api::linkPreviewTypeArticle>(std::move(photo));
        content->link_preview_ = std::move(page);
        message->content_ = std::move(content);
        break;
      }
      case 11:
        user(2);
        message->content_ = api::make_object<api::messageChatAddMembers>(std::vector<std::int64_t>{4});
        break;
      case 12: message->content_ = api::make_object<api::messagePinMessage>(2 * kIdStep); break;
      case 13: {
        auto photo = api::make_object<api::chatPhoto>();
        photo->sizes_.push_back(PhotoSize(4, "a", 320, 240));
        message->content_ = api::make_object<api::messageChatChangePhoto>(std::move(photo));
        break;
      }
      case 14: {
        auto document = api::make_object<api::document>();
        document->file_name_ = "report.pdf";
        document->mime_type_ = "application/pdf";
        document->document_ = showcaseFile(kShowcaseDocumentFile);
        message->content_ = api::make_object<api::messageDocument>(std::move(document), Formatted(std::string()));
        break;
      }
      case 15:
        message->content_ = TextContent(Formatted(
            "A long line to wrap: "
            "https://example.org/a/very/long/path/without/any/spaces/that/has/to/break/somewhere/inside/the/bubble "
            "and Donaudampfschifffahrtsgesellschaftskapitänswitwenrentenversicherungsanstalt, then 😀😀😀 at the "
            "end of it all, written to be wider than any phone and most windows."));
        break;
      case 16:
        user(3);
        message->content_ = api::make_object<api::messageChatJoinByLink>();
        break;
      case 17:
        user(5);
        message->content_ = api::make_object<api::messageChatDeleteMember>(5);
        break;
      case 18:
        message->content_ = TextContent(Marked("🎉 A secret: hidden words 🙈, ask Friend 2 about it")
                                            .mark("hidden words", api::make_object<api::textEntityTypeSpoiler>())
                                            .mark("Friend 2", api::make_object<api::textEntityTypeMentionName>(2))
                                            .take());
        break;
      case 19: message->content_ = api::make_object<api::messageChatDeletePhoto>(); break;
      default: {
        auto content = api::move_object_as<api::messagePhoto>(PhotoContent(index));
        content->caption_ = Formatted("A photo with a caption");
        message->content_ = std::move(content);
        break;
      }
    }
    return message;
  }

  bool galleryRequest(std::uint64_t id, api::Function &function) {
    if (function.get_id() != api::searchChatMessages::ID) return false;
    const auto &request = static_cast<const api::searchChatMessages &>(function);
    if (!request.filter_ || request.filter_->get_id() != api::searchMessagesFilterPhotoAndVideo::ID) return false;
    auto matches = std::vector<api::object_ptr<api::message>>();
    const auto known = Count(request.chat_id_) + _sentExtra[request.chat_id_];
    for (auto index = known; index > 0; --index) {
      auto message = messageAt(request.chat_id_, index);
      if (!message || !message->content_) continue;
      const auto content = message->content_->get_id();
      if (content == api::messagePhoto::ID || content == api::messageVideo::ID) matches.push_back(std::move(message));
    }
    const auto from = std::ranges::find_if(matches, [&](const auto &message) {
      return !request.from_message_id_ || message->id_ <= request.from_message_id_;
    });
    const auto first = std::max(int(from - matches.begin()) + request.offset_, 0);
    const auto last = std::min(first + request.limit_, int(matches.size()));
    auto result = api::make_object<api::foundChatMessages>();
    result->total_count_ = int(matches.size());
    if (last < int(matches.size())) result->next_from_message_id_ = matches[last]->id_;
    for (auto index = first; index < last; ++index) result->messages_.push_back(std::move(matches[index]));
    answer(id, std::move(result));
    return true;
  }

  api::object_ptr<api::sponsoredMessages> sponsoredMessages(std::int64_t chat) {
    auto result = api::make_object<api::sponsoredMessages>();
    if (chat != kShowcaseId) return result;
    auto message = api::make_object<api::sponsoredMessage>();
    message->message_id_ = kSponsoredMessageId;
    message->can_be_reported_ = true;
    message->content_ = TextContent(Formatted("Contrail: Telegram for the phones that run Linux."));
    message->sponsor_ = api::make_object<api::advertisementSponsor>("https://t.me/friend1", nullptr,
                                                                     "Sponsor: Example Ltd");
    message->title_ = "Contrail";
    message->button_text_ = "View Channel";
    message->additional_info_ = "Ads by Telegram";
    result->messages_.push_back(std::move(message));
    return result;
  }

  // "friend3" is Friend 3's chat; "t.me/friend3/45" its message 45.
  static std::int64_t FriendOf(std::string_view name) {
    if (!name.starts_with("friend")) return 0;
    const auto id = std::atoll(std::string(name.substr(6)).c_str());
    return (id >= 1 && id <= kChatCount) ? id : 0;
  }

  static std::string LinkPath(std::string link) {
    for (const auto *prefix : {"https://", "http://", "t.me/", "tg://resolve?domain="}) {
      if (link.starts_with(prefix)) link.erase(0, std::string_view(prefix).size());
    }
    return link;
  }

  ObjectPtr internalLink(const std::string &link) {
    const auto path = LinkPath(link);
    if (!link.starts_with("tg:") && link.find("t.me/") == std::string::npos) {
      return api::make_object<api::error>(400, "Not a Telegram link");
    }
    // GLib gives a link from another app as "tg://socks/?...": TDLib reads both.
    if (link.starts_with("tg://socks?") || link.starts_with("tg://socks/?")) return proxyLink(link);
    if (link.starts_with("tg://settings")) return api::make_object<api::internalLinkTypeSettings>();
    if (path.starts_with("+") || path.starts_with("joinchat/") || link.starts_with("tg://join?")) {
      return api::make_object<api::internalLinkTypeChatInvite>(link);
    }
    const auto slash = path.find('/');
    const auto name = path.substr(0, slash);
    if (slash != std::string::npos) return api::make_object<api::internalLinkTypeMessage>(link);
    if (link.starts_with("tg://resolve?")) {
      return api::make_object<api::internalLinkTypePublicChat>(name, std::string(), false, std::string());
    }
    if (link.starts_with("tg:")) return api::make_object<api::internalLinkTypeUnknownDeepLink>(link);
    return api::make_object<api::internalLinkTypePublicChat>(name, std::string(), false, std::string());
  }

  ObjectPtr messageLinkInfo(const std::string &link) {
    const auto path = LinkPath(link);
    const auto slash = path.find('/');
    const auto chat = FriendOf(path.substr(0, slash));
    if (!chat || slash == std::string::npos) return api::make_object<api::error>(400, "Not found");
    auto info = api::make_object<api::messageLinkInfo>();
    info->is_public_ = true;
    info->chat_id_ = chat;
    info->message_ = messageAt(chat, std::atoi(path.c_str() + slash + 1));
    return info;
  }

  void downloadTick() {
    auto any = false;
    for (auto &[file, download] : _downloads) {
      if (!download.active) continue;
      download.downloaded = std::min(download.downloaded + kDownloadStep, ShowcaseSize(file));
      download.active = download.downloaded < ShowcaseSize(file);
      any = any || download.active;
      update(api::make_object<api::updateFile>(showcaseFile(file)));
    }
    if (!any && _downloadTicker) {
      g_source_remove(_downloadTicker);
      _downloadTicker = 0;
    }
  }

  bool showcaseRequest(std::uint64_t id, api::Function &function) {
    switch (function.get_id()) {
      case api::getChatSponsoredMessages::ID:
        answer(id, sponsoredMessages(static_cast<api::getChatSponsoredMessages &>(function).chat_id_));
        return true;
      case api::clickChatSponsoredMessage::ID: {
        const auto &request = static_cast<api::clickChatSponsoredMessage &>(function);
        g_message("Scenario: sponsored message %lld clicked, media=%d", (long long)request.message_id_,
                  int(request.is_media_click_));
        answer(id, api::make_object<api::ok>());
        return true;
      }
      case api::viewMessages::ID: {
        const auto &request = static_cast<api::viewMessages &>(function);
        if (request.chat_id_ == kShowcaseId && std::ranges::count(request.message_ids_, kSponsoredMessageId)) {
          g_message("Scenario: sponsored message %lld viewed", (long long)kSponsoredMessageId);
        }
        return false;
      }
      case api::searchPublicChat::ID: {
        const auto chat = FriendOf(static_cast<api::searchPublicChat &>(function).username_);
        if (chat) answer(id, makeChat(chat));
        else answer(id, api::make_object<api::error>(400, "USERNAME_NOT_OCCUPIED"));
        return true;
      }
      case api::getInternalLinkType::ID:
        answerLink(id, internalLink(static_cast<api::getInternalLinkType &>(function).link_));
        return true;
      case api::checkChatInviteLink::ID: {
        // t.me/+places: a chat joined already; t.me/+hikers: one to join; anything else has expired.
        const auto &link = static_cast<api::checkChatInviteLink &>(function).invite_link_;
        auto info = api::make_object<api::chatInviteLinkInfo>();
        info->type_ = api::make_object<api::inviteLinkChatTypeSupergroup>();
        if (link.ends_with("+places")) {
          info->chat_id_ = kPlacesId;
          info->title_ = "Places";
          info->member_count_ = 3;
        } else if (link.ends_with("+hikers")) {
          info->title_ = "Hikers";
          info->description_ = "Weekend walks";
          info->member_count_ = 7;
        } else {
          answerLink(id, api::make_object<api::error>(400, "INVITE_HASH_EXPIRED"));
          return true;
        }
        answerLink(id, std::move(info));
        return true;
      }
      case api::joinChatByInviteLink::ID: {
        g_message("Scenario: joined by %s", static_cast<api::joinChatByInviteLink &>(function).invite_link_.c_str());
        // The chat joined: the scenario's showcase stands in for it.
        auto chat = api::make_object<api::chat>();
        chat->id_ = kShowcaseId;
        answer(id, std::move(chat));
        return true;
      }
      case api::getMessageLinkInfo::ID:
        answer(id, messageLinkInfo(static_cast<api::getMessageLinkInfo &>(function).url_));
        return true;
      case api::resendMessages::ID:
        answer(id, resend(static_cast<api::resendMessages &>(function)));
        return true;
      case api::downloadFile::ID: {
        const auto file = static_cast<api::downloadFile &>(function).file_id_;
        if (file >= 1000000 && file < 2000000) {
          // A photo: on disk from the start, and TDLib tells so in its answer.
          const auto large = file % 10 == 1;
          auto size = PhotoSize((file - 1000000) / 10, "x", large ? 2560 : 320, large ? 1920 : 240);
          answer(id, std::move(size->photo_));
          return true;
        }
        if (file < kShowcaseVideoFile || file > kShowcaseDocumentFile) return false;
        auto &download = _downloads[file];
        if (file != kShowcaseStickerFile && download.downloaded < ShowcaseSize(file)) {
          download.active = true;
          if (!_downloadTicker) {
            _downloadTicker = g_timeout_add(kDownloadStepMs, +[](gpointer data) -> gboolean {
              static_cast<ScenarioTransport *>(data)->downloadTick();
              return G_SOURCE_CONTINUE;
            }, this);
          }
        }
        answer(id, showcaseFile(file));
        return true;
      }
      case api::cancelDownloadFile::ID: {
        const auto file = static_cast<api::cancelDownloadFile &>(function).file_id_;
        if (const auto it = _downloads.find(file); it != _downloads.end() && it->second.active) {
          it->second.active = false;
          update(api::make_object<api::updateFile>(showcaseFile(file)));
        }
        answer(id, api::make_object<api::ok>());
        return true;
      }
      default:
        return false;
    }
  }

  // --- the group with topics ---------------------------------------------------

  struct Topic {
    std::int32_t id = 0;
    std::string name;
    int last = kTopicMessages;  // Its messages are 1..last.
    std::int64_t readInbox = 0;
    int mentions = 0;
    bool pinned = false;
    bool closed = false;
    bool muted = false;
    std::string draft;
  };

  // A message id of the group: the topic in the lowest digit, so the topics' messages go in turn.
  static std::int64_t TopicMessageId(std::int32_t topic, int index) { return (std::int64_t(index) * 10 + topic) * kIdStep; }
  static std::int32_t TopicOfId(std::int64_t id) { return std::int32_t((id / kIdStep) % 10); }
  static int IndexOfId(std::int64_t id) { return int((id / kIdStep) / 10); }

  Topic *findTopic(std::int32_t id) {
    const auto it = std::ranges::find_if(_topics, [&](const Topic &topic) { return topic.id == id; });
    return it == _topics.end() ? nullptr : &*it;
  }

  static std::int64_t SenderOf(std::int32_t topic, int index) {
    return index % 3 == 0 ? kSelfId : kForumUsers + (index + topic) % 3;
  }

  api::object_ptr<api::message> topicMessage(std::int32_t topic, int index, const std::string &text = std::string()) {
    const auto id = TopicMessageId(topic, index);
    const auto date = std::min(kNow - (kTopicMessages - index) * 600 + topic * 10, kNow);
    auto message = MakeMessage(kForumId, id, SenderOf(topic, index), date,
                               text.empty() ? "Topic " + std::to_string(topic) + ", message " + std::to_string(index) : text);
    message->topic_id_ = api::make_object<api::messageTopicForum>(topic);
    applyEntry(*message);
    message->is_pinned_ = isPinned(kForumId, id);
    applyReactions(*message);
    return message;
  }

  int unreadOf(const Topic &topic) {
    auto result = 0;
    for (auto index = topic.last; index >= 1 && TopicMessageId(topic.id, index) > topic.readInbox; --index) {
      if (SenderOf(topic.id, index) != kSelfId) ++result;
    }
    return result;
  }

  api::object_ptr<api::chatNotificationSettings> topicSettings(const Topic &topic) {
    auto settings = api::make_object<api::chatNotificationSettings>();
    settings->use_default_mute_for_ = !topic.muted;
    settings->mute_for_ = topic.muted ? 0x7fffffff : 0;
    return settings;
  }

  api::object_ptr<api::draftMessage> topicDraft(const Topic &topic) {
    if (topic.draft.empty()) return nullptr;
    auto content = api::make_object<api::draftMessageContentText>();
    content->text_ = Formatted(topic.draft);
    auto draft = api::make_object<api::draftMessage>();
    draft->content_ = std::move(content);
    return draft;
  }

  api::object_ptr<api::forumTopic> forumTopic(const Topic &topic) {
    auto info = api::make_object<api::forumTopicInfo>(
        kForumId, topic.id, Risky(topic.name), api::make_object<api::forumTopicIcon>(0x6FB9F0, 0), kNow - 86400 * 30,
        api::make_object<api::messageSenderUser>(kForumUsers), topic.id == 1, false, topic.closed, false, false);
    auto result = api::make_object<api::forumTopic>();
    result->info_ = std::move(info);
    result->last_message_ = topicMessage(topic.id, topic.last, topic.last > kTopicMessages ? _sentTexts[TopicMessageId(topic.id, topic.last)] : "");
    result->order_ = result->last_message_->id_;
    result->is_pinned_ = topic.pinned;
    result->unread_count_ = unreadOf(topic);
    result->last_read_inbox_message_id_ = topic.readInbox;
    result->last_read_outbox_message_id_ = TopicMessageId(topic.id, topic.last);
    result->unread_mention_count_ = topic.mentions;
    result->notification_settings_ = topicSettings(topic);
    result->draft_message_ = topicDraft(topic);
    return result;
  }

  void topicChanged(const Topic &topic) {
    update(api::make_object<api::updateForumTopic>(kForumId, topic.id, topic.pinned, topic.readInbox,
                                                   TopicMessageId(topic.id, topic.last), topic.mentions, 0, 0,
                                                   topicSettings(topic), topicDraft(topic)));
  }

  // The group's last message, unread count and mentions follow its topics.
  api::object_ptr<api::message> forumLastMessage() {
    const Topic *newest = nullptr;
    for (const auto &topic : _topics) {
      if (!newest || TopicMessageId(topic.id, topic.last) > TopicMessageId(newest->id, newest->last)) newest = &topic;
    }
    const auto id = TopicMessageId(newest->id, newest->last);
    return topicMessage(newest->id, newest->last, newest->last > kTopicMessages ? _sentTexts[id] : "");
  }

  void forumCounters() {
    auto unread = 0, mentions = 0;
    auto read = std::int64_t(0);
    for (const auto &topic : _topics) {
      unread += unreadOf(topic);
      mentions += topic.mentions;
      read = std::max(read, topic.readInbox);
    }
    update(api::make_object<api::updateChatReadInbox>(kForumId, read, unread));
    update(api::make_object<api::updateChatUnreadMentionCount>(kForumId, mentions));
  }

  void addForum() {
    update(api::make_object<api::updateUser>(MakeUser(kForumUsers, "Anna", "K")));
    update(api::make_object<api::updateUser>(MakeUser(kForumUsers + 1, "Boris", "L")));
    update(api::make_object<api::updateUser>(MakeUser(kForumUsers + 2, "Clara", "M")));
    _topics = {
        {.id = 1, .name = "General"},
        {.id = 2, .name = "Announcements", .pinned = true, .closed = true},
        {.id = 3, .name = "Random", .mentions = 1},
        {.id = 4, .name = "Help", .muted = true},
    };
    for (auto &topic : _topics) topic.readInbox = TopicMessageId(topic.id, topic.last);
    // Random: the last few messages not read yet.
    findTopic(3)->readInbox = TopicMessageId(3, kTopicMessages - 4);
    supergroup(true);
    auto chat = api::make_object<api::chat>();
    chat->id_ = kForumId;
    chat->type_ = api::make_object<api::chatTypeSupergroup>(kForumGroupId, false);
    chat->title_ = Risky("Contrail Club");
    // Its members write, but send no media: the attach dialog doesn't open there.
    chat->permissions_ = api::make_object<api::chatPermissions>();
    chat->permissions_->can_send_basic_messages_ = true;
    chat->permissions_->can_send_other_messages_ = true;
    chat->permissions_->can_add_link_previews_ = true;
    chat->notification_settings_ = api::make_object<api::chatNotificationSettings>();
    chat->notification_settings_->use_default_mute_for_ = true;
    chat->last_message_ = forumLastMessage();
    chat->view_as_topics_ = true;
    chat->positions_.push_back(api::make_object<api::chatPosition>(ListObject(false), kForumOrder, false, nullptr));
    _orders[kForumId] = {kForumOrder, false};
    update(api::make_object<api::updateNewChat>(std::move(chat)));
    forumCounters();
  }

  void supergroup(bool forum) {
    auto group = api::make_object<api::supergroup>();
    group->id_ = kForumGroupId;
    group->member_count_ = 12;
    group->is_forum_ = forum;
    update(api::make_object<api::updateSupergroup>(std::move(group)));
  }

  ObjectPtr forumHistory(const api::getForumTopicHistory &request) {
    const auto topic = findTopic(request.forum_topic_id_);
    if (!topic) return api::make_object<api::error>(400, "TOPIC_ID_INVALID");
    // As in history(): from_message_id itself only with a negative offset. It may be of another topic.
    const auto from = request.from_message_id_;
    auto ids = std::vector<std::int64_t>();
    for (auto index = 1; index <= topic->last; ++index) ids.push_back(TopicMessageId(topic->id, index));
    auto position = from ? int(std::ranges::lower_bound(ids, from) - ids.begin()) : int(ids.size());
    const auto exists = position < int(ids.size()) && ids[position] == from;
    auto newest = exists ? (request.offset_ == 0 ? position - 1 : position - request.offset_) : position - 1 - request.offset_;
    newest = std::min(newest, int(ids.size()) - 1);
    auto result = api::make_object<api::messages>();
    for (auto i = newest; i >= 0 && int(result->messages_.size()) < request.limit_; --i) {
      const auto index = i + 1;
      result->messages_.push_back(topicMessage(topic->id, index, index > kTopicMessages ? _sentTexts[ids[i]] : ""));
    }
    result->total_count_ = int(ids.size());
    return result;
  }

  // "/in N text" and "/unforum" do what the other side would; anything else is sent into its topic.
  ObjectPtr forumSent(api::sendMessage &request) {
    const auto topicId = request.topic_id_ && request.topic_id_->get_id() == api::messageTopicForum::ID
        ? static_cast<api::messageTopicForum &>(*request.topic_id_).forum_topic_id_ : 1;
    auto text = std::string();
    if (request.input_message_content_ && request.input_message_content_->get_id() == api::inputMessageText::ID) {
      text = static_cast<api::inputMessageText &>(*request.input_message_content_).text_->text_;
    }
    if (text == "/unforum") {
      supergroup(false);
      return api::make_object<api::error>(400, "Scenario: the group has no topics now");
    }
    if (text.rfind("/pin ", 0) == 0) {
      setPinned(kForumId, TopicMessageId(topicId, std::atoi(text.c_str() + 5)), true);
      return api::make_object<api::error>(400, "Scenario: pinned by an admin");
    }
    auto incoming = text.rfind("/in ", 0) == 0;
    auto into = findTopic(topicId);
    if (incoming) {
      into = findTopic(std::atoi(text.c_str() + 4));
      const auto gap = text.find(' ', 4);
      text = gap == std::string::npos ? std::string("Hello") : text.substr(gap + 1);
    }
    if (!into) return api::make_object<api::error>(400, "TOPIC_ID_INVALID");
    // Every third index is this account's (SenderOf): skip to one of the right side.
    auto index = into->last + 1;
    while ((SenderOf(into->id, index) == kSelfId) != !incoming) ++index;
    into->last = index;
    const auto final = TopicMessageId(into->id, index);
    _sentTexts[final] = text;
    auto message = topicMessage(into->id, index, text);
    message->date_ = kNow;
    if (incoming) {
      update(api::make_object<api::updateNewMessage>(std::move(message)));
      update(api::make_object<api::updateChatLastMessage>(kForumId, forumLastMessage(),
                                                          std::vector<api::object_ptr<api::chatPosition>>()));
      forumCounters();
      return api::make_object<api::error>(400, "Scenario: a message came into topic " + std::to_string(into->id));
    }
    into->draft.clear();
    return sendInto(*into, index, std::move(message));
  }

  // This account's message `index` of a topic, sent there now.
  api::object_ptr<api::message> sendInto(Topic &into, int index, api::object_ptr<api::message> message) {
    const auto temporary = TopicMessageId(into.id, index) + 1;
    const auto text = _sentTexts[TopicMessageId(into.id, index)];
    auto pending = topicMessage(into.id, index, text);
    pending->id_ = temporary;
    pending->date_ = kNow;
    pending->sending_state_ = api::make_object<api::messageSendingStatePending>(0);
    auto shown = topicMessage(into.id, index, text);
    shown->id_ = temporary;
    shown->date_ = kNow;
    update(api::make_object<api::updateNewMessage>(std::move(shown)));
    update(api::make_object<api::updateMessageSendSucceeded>(std::move(message), temporary));
    update(api::make_object<api::updateChatLastMessage>(kForumId, forumLastMessage(),
                                                        std::vector<api::object_ptr<api::chatPosition>>()));
    topicChanged(into);
    return pending;
  }

  api::object_ptr<api::message> forumOutgoing(Topic &into, Entry entry) {
    auto index = into.last + 1;
    while (SenderOf(into.id, index) != kSelfId) ++index;
    into.last = index;
    const auto id = TopicMessageId(into.id, index);
    _sentTexts[id] = entry.text;
    _entries[{kForumId, id}] = std::move(entry);
    auto message = topicMessage(into.id, index, _sentTexts[id]);
    return sendInto(into, index, std::move(message));
  }

  // The requests about the group with topics; false for anything else.
  bool forumRequest(std::uint64_t id, api::Function &function) {
    switch (function.get_id()) {
      case api::getForumTopics::ID: {
        auto result = api::make_object<api::forumTopics>();
        if (static_cast<api::getForumTopics &>(function).chat_id_ == kForumId) {
          for (const auto &topic : _topics) result->topics_.push_back(forumTopic(topic));
        }
        result->total_count_ = int(result->topics_.size());
        answer(id, std::move(result));
        return true;
      }
      case api::getForumTopic::ID: {
        const auto &request = static_cast<api::getForumTopic &>(function);
        const auto topic = request.chat_id_ == kForumId ? findTopic(request.forum_topic_id_) : nullptr;
        if (topic) answer(id, forumTopic(*topic));
        else answer(id, api::make_object<api::error>(400, "TOPIC_ID_INVALID"));
        return true;
      }
      case api::getForumTopicHistory::ID:
        answer(id, forumHistory(static_cast<api::getForumTopicHistory &>(function)));
        return true;
      case api::setForumTopicNotificationSettings::ID: {
        auto &request = static_cast<api::setForumTopicNotificationSettings &>(function);
        if (const auto topic = findTopic(request.forum_topic_id_)) {
          const auto &settings = request.notification_settings_;
          topic->muted = settings && !settings->use_default_mute_for_ && settings->mute_for_ > 0;
          topicChanged(*topic);
        }
        answer(id, api::make_object<api::ok>());
        return true;
      }
      case api::readAllForumTopicMentions::ID: {
        if (const auto topic = findTopic(static_cast<api::readAllForumTopicMentions &>(function).forum_topic_id_)) {
          topic->mentions = 0;
          topicChanged(*topic);
          forumCounters();
        }
        answer(id, api::make_object<api::ok>());
        return true;
      }
      case api::readAllForumTopicReactions::ID:
        answer(id, api::make_object<api::ok>());
        return true;
      case api::sendMessage::ID: {
        auto &request = static_cast<api::sendMessage &>(function);
        if (request.chat_id_ != kForumId) return false;
        answer(id, forumSent(request));
        return true;
      }
      case api::viewMessages::ID: {
        auto &request = static_cast<api::viewMessages &>(function);
        if (request.chat_id_ != kForumId) return false;
        for (const auto message : request.message_ids_) {
          const auto topic = findTopic(TopicOfId(message));
          if (!topic || message <= topic->readInbox) continue;
          topic->readInbox = message;
          if (message >= TopicMessageId(topic->id, topic->last)) topic->mentions = 0;
          topicChanged(*topic);
        }
        forumCounters();
        answer(id, api::make_object<api::ok>());
        return true;
      }
      case api::setChatDraftMessage::ID: {
        auto &request = static_cast<api::setChatDraftMessage &>(function);
        if (request.chat_id_ != kForumId) return false;
        const auto forum = request.topic_id_ && request.topic_id_->get_id() == api::messageTopicForum::ID
            ? static_cast<api::messageTopicForum &>(*request.topic_id_).forum_topic_id_ : 0;
        if (const auto topic = findTopic(forum)) {
          topic->draft.clear();
          const auto &draft = request.draft_message_;
          if (draft && draft->content_ && draft->content_->get_id() == api::draftMessageContentText::ID) {
            const auto &text = static_cast<const api::draftMessageContentText &>(*draft->content_).text_;
            if (text) topic->draft = text->text_;
          }
          topicChanged(*topic);
        }
        answer(id, api::make_object<api::ok>());
        return true;
      }
      case api::getMessage::ID:
      case api::getRepliedMessage::ID: {
        const auto chat = function.get_id() == api::getMessage::ID
            ? static_cast<api::getMessage &>(function).chat_id_ : static_cast<api::getRepliedMessage &>(function).chat_id_;
        if (chat != kForumId) return false;
        const auto message = function.get_id() == api::getMessage::ID
            ? static_cast<api::getMessage &>(function).message_id_
            : static_cast<api::getRepliedMessage &>(function).message_id_;
        const auto topic = findTopic(TopicOfId(message));
        const auto index = IndexOfId(message);
        if (!topic || index < 1 || index > topic->last) {
          answer(id, api::make_object<api::error>(404, "Not Found"));
        } else {
          answer(id, topicMessage(topic->id, index, index > kTopicMessages ? _sentTexts[message] : ""));
        }
        return true;
      }
      case api::getChatHistory::ID:
        // Its messages are read in the topics.
        if (static_cast<api::getChatHistory &>(function).chat_id_ != kForumId) return false;
        answer(id, api::make_object<api::messages>(0, std::vector<api::object_ptr<api::message>>()));
        return true;
      default:
        return false;
    }
  }

  // --- places: locations, live locations, the chat's card ---------------------

  struct Place {
    std::int64_t sender = 0;
    std::string text;           // A text message when there is no position.
    double lat = 0.;
    double lon = 0.;
    std::string title;          // A venue.
    std::string address;
    std::int32_t period = 0;    // A live location.
    std::int32_t date = 0;
    std::int32_t editDate = 0;
    bool stopped = false;
  };

  // With a dot whatever the language.
  static std::string Ascii(double value) {
    char buffer[G_ASCII_DTOSTR_BUF_SIZE];
    return g_ascii_formatd(buffer, sizeof(buffer), "%.5f", value);
  }

  static std::int32_t RealNow() {
    return std::int32_t(g_get_real_time() / G_USEC_PER_SEC);
  }

  void addPlaces() {
    update(api::make_object<api::updateUser>(MakeUser(kPlacesUsers, "Anna", "Places")));
    update(api::make_object<api::updateUser>(MakeUser(kPlacesUsers + 1, "Boris", "Places")));
    auto bot = MakeUser(kVenueBotId, "Foursquare", "");
    update(api::make_object<api::updateUser>(std::move(bot)));
    auto group = api::make_object<api::supergroup>();
    group->id_ = kPlacesGroupId;
    group->member_count_ = 3;
    group->status_ = api::make_object<api::chatMemberStatusMember>(0);
    update(api::make_object<api::updateSupergroup>(std::move(group)));
    // Live locations need the time of now: a fixed date would have them over long ago.
    const auto now = RealNow();
    _places = {
        {.sender = kSelfId, .text = "Where shall we meet?", .date = now - 3600},
        {.sender = kPlacesUsers, .lat = 55.7558, .lon = 37.6173, .date = now - 3000},
        {.sender = kSelfId, .lat = 55.7539, .lon = 37.6208, .title = "Red Square", .address = "Moscow, Russia",
         .date = now - 2400},
        {.sender = kPlacesUsers + 1, .lat = 55.7520, .lon = 37.6175, .period = 3600, .date = now - 600,
         .editDate = now - 120},
        {.sender = kPlacesUsers, .text = "On my way", .date = now - 60},
    };
    // CONTRAIL_SCENARIO_LIVE=1: as after a restart, this account still shares a live location here.
    if (g_getenv("CONTRAIL_SCENARIO_LIVE")) {
      _places.push_back({.sender = kSelfId, .lat = 55.7600, .lon = 37.6200, .period = 0x7FFFFFFF, .date = now - 900});
    }
    auto chat = api::make_object<api::chat>();
    chat->id_ = kPlacesId;
    chat->type_ = api::make_object<api::chatTypeSupergroup>(kPlacesGroupId, false);
    chat->title_ = "Places";
    chat->notification_settings_ = api::make_object<api::chatNotificationSettings>();
    chat->last_message_ = placeMessage(int(_places.size()));
    chat->last_read_inbox_message_id_ = std::int64_t(_places.size()) * kIdStep;
    chat->positions_.push_back(api::make_object<api::chatPosition>(ListObject(false), kPlacesOrder, false, nullptr));
    _orders[kPlacesId] = {kPlacesOrder, false};
    update(api::make_object<api::updateNewChat>(std::move(chat)));
    if (g_getenv("CONTRAIL_SCENARIO_LIVE")) activeLive();
  }

  // Places has slow mode: 30 seconds between messages, from the files sent there on.
  api::object_ptr<api::supergroupFullInfo> placesFullInfo() const {
    auto full = api::make_object<api::supergroupFullInfo>();
    full->description_ = "Where we meet";
    full->member_count_ = 3;
    full->slow_mode_delay_ = 30;
    const auto left = (_placesSlowModeUntil - g_get_monotonic_time()) / 1e6;
    full->slow_mode_delay_expires_in_ = left > 0 ? left : 0;
    // Helper Bot is in the group: its commands go into the group's menu as "/help@helperbot".
    auto commands = api::make_object<api::botCommands>();
    commands->bot_user_id_ = kBotId;
    commands->commands_.push_back(api::make_object<api::botCommand>("help", "Show help", false));
    full->bot_commands_.push_back(std::move(commands));
    return full;
  }
  void placesSlowMode(int seconds) {
    _placesSlowModeUntil = g_get_monotonic_time() + std::int64_t(seconds) * 1000000;
    update(api::make_object<api::updateSupergroupFullInfo>(kPlacesGroupId, placesFullInfo()));
  }

  bool placeLive(const Place &place) const {
    return place.text.empty() && place.period && !place.stopped
           && (place.period == 0x7FFFFFFF || place.date + place.period > RealNow());
  }

  // What TDLib tells about this account's own live locations whenever their list changes.
  void activeLive() {
    auto messages = std::vector<api::object_ptr<api::message>>();
    for (auto index = 1; index <= int(_places.size()); ++index) {
      const auto &place = _places[std::size_t(index - 1)];
      if (place.sender == kSelfId && placeLive(place)) messages.push_back(placeMessage(index));
    }
    update(api::make_object<api::updateActiveLiveLocationMessages>(std::move(messages)));
  }

  ObjectPtr editLive(api::editMessageLiveLocation &request) {
    const auto index = int(request.message_id_ / kIdStep);
    if (index < 1 || index > int(_places.size()) || !_places[std::size_t(index - 1)].period) {
      return api::make_object<api::error>(400, "MESSAGE_ID_INVALID");
    }
    auto &place = _places[std::size_t(index - 1)];
    if (!placeLive(place)) return api::make_object<api::error>(400, "MESSAGE_NOT_MODIFIED");
    const auto now = RealNow();
    if (!request.location_ || !request.location_->location_) {
      // Stopped: the server shortens it to the time it went on.
      place.stopped = true;
      place.period = std::max(now - place.date, 1);
      g_message("Scenario: live location %d stopped", index);
    } else {
      place.lat = request.location_->location_->latitude_;
      place.lon = request.location_->location_->longitude_;
      g_message("Scenario: live location %d moved to %s %s", index, Ascii(place.lat).c_str(), Ascii(place.lon).c_str());
    }
    place.editDate = now;
    update(api::make_object<api::updateMessageContent>(kPlacesId, request.message_id_,
                                                         std::move(placeMessage(index)->content_)));
    update(api::make_object<api::updateMessageEdited>(kPlacesId, request.message_id_, now, nullptr));
    if (place.stopped) activeLive();
    return placeMessage(index);
  }

  api::object_ptr<api::message> placeMessage(int index) {
    const auto &place = _places[std::size_t(index - 1)];
    auto message = MakeMessage(kPlacesId, index * kIdStep, place.sender, place.date, place.text);
    message->edit_date_ = place.editDate;
    if (!place.text.empty()) return message;
    auto location = api::make_object<api::location>(place.lat, place.lon, 0.);
    if (place.period) {
      const auto left = (place.period == 0x7FFFFFFF) ? place.period : std::max(place.date + place.period - RealNow(), 0);
      message->content_ = api::make_object<api::messageLiveLocation>(
          api::make_object<api::liveLocation>(std::move(location), place.period, 0, 0),
          place.stopped ? 0 : left);
    } else if (!place.title.empty()) {
      message->content_ = api::make_object<api::messageVenue>(
          api::make_object<api::venue>(std::move(location), place.title, place.address, "foursquare", "4b", ""));
    } else {
      message->content_ = api::make_object<api::messageLocation>(std::move(location));
    }
    return message;
  }

  api::object_ptr<api::message> placeSent(api::sendMessage &request) {
    auto place = Place{.sender = kSelfId, .date = RealNow()};
    const auto content = request.input_message_content_.get();
    if (content && content->get_id() == api::inputMessageLocation::ID) {
      const auto &location = static_cast<api::inputMessageLocation *>(content)->location_;
      place.lat = location->latitude_;
      place.lon = location->longitude_;
    } else if (content && content->get_id() == api::inputMessageLiveLocation::ID) {
      const auto &live = static_cast<api::inputMessageLiveLocation *>(content)->location_;
      place.lat = live->location_->latitude_;
      place.lon = live->location_->longitude_;
      place.period = live->live_period_;
    } else if (content && content->get_id() == api::inputMessageVenue::ID) {
      const auto &venue = static_cast<api::inputMessageVenue *>(content)->venue_;
      place.lat = venue->location_->latitude_;
      place.lon = venue->location_->longitude_;
      place.title = venue->title_;
      place.address = venue->address_;
    } else if (content && content->get_id() == api::inputMessageText::ID) {
      place.text = static_cast<api::inputMessageText *>(content)->text_->text_;
    } else {
      // A file: slow mode holds from it on (the attach dialog checks it).
      place.text = "?";
      placesSlowMode(30);
    }
    g_message("Scenario: sent to Places: %s %s %s \"%s\" period %d", place.text.c_str(), Ascii(place.lat).c_str(),
              Ascii(place.lon).c_str(), place.title.c_str(), place.period);
    _places.push_back(std::move(place));
    const auto index = int(_places.size());
    const auto temporary = index * kIdStep + 1;
    const auto pending = [&] {
      auto message = placeMessage(index);
      message->id_ = temporary;
      message->sending_state_ = api::make_object<api::messageSendingStatePending>(0);
      return message;
    };
    update(api::make_object<api::updateNewMessage>(pending()));
    later(200, [this, index, temporary] {
      update(api::make_object<api::updateMessageSendSucceeded>(placeMessage(index), temporary));
      update(api::make_object<api::updateChatLastMessage>(kPlacesId, placeMessage(index),
                                                          std::vector<api::object_ptr<api::chatPosition>>()));
      if (_places[std::size_t(index - 1)].period) activeLive();
    });
    return pending();
  }

  api::object_ptr<api::file> mapFile(const api::getMapThumbnailFile &request) {
    const auto id = kMapFileIds + (++_mapFiles);
    auto local = api::make_object<api::localFile>();
    local->path_ = PhotoFile(7, request.width_ * request.scale_, request.height_ * request.scale_);
    local->can_be_downloaded_ = true;
    local->is_downloading_completed_ = true;
    auto file = api::make_object<api::file>();
    file->id_ = id;
    file->local_ = std::move(local);
    file->remote_ = api::make_object<api::remoteFile>();
    return file;
  }

  // The requests about locations and the "Places" group; false for anything else.
  bool placesRequest(std::uint64_t id, api::Function &function) {
    switch (function.get_id()) {
      case api::getMapThumbnailFile::ID: {
        auto file = mapFile(static_cast<api::getMapThumbnailFile &>(function));
        update(api::make_object<api::updateFile>(mapFile(static_cast<api::getMapThumbnailFile &>(function))));
        answer(id, std::move(file));
        return true;
      }
      case api::searchPublicChat::ID: {
        if (static_cast<api::searchPublicChat &>(function).username_ != "foursquare") return false;
        auto chat = api::make_object<api::chat>();
        chat->id_ = kVenueBotId;
        chat->type_ = api::make_object<api::chatTypePrivate>(kVenueBotId);
        chat->title_ = "Foursquare";
        chat->notification_settings_ = api::make_object<api::chatNotificationSettings>();
        answer(id, std::move(chat));
        return true;
      }
      case api::getInlineQueryResults::ID: {
        const auto &request = static_cast<api::getInlineQueryResults &>(function);
        auto result = api::make_object<api::inlineQueryResults>();
        const auto lat = request.user_location_ ? request.user_location_->latitude_ : 0.;
        const auto lon = request.user_location_ ? request.user_location_->longitude_ : 0.;
        const char *names[] = {"Coffee House", "City Park", "Old Bookshop"};
        for (auto i = 0; i < 3; ++i) {
          const auto title = request.query_.empty() ? std::string(names[i]) : request.query_ + " " + std::to_string(i + 1);
          result->results_.push_back(api::make_object<api::inlineQueryResultVenue>(
              "venue" + std::to_string(i),
              api::make_object<api::venue>(api::make_object<api::location>(lat + 0.001 * (i + 1), lon, 0.), title,
                                           "Street " + std::to_string(i + 1), "foursquare", "4b" + std::to_string(i), ""),
              nullptr));
        }
        g_message("Scenario: places near %s %s \"%s\"", Ascii(lat).c_str(), Ascii(lon).c_str(), request.query_.c_str());
        answer(id, std::move(result));
        return true;
      }
      case api::sendMessage::ID: {
        auto &request = static_cast<api::sendMessage &>(function);
        if (request.chat_id_ != kPlacesId) return false;
        answer(id, placeSent(request));
        return true;
      }
      case api::getChatHistory::ID: {
        const auto &request = static_cast<api::getChatHistory &>(function);
        if (request.chat_id_ != kPlacesId) return false;
        auto result = api::make_object<api::messages>();
        const auto count = int(_places.size());
        auto newest = request.from_message_id_ ? int(request.from_message_id_ / kIdStep) : count + 1;
        newest -= request.offset_;
        if (request.offset_ == 0) --newest;
        newest = std::min(newest, count);
        for (auto index = newest; index >= 1 && int(result->messages_.size()) < request.limit_; --index) {
          result->messages_.push_back(placeMessage(index));
        }
        result->total_count_ = count;
        answer(id, std::move(result));
        return true;
      }
      case api::editMessageLiveLocation::ID: {
        auto &request = static_cast<api::editMessageLiveLocation &>(function);
        if (request.chat_id_ != kPlacesId) return false;
        answer(id, editLive(request));
        return true;
      }
      case api::searchChatRecentLocationMessages::ID: {
        auto result = api::make_object<api::messages>();
        if (static_cast<api::searchChatRecentLocationMessages &>(function).chat_id_ == kPlacesId) {
          for (auto index = int(_places.size()); index >= 1; --index) {
            if (placeLive(_places[std::size_t(index - 1)])) result->messages_.push_back(placeMessage(index));
          }
        }
        result->total_count_ = int(result->messages_.size());
        answer(id, std::move(result));
        return true;
      }
      case api::getContacts::ID: {
        answer(id, api::make_object<api::users>(5, std::vector<std::int64_t>{1, 2, 3, kPlacesUsers, kPlacesUsers + 1}));
        return true;
      }
      case api::searchContacts::ID: {
        // The server finds Boris by his last name too.
        const auto &query = static_cast<api::searchContacts &>(function).query_;
        auto ids = std::vector<std::int64_t>();
        if (query.find("Plac") != std::string::npos) ids = {kPlacesUsers, kPlacesUsers + 1};
        g_message("Scenario: contacts searched for \"%s\"", query.c_str());
        answer(id, api::make_object<api::users>(int(ids.size()), std::move(ids)));
        return true;
      }
      case api::getUser::ID: {
        const auto user = static_cast<api::getUser &>(function).user_id_;
        auto result = (user >= kPlacesUsers && user <= kPlacesUsers + 1)
                          ? MakeUser(user, user == kPlacesUsers ? "Anna" : "Boris", "Places")
                          : MakeUser(user, "Friend", std::to_string(user));
        result->phone_number_ = "7999000" + std::to_string(1000 + user % 1000);
        answer(id, std::move(result));
        return true;
      }
      case api::getUserFullInfo::ID: {
        auto full = api::make_object<api::userFullInfo>();
        full->bio_ = Formatted("Loves maps");
        answer(id, std::move(full));
        return true;
      }
      case api::getSupergroupFullInfo::ID: {
        if (static_cast<api::getSupergroupFullInfo &>(function).supergroup_id_ != kPlacesGroupId) return false;
        answer(id, placesFullInfo());
        return true;
      }
      case api::getSupergroupMembers::ID: {
        if (static_cast<api::getSupergroupMembers &>(function).supergroup_id_ != kPlacesGroupId) return false;
        auto result = api::make_object<api::chatMembers>();
        const auto member = [&](std::int64_t user, api::object_ptr<api::ChatMemberStatus> status) {
          result->members_.push_back(api::make_object<api::chatMember>(
              api::make_object<api::messageSenderUser>(user), std::string(), 0, 0, std::move(status)));
        };
        member(kSelfId, api::make_object<api::chatMemberStatusCreator>(false, true));
        member(kPlacesUsers, api::make_object<api::chatMemberStatusAdministrator>(false, nullptr));
        member(kPlacesUsers + 1, api::make_object<api::chatMemberStatusMember>(0));
        result->total_count_ = 3;
        answer(id, std::move(result));
        return true;
      }
      case api::createPrivateChat::ID: {
        const auto user = static_cast<api::createPrivateChat &>(function).user_id_;
        if (user != kPlacesUsers && user != kPlacesUsers + 1) return false;
        const auto make = [&] {
          auto chat = api::make_object<api::chat>();
          chat->id_ = user;
          chat->type_ = api::make_object<api::chatTypePrivate>(user);
          chat->title_ = user == kPlacesUsers ? "Anna Places" : "Boris Places";
          chat->notification_settings_ = api::make_object<api::chatNotificationSettings>();
          return chat;
        };
        update(api::make_object<api::updateNewChat>(make()));
        answerLink(id, make());
        return true;
      }
      case api::getMessage::ID: {
        const auto &request = static_cast<api::getMessage &>(function);
        if (request.chat_id_ != kPlacesId) return false;
        const auto index = int(request.message_id_ / kIdStep);
        if (index >= 1 && index <= int(_places.size())) answer(id, placeMessage(index));
        else answer(id, api::make_object<api::error>(404, "Not Found"));
        return true;
      }
      default:
        return false;
    }
  }

  // --- settings and the app in the background ------------------------------------

  template <typename Type>
  static const Type *As(const api::Object *object) {
    return object && object->get_id() == Type::ID ? static_cast<const Type *>(object) : nullptr;
  }

  // Privacy settings and active sessions (issue #49).
  void initPrivacyAndSessions() {
    if (_privacyInit) return;
    _privacyInit = true;
    for (const auto setting : kAllPrivacySettings) {
      const auto level = (setting == PrivacySetting::ShowPhoneNumber
                          || setting == PrivacySetting::ShowStatus
                          || setting == PrivacySetting::AllowPeerToPeerCalls
                          || setting == PrivacySetting::ShowBirthdate)
          ? PrivacyLevel::Contacts
          : PrivacyLevel::Everyone;
      auto exceptions = std::vector<PrivacyException>();
      if (setting == PrivacySetting::ShowStatus) {
        exceptions.push_back(PrivacyException{PrivacyExceptionKind::RestrictUsers, {201, 202}});
      }
      _privacyRules[setting] = {level, std::move(exceptions)};
    }
    _inactiveTtlDays = 180;
    _sessions.push_back(api::make_object<api::session>(
        1, true, false, false, true, true, api::make_object<api::sessionDeviceTypeLinux>(), 1, "Contrail", "0.7.0",
        false, "FLX1s", "Linux", "FuriOS 14", kNow - 86400 * 10, kNow, "192.0.2.10", "Berlin, Germany"));
    _sessions.push_back(api::make_object<api::session>(
        2, false, false, true, false, false, api::make_object<api::sessionDeviceTypeAndroid>(), 2, "Telegram Android",
        "11.4.0", true, "Pixel 9 <test>&1", "Android", "15", kNow - 1800, kNow - 300, "198.51.100.7",
        "Paris & <Lyon>, France"));
    _sessions.push_back(api::make_object<api::session>(
        3, false, false, false, true, true, api::make_object<api::sessionDeviceTypeFirefox>(), 3, "Telegram Web",
        "2.1", true, "Firefox 132", "Linux", "Debian", kNow - 86400 * 4, kNow - 7200, "203.0.113.42",
        "Amsterdam, Netherlands"));
    _sessions.push_back(api::make_object<api::session>(
        4, false, true, false, false, false, api::make_object<api::sessionDeviceTypeChrome>(), 4, "Telegram Web",
        "2.1", true, "Chrome 130", "Windows", "11", kNow - 3600, kNow - 3600, "198.51.100.99",
        "Warsaw, Poland"));
  }
  static api::object_ptr<api::SessionDeviceType> CopyDeviceType(const api::SessionDeviceType *type) {
    switch (type ? type->get_id() : 0) {
      case api::sessionDeviceTypeAndroid::ID: return api::make_object<api::sessionDeviceTypeAndroid>();
      case api::sessionDeviceTypeFirefox::ID: return api::make_object<api::sessionDeviceTypeFirefox>();
      case api::sessionDeviceTypeChrome::ID: return api::make_object<api::sessionDeviceTypeChrome>();
      case api::sessionDeviceTypeLinux::ID: return api::make_object<api::sessionDeviceTypeLinux>();
      default: return api::make_object<api::sessionDeviceTypeUnknown>();
    }
  }
  api::object_ptr<api::sessions> copySessions() {
    auto list = std::vector<api::object_ptr<api::session>>();
    for (const auto &s : _sessions) {
      list.push_back(api::make_object<api::session>(
          s->id_, s->is_current_, s->is_password_pending_, s->is_unconfirmed_, s->can_accept_secret_chats_,
          s->can_accept_calls_, CopyDeviceType(s->device_type_.get()), s->api_id_, s->application_name_,
          s->application_version_, s->is_official_application_, s->device_model_, s->platform_, s->system_version_,
          s->log_in_date_, s->last_active_date_, s->ip_address_, s->location_));
    }
    return api::make_object<api::sessions>(std::move(list), _inactiveTtlDays);
  }
  bool privacyRequest(std::uint64_t id, api::Function &function) {
    initPrivacyAndSessions();
    switch (function.get_id()) {
      case api::getUserPrivacySettingRules::ID: {
        const auto &request = static_cast<const api::getUserPrivacySettingRules &>(function);
        const auto setting = request.setting_ ? PrivacySettingFromId(request.setting_->get_id()) : std::nullopt;
        if (!setting) {
          answer(id, api::make_object<api::error>(400, "PRIVACY_SETTING_INVALID"));
          return true;
        }
        const auto &[level, exceptions] = _privacyRules[*setting];
        answer(id, BuildPrivacyRules(*setting, level, exceptions));
        return true;
      }
      case api::setUserPrivacySettingRules::ID: {
        const auto &request = static_cast<const api::setUserPrivacySettingRules &>(function);
        const auto setting = request.setting_ ? PrivacySettingFromId(request.setting_->get_id()) : std::nullopt;
        if (!setting || !request.rules_) {
          answer(id, api::make_object<api::error>(400, "PRIVACY_RULES_INVALID"));
          return true;
        }
        const auto parsed = ParsePrivacyRules(*request.rules_, *setting);
        _privacyRules[*setting] = {parsed.level, parsed.exceptions};
        answer(id, api::make_object<api::ok>());
        update(api::make_object<api::updateUserPrivacySettingRules>(
            MakePrivacySetting(*setting), BuildPrivacyRules(*setting, parsed.level, parsed.exceptions)));
        return true;
      }
      case api::getActiveSessions::ID:
        answer(id, copySessions());
        return true;
      case api::terminateSession::ID: {
        const auto sessionId = static_cast<const api::terminateSession &>(function).session_id_;
        std::erase_if(_sessions, [&](const auto &s) { return !s->is_current_ && s->id_ == sessionId; });
        answer(id, api::make_object<api::ok>());
        return true;
      }
      case api::terminateAllOtherSessions::ID:
        std::erase_if(_sessions, [](const auto &s) { return !s->is_current_; });
        answer(id, api::make_object<api::ok>());
        return true;
      case api::confirmSession::ID: {
        const auto sessionId = static_cast<const api::confirmSession &>(function).session_id_;
        for (auto &s : _sessions) {
          if (s->id_ == sessionId) s->is_unconfirmed_ = false;
        }
        answer(id, api::make_object<api::ok>());
        return true;
      }
      case api::setInactiveSessionTtl::ID: {
        const auto days = static_cast<const api::setInactiveSessionTtl &>(function).inactive_session_ttl_days_;
        if (days < 1 || days > 366) {
          answer(id, api::make_object<api::error>(400, "SESSION_TTL_INVALID"));
          return true;
        }
        _inactiveTtlDays = days;
        answer(id, api::make_object<api::ok>());
        return true;
      }
      default:
        return false;
    }
  }
  bool _privacyInit = false;
  std::map<PrivacySetting, std::pair<PrivacyLevel, std::vector<PrivacyException>>> _privacyRules;
  std::vector<api::object_ptr<api::session>> _sessions;
  std::int32_t _inactiveTtlDays = 180;

  bool backgroundRequest(std::uint64_t id, api::Function &function) {
    switch (function.get_id()) {
      case api::loadChats::ID:
        // The badge of the tray icon: the friends with unread messages (every fourth), none of them muted.
        if (!_unreadCountSent) {
          _unreadCountSent = true;
          const auto unread = kChatCount / 4;
          update(api::make_object<api::updateUnreadChatCount>(ListObject(false), kChatCount, unread, unread, 0, 0));
        }
        return false;
      case api::getMe::ID: {
        auto me = MakeUser(kSelfId, "Vlad", selfLast());
        me->phone_number_ = "1555000" + std::to_string(1000 + _instance - 1);
        answer(id, std::move(me));
        return true;
      }
      case api::setOption::ID: {
        auto &request = static_cast<api::setOption &>(function);
        if (request.name_ == "notification_group_count_max") {
          const auto value = As<api::optionValueInteger>(request.value_.get());
          _notificationsOn = value && value->value_ > 0;
          // As TDLib: what is still to be seen, once notifications are asked for. Nothing here after a start.
          if (_notificationsOn) {
            update(api::make_object<api::updateActiveNotifications>(std::vector<api::object_ptr<api::notificationGroup>>()));
          }
        }
        return false;
      }
      case api::sendMessage::ID: {
        auto &request = static_cast<api::sendMessage &>(function);
        const auto input = As<api::inputMessageText>(request.input_message_content_.get());
        const auto text = input && input->text_ ? input->text_->text_ : std::string();
        // "/notify" or "/notify2": a message or two come to Friend 5 a second later, with their notifications.
        if (text == "/notify" || text == "/notify2") {
          later(1000, [this, count = text == "/notify2" ? 2 : 1] {
            for (auto i = 0; i != count; ++i) notifyIncoming();
          });
        }
        if (request.chat_id_ == kNotifyChat) {
          const auto reply = As<api::inputMessageReplyToMessage>(request.reply_to_.get());
          g_message("scenario: sent to %lld \"%s\" reply_to=%lld", static_cast<long long>(request.chat_id_),
                    text.c_str(), static_cast<long long>(reply ? reply->message_id_ : 0));
        }
        return false;
      }
      case api::viewMessages::ID: {
        auto &request = static_cast<api::viewMessages &>(function);
        // Read here or anywhere: TDLib takes the chat's notifications away.
        if (request.chat_id_ == kNotifyChat && !_notes.empty()) {
          update(api::make_object<api::updateNotificationGroup>(
              kNotifyGroup, api::make_object<api::notificationGroupTypeMessages>(), kNotifyChat, kNotifyChat, 1, 0,
              std::vector<api::object_ptr<api::notification>>(), std::exchange(_notes, {})));
        }
        return false;
      }
      case api::removeNotificationGroup::ID:
        g_message("scenario: notifications removed");
        _notes.clear();
        answer(id, api::make_object<api::ok>());
        return true;
      case api::setNetworkType::ID:
        g_message("scenario: network %d", static_cast<api::setNetworkType &>(function).type_->get_id());
        answer(id, api::make_object<api::ok>());
        return true;
      case api::getProxies::ID:
        answer(id, addedProxies());
        return true;
      case api::addProxy::ID:
      case api::editProxy::ID: {
        const auto edit = function.get_id() == api::editProxy::ID;
        auto &proxy = edit ? static_cast<api::editProxy &>(function).proxy_ : static_cast<api::addProxy &>(function).proxy_;
        const auto enable = edit ? static_cast<api::editProxy &>(function).enable_ : static_cast<api::addProxy &>(function).enable_;
        auto it = edit ? std::ranges::find(_proxies, static_cast<api::editProxy &>(function).proxy_id_, &Proxy::id)
                       : _proxies.end();
        if (edit && it == _proxies.end()) {
          answer(id, api::make_object<api::error>(400, "PROXY_NOT_FOUND"));
          return true;
        }
        if (!edit) it = _proxies.insert(_proxies.end(), Proxy{.id = ++_proxyIds});
        it->proxy = CopyProxy(*proxy);
        if (enable) useProxy(it->id);
        answer(id, addedProxy(*it));
        return true;
      }
      case api::enableProxy::ID:
        useProxy(static_cast<api::enableProxy &>(function).proxy_id_);
        answer(id, api::make_object<api::ok>());
        return true;
      case api::disableProxy::ID:
        useProxy(0);
        answer(id, api::make_object<api::ok>());
        return true;
      case api::removeProxy::ID:
        std::erase_if(_proxies, [&](const Proxy &proxy) { return proxy.id == static_cast<api::removeProxy &>(function).proxy_id_; });
        answer(id, api::make_object<api::ok>());
        return true;
      case api::pingProxy::ID: {
        // A server named "down..." doesn't answer.
        const auto &proxy = static_cast<api::pingProxy &>(function).proxy_;
        if (proxy && proxy->server_.starts_with("down")) answer(id, api::make_object<api::error>(400, "Connection refused"));
        else answer(id, api::make_object<api::seconds>(0.042));
        return true;
      }
      case api::logOut::ID:
        // As TDLib does: the session ends and its data goes; the program starts a new client.
        answer(id, api::make_object<api::ok>());
        authorization(api::make_object<api::authorizationStateLoggingOut>());
        later(300, [this] { authorization(api::make_object<api::authorizationStateClosed>()); });
        return true;
      default:
        return false;
    }
  }

  // A message from Friend 5, and its notification when the program asked for them.
  void notifyIncoming() {
    const auto chat = kNotifyChat;
    const auto index = MessagesInChat() + 2000 + (++_notified);
    const auto text = "Are you coming tonight? " + std::to_string(_notified);
    _orders[chat].first = std::int64_t(3000 + _notified) << 32;
    auto positions = std::vector<api::object_ptr<api::chatPosition>>();
    positions.push_back(api::make_object<api::chatPosition>(ListObject(false), _orders[chat].first, false, nullptr));
    update(api::make_object<api::updateNewMessage>(MakeMessage(chat, index * kIdStep, chat, kNow, text)));
    update(api::make_object<api::updateChatLastMessage>(chat, MakeMessage(chat, index * kIdStep, chat, kNow, text),
                                                        std::move(positions)));
    update(api::make_object<api::updateChatReadInbox>(chat, (MessagesInChat() - 1) * kIdStep, int(_notes.size()) + 1));
    if (!_notificationsOn) return;
    const auto notification = 100 + _notified;
    auto added = std::vector<api::object_ptr<api::notification>>();
    added.push_back(api::make_object<api::notification>(
        notification, kNow, false,
        api::make_object<api::notificationTypeNewMessage>(MakeMessage(chat, index * kIdStep, chat, kNow, text), true)));
    _notes.push_back(notification);
    update(api::make_object<api::updateNotificationGroup>(
        kNotifyGroup, api::make_object<api::notificationGroupTypeMessages>(), chat, chat, 1, int(_notes.size()),
        std::move(added), std::vector<std::int32_t>()));
  }

  struct Proxy {
    std::int32_t id = 0;
    api::object_ptr<api::proxy> proxy;
    bool enabled = false;
    std::int32_t lastUsed = 0;
  };
  static api::object_ptr<api::proxy> CopyProxy(const api::proxy &proxy) {
    auto type = api::object_ptr<api::ProxyType>();
    if (const auto socks = As<api::proxyTypeSocks5>(proxy.type_.get())) {
      type = api::make_object<api::proxyTypeSocks5>(socks->username_, socks->password_);
    } else if (const auto http = As<api::proxyTypeHttp>(proxy.type_.get())) {
      type = api::make_object<api::proxyTypeHttp>(http->username_, http->password_, http->http_only_);
    } else if (const auto mtproto = As<api::proxyTypeMtproto>(proxy.type_.get())) {
      type = api::make_object<api::proxyTypeMtproto>(mtproto->secret_);
    }
    return api::make_object<api::proxy>(proxy.server_, proxy.port_, std::move(type));
  }
  api::object_ptr<api::addedProxy> addedProxy(const Proxy &proxy) {
    return api::make_object<api::addedProxy>(proxy.id, proxy.lastUsed, proxy.enabled, std::string(),
                                             CopyProxy(*proxy.proxy));
  }
  api::object_ptr<api::addedProxies> addedProxies() {
    auto result = api::make_object<api::addedProxies>();
    for (const auto &proxy : _proxies) result->proxies_.push_back(addedProxy(proxy));
    return result;
  }
  // As TDLib does when the way to the servers changes: connecting for a moment, then connected.
  void useProxy(std::int32_t id) {
    for (auto &proxy : _proxies) {
      proxy.enabled = proxy.id == id;
      if (proxy.enabled) proxy.lastUsed = kNow;
    }
    update(api::make_object<api::updateConnectionState>(
        id ? api::object_ptr<api::ConnectionState>(api::make_object<api::connectionStateConnectingToProxy>())
           : api::object_ptr<api::ConnectionState>(api::make_object<api::connectionStateConnecting>())));
    later(1500, [this] {
      update(api::make_object<api::updateConnectionState>(api::make_object<api::connectionStateReady>()));
    });
  }
  // tg://socks?server=S&port=P, as TDLib reads it.
  ObjectPtr proxyLink(const std::string &link) {
    const auto value = [&](const std::string &key) {
      const auto at = link.find(key + "=");
      if (at == std::string::npos) return std::string();
      const auto from = at + key.size() + 1;
      return link.substr(from, link.find('&', from) - from);
    };
    return api::make_object<api::internalLinkTypeProxy>(api::make_object<api::proxy>(
        value("server"), std::atoi(value("port").c_str()), api::make_object<api::proxyTypeSocks5>("", "")));
  }
  std::vector<Proxy> _proxies;
  std::int32_t _proxyIds = 0;

  static constexpr auto kNotifyChat = std::int64_t(5);
  static constexpr auto kNotifyGroup = std::int32_t(1);
  bool _unreadCountSent = false;
  bool _notificationsOn = false;
  int _notified = 0;
  std::vector<std::int32_t> _notes;  // The notifications of Friend 5 not read yet.
  // Section calls: TDLib signaling; the UI uses MakeScenarioMedia for sound and pictures.
  void callUpdate(api::object_ptr<api::CallState> state) {
    auto call = api::make_object<api::call>();
    call->id_ = _callId;
    call->user_id_ = _callUser;
    call->is_outgoing_ = _callOutgoing;
    call->is_video_ = _callVideo;
    call->state_ = std::move(state);
    update(api::make_object<api::updateCall>(std::move(call)));
  }
  void callReady() {
    callUpdate(api::make_object<api::callStateExchangingKeys>());
    const auto id = _callId;
    later(150, [this, id] {
      if (_callId != id || !_callActive) return;
      auto ready = api::make_object<api::callStateReady>();
      ready->protocol_ = api::make_object<api::callProtocol>(true, true, 65, 92, std::vector<std::string>{"13.0.0"});
      ready->encryption_key_ = std::string(256, 's');
      ready->emojis_ = {"😀", "🍀", "🚀", "🐾"};
      ready->allow_p2p_ = true;
      // Signaling before Ready exercises the backend's early queue.
      update(api::make_object<api::updateNewCallSignalingData>(_callId, "scenario-early"));
      callUpdate(std::move(ready));
    });
  }
  void callEnd(bool busy = false, bool rating = false) {
    _callActive = false;
    api::object_ptr<api::CallDiscardReason> reason = busy
        ? api::object_ptr<api::CallDiscardReason>(api::make_object<api::callDiscardReasonDeclined>())
        : api::object_ptr<api::CallDiscardReason>(api::make_object<api::callDiscardReasonHungUp>());
    callUpdate(api::make_object<api::callStateDiscarded>(std::move(reason), rating, false, false));
  }
  bool callRequest(std::uint64_t id, api::Function &function) {
    switch (function.get_id()) {
      // The proxies a call goes through are the background section's (backgroundRequest).
      case api::createCall::ID: {
        const auto &request = static_cast<const api::createCall &>(function);
        ++_callId; _callUser = request.user_id_; _callVideo = request.is_video_;
        _callOutgoing = true; _callActive = true;
        callUpdate(api::make_object<api::callStatePending>(true, false));
        answer(id, api::make_object<api::callId>(_callId));
        const auto call = _callId;
        later(100, [this, call] {
          if (_callId != call || !_callActive) return;
          callUpdate(api::make_object<api::callStatePending>(true, true));
        });
        later(500, [this, call] { if (_callId == call && _callActive) callReady(); });
        return true;
      }
      case api::acceptCall::ID:
        answer(id, api::make_object<api::ok>());
        callReady();
        return true;
      case api::discardCall::ID:
        answer(id, api::make_object<api::ok>());
        callEnd();
        return true;
      case api::sendCallSignalingData::ID:
      case api::sendCallRating::ID:
      case api::sendCallDebugInformation::ID:
        answer(id, api::make_object<api::ok>());
        return true;
      case api::getOption::ID: {
        const auto &option = static_cast<const api::getOption &>(function).name_;
        if (!option.starts_with("contrail_call_")) return false;
        const auto command = option.substr(14);
        answer(id, api::make_object<api::optionValueEmpty>());
        if (command == "incoming" || command == "incoming-video") {
          ++_callId; _callUser = 2; _callOutgoing = false;
          _callVideo = command == "incoming-video"; _callActive = true;
          callUpdate(api::make_object<api::callStatePending>(true, true));
        } else if (command == "privacy") {
          _callActive = false;
          callUpdate(api::make_object<api::callStateError>(api::make_object<api::error>(400, "USER_PRIVACY_RESTRICTED")));
        } else if (command == "end" || command == "busy" || command == "rated") {
          callEnd(command == "busy", command == "rated");
        } else update(api::make_object<api::updateNewCallSignalingData>(_callId, command));
        return true;
      }
      default: return false;
    }
  }
  int _callId = 100;
  std::int64_t _callUser = 0;
  bool _callOutgoing = false;
  bool _callVideo = false;
  bool _callActive = false;

  const int _instance;
  std::int32_t _authorizationState = 0;
  const bool _fullList;
  bool _freshBotUnblocked = false;
  Sink _sink;
  guint _source = 0;
  guint _ticker = 0;
  std::map<std::int64_t, int> _sentExtra;
  std::map<std::int64_t, std::pair<std::int64_t, bool>> _orders;  // Chat: its order when not pinned, and whether archived.
  int _loaded = 0;
  int _pins = 0;
  int _ticks = 0;
  bool _archiveLoaded = false;
  bool _publicAdded = false;
  std::vector<Topic> _topics;
  std::map<std::int64_t, std::string> _sentTexts;  // What was written in the topics, by message id.
  std::map<std::pair<std::int64_t, std::int64_t>, Entry> _entries;  // By chat and message id.
  std::map<std::int64_t, std::set<std::int64_t>> _pinned = {
      {1, {30 * kIdStep, kPinnedPhoto * kIdStep, 100 * kIdStep}},
      {2, {50 * kIdStep}},
      {kForumId, {(10 * 10 + 3) * kIdStep}},
      {kWidgetBotId, {kWidgetBotRich * kIdStep}},
  };
  bool _selfAdded = false;
  std::map<std::pair<std::int64_t, std::int64_t>, Reactions> _reactions;  // By chat and message id, once asked.
  bool _reactionRead = false;  // Friend 2's newest message was seen.
  bool _farReactionRead = false;  // Friend 6's message with the reaction far up was seen.
  std::set<int> _farMentionsRead;  // Indexes of Friend 6's mentions seen.
  bool _customDownloaded = false;
  struct Download {
    std::int64_t downloaded = 0;
    bool active = false;
  };
  std::map<std::int32_t, Download> _downloads;  // The showcase's files asked for.
  guint _downloadTicker = 0;
  std::map<std::pair<std::int64_t, std::int64_t>, Failure> _failed;  // Not sent, by chat and message id.
  int _failures = 0;
  std::set<Later *> _later;
  guint _burst = 0;
  unsigned _burstSeed = 1;
  int _burstUpdates = 0;
  std::vector<Place> _places;  // The "Places" group's messages, the sent ones too.
  std::int64_t _placesSlowModeUntil = 0;  // g_get_monotonic_time(): when this account may send there again.
  int _mapFiles = 0;
  // Section media-view.
  struct MediaDownload {
    std::map<std::int64_t, std::int64_t> have;  // Downloaded parts, start to end.
    std::int64_t offset = 0;
    bool active = false;
  };
  std::map<std::int32_t, MediaDownload> _mediaDownloads;
  std::map<std::int32_t, std::string> _sentVoices;  // The voice messages recorded here, by their file ids.
  // Section media-send.
  std::map<std::int32_t, SentFile> _sentFiles;
  std::deque<Upload> _uploads;    // In the order they were sent: the first one is uploaded.
  std::vector<Upload> _uploaded;  // Of albums whose other files are still being uploaded.
  std::int64_t _albums = 0;
  guint _uploadTicker = 0;
  guint _mediaTicker = 0;
};

}  // namespace

std::unique_ptr<Transport> MakeScenarioTransport() {
  static auto instances = 0;
  return std::make_unique<ScenarioTransport>(++instances);
}

void SetScenarioLinkDelay(unsigned milliseconds) {
  LinkDelayMs = milliseconds;
}

}  // namespace Contrail::Td
