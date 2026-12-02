// What the interface knows about the account, kept up to date from TDLib's updates. One source of truth: views read
// it and subscribe to changes, they don't keep copies. Only the fields the interface shows are kept, not TDLib's
// objects: chats and users stay cheap on an account with thousands of them. Messages are not here: only an open chat
// holds them, near the screen, and TDLib's database has the rest.
#pragma once

#include "td/client.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace Contrail::Td {

using ChatId = std::int64_t;
using UserId = std::int64_t;
using FileId = std::int32_t;

enum class ChatKind { Private, Group, Channel, Secret };
enum class ListKind { Main, Archive };

struct Position {
  std::int64_t order = 0;  // 0: not in this list.
  bool pinned = false;
};

struct Chat {
  ChatId id = 0;
  ChatKind kind = ChatKind::Private;
  std::int64_t peerId = 0;  // The user of a private chat, the group of a group or channel.
  std::string title;
  FileId photo = 0;         // Small picture.
  int accentColor = 0;
  Position main;
  Position archive;
  std::string preview;      // The last message as a line of text.
  std::int32_t lastDate = 0;
  std::int64_t lastMessageId = 0;
  bool lastOutgoing = false;
  bool lastSending = false;
  bool lastFailed = false;
  bool lastService = false;  // "Anna joined": no sender and no ticks in the list.
  UserId lastSenderUser = 0;
  ChatId lastSenderChat = 0;
  int unread = 0;
  int unreadMentions = 0;
  int unreadReactions = 0;
  bool markedUnread = false;
  bool muted = false;
  bool defaultMute = false;  // `muted` follows the setting for all chats of this kind.
  std::int64_t readInbox = 0;
  std::int64_t readOutbox = 0;
  std::string draft;
  std::int64_t draftReplyTo = 0;
  bool canSendBasic = true;  // The chat's permissions for everybody; a group's own status can narrow this.
  bool canPinAll = false;    // The members may pin messages (the chat's permissions for everybody).
  bool canSendFilesAll = true;  // The members may send photos, videos, files or voice (the chat's permissions).
  bool forum = false;        // A supergroup with topics: its messages are read and written in them.
  bool supergroup = false;
  // The message whose reply keyboard the chat shows (a bot's), 0 for none: the keyboard itself is fetched with it.
  std::int64_t replyMarkupMessage = 0;
};

// A command a bot offers: "help" with what it does.
struct BotCommand {
  std::string command;  // Without the slash.
  std::string description;
};

// The commands of a bot that is in a group, from the group's full info.
struct GroupBot {
  UserId bot = 0;
  std::vector<BotCommand> commands;
};

// What a bot's chat shows of its info (userFullInfo.bot_info), kept for the bots whose chats were opened.
struct BotInfo {
  std::vector<BotCommand> commands;
  // Telegram's menu button next to the field: the commands by default, or a web app with its own label and url.
  std::string menuText;
  std::string menuUrl;
  std::string description;  // What the bot says about itself in its empty chat.
  bool blocked = false;     // This account blocked it: Restart in the place of Start.
};

// This account in a group or a channel.
struct Group {
  int members = 0;
  bool member = true;
  bool canPost = true;   // In a channel: only some admins. In a group: unless restricted.
  bool forum = false;
  bool manageTopics = false;  // May write in closed topics.
  // Pins messages by its own rights (an admin, the owner, restricted), or as every member may (Chat::canPinAll).
  bool canPin = false;
  bool pinAsMembers = true;
  // Admins and the owner send files and skip slow mode whatever the members may; a restricted member by its own.
  bool admin = false;
  bool canSendFiles = true;
  bool filesAsMembers = true;
  // Slow mode (a supergroup's full info): the seconds between messages, and when this account may send again.
  int slowModeDelay = 0;
  std::int64_t slowModeUntil = 0;  // g_get_monotonic_time() microseconds.
  std::vector<GroupBot> bots;      // The bots with commands here (the full info).
};

// A topic of a group with topics. What its row shows is kept as a chat's is (the name in `row.title`; `row.muted`
// follows the group's when `row.defaultMute`), so the list draws it with the same functions.
struct Topic {
  std::int32_t id = 0;
  Chat row;
  std::int64_t order = 0;
  bool pinned = false;
  bool general = false;
  bool closed = false;
};

// Somebody is typing or sending something in a chat. `kind` is the ID of the api::ChatAction.
struct ChatAction {
  UserId user = 0;
  std::int32_t kind = 0;
};

struct User {
  UserId id = 0;
  std::string firstName;
  std::string lastName;
  std::string username;
  FileId photo = 0;
  int accentColor = 0;
  bool bot = false;
  bool deleted = false;
  bool premium = false;
  // Status: online until this time; lastSeen: when, or -1 recently, -2 this week, -3 this month, 0 long ago.
  std::int32_t onlineUntil = 0;
  std::int32_t lastSeen = 0;
};

struct File {
  FileId id = 0;
  std::int64_t size = 0;
  std::int64_t downloaded = 0;
  std::string path;   // Set when the download is complete.
  bool downloading = false;
  bool complete = false;
  // For a player reading a file while it downloads: where TDLib keeps its parts (set before it is complete), and
  // the part downloaded without a gap from where the download started (local.download_offset).
  std::string partialPath;
  std::int64_t prefixOffset = 0;
  std::int64_t prefix = 0;
  // A file this account sends: how much of it is on the server.
  std::int64_t uploaded = 0;
  bool uploading = false;
};

class Store final {
 public:
  using ChatHandler = std::function<void(ChatId id)>;
  using ListHandler = std::function<void(ListKind list)>;
  using UserHandler = std::function<void(UserId id)>;
  using FileHandler = std::function<void(const File &file)>;
  // `topic` 0: the order of the topics changed, or more of them came.
  using TopicHandler = std::function<void(ChatId chat, std::int32_t topic)>;
  // The text of a last message, from message_text.cpp; a test can replace it.
  using Preview = std::function<std::string(const api::message &message)>;

  Store(Client &client, Preview preview);

  [[nodiscard]] Client &client() { return _client; }
  [[nodiscard]] const Chat *chat(ChatId id) const;
  [[nodiscard]] const User *user(UserId id) const;
  [[nodiscard]] const File *file(FileId id) const;
  // Null until TDLib tells about it, and for a private chat.
  [[nodiscard]] const Group *group(const Chat &chat) const;
  // Whether a text can be sent here at all: "join" or "mute" go in the place of the field otherwise.
  [[nodiscard]] bool canWrite(const Chat &chat) const;
  // Photos, videos, files and voice messages, as 0.3.1's Data::CanSendAnyOf(FilesSendRestrictions()).
  [[nodiscard]] bool canSendFiles(const Chat &chat) const;
  // Slow mode of a supergroup for this account: the seconds left until the next message (0 when it may send now),
  // and whether it holds at all (then only one message goes at a time).
  [[nodiscard]] int slowModeLeft(const Chat &chat) const;
  [[nodiscard]] bool slowModeApplies(const Chat &chat) const;
  // A group's full info, from its update or an answer to getSupergroupFullInfo / getBasicGroupFullInfo. The chat's
  // handlers are told: the slow mode and the bots' commands come with it.
  void setSupergroupFullInfo(std::int64_t supergroup, const api::supergroupFullInfo &info);
  void setBasicGroupFullInfo(std::int64_t group, const api::basicGroupFullInfo &info);
  // A bot's info: null until it came. loadBotInfo() asks for it once; updateUserFullInfo keeps it, and the user's
  // handlers are told as of a change to the user.
  [[nodiscard]] const BotInfo *botInfo(UserId bot) const;
  void loadBotInfo(UserId bot);
  // Whether this account may pin and unpin messages in the chat: otherwise it can only hide the pinned bar.
  [[nodiscard]] bool canPin(const Chat &chat) const;
  [[nodiscard]] UserId selfId() const { return _selfId; }
  [[nodiscard]] ChatId repliesChatId() const { return _repliesChatId; }
  // How long a caption may be (TDLib's message_caption_length_max, larger with Premium).
  [[nodiscard]] int captionLimit() const { return _captionLimit; }
  // The public name of a user's chat or a supergroup, without the "@". Empty when there is none.
  [[nodiscard]] std::string username(const Chat &chat) const;
  // Null while nobody does anything in the chat.
  [[nodiscard]] const std::vector<ChatAction> *actions(ChatId id) const;
  // In Telegram's order: pinned first, then newest first.
  [[nodiscard]] const std::vector<ChatId> &list(ListKind kind);
  [[nodiscard]] bool listComplete(ListKind kind) const { return _lists[int(kind)].complete; }
  [[nodiscard]] int unreadChats(ListKind kind) const { return _lists[int(kind)].unreadChats; }
  [[nodiscard]] const api::ConnectionState *connection() const { return _connection.get(); }
  // The reaction a double tap sets (Telegram's "quick" one); null until TDLib tells.
  [[nodiscard]] const api::ReactionType *defaultReaction() const { return _defaultReaction.get(); }

  // Asks for the next chats of a list. Quietly does nothing while a request runs or when the list is complete.
  void loadMore(ListKind kind, int limit = 50);
  using Failed = std::function<void(api::error &)>;
  // Asks for a file; progress comes through onFile. Priority 1 to 32, higher goes first.
  void download(FileId id, int priority = 1, Failed failed = nullptr);
  // A file is being downloaded or uploaded.
  [[nodiscard]] bool transferring() const;
  // Downloads from `offset` on (TDLib then moves its download there): what a player needs next.
  void downloadFrom(FileId id, int priority, std::int64_t offset);
  void cancelDownload(FileId id);
  // `failed` as in Client::request: without it the error goes to the client's handler.
  void setMuted(ChatId id, bool muted, Failed failed = nullptr);
  // Reads everything in the chat, closed or open, and takes away the "unread" mark.
  void markRead(ChatId id, Failed failed = nullptr);
  void cacheDraft(ChatId id, std::int32_t topic, const std::string &text, std::int64_t reply);

  void onChat(ChatHandler handler, const Lifetime &lifetime);
  void onList(ListHandler handler, const Lifetime &lifetime);
  void onUser(UserHandler handler, const Lifetime &lifetime);
  void onFile(FileHandler handler, const Lifetime &lifetime);
  void onConnection(std::function<void()> handler, const Lifetime &lifetime);

  // Topics are kept only for the groups somebody holds (the list of topics, an open topic): a group can have
  // thousands of them. They are forgotten when the last holder lets go.
  [[nodiscard]] std::shared_ptr<void> holdTopics(ChatId chat);
  [[nodiscard]] const Topic *topic(ChatId chat, std::int32_t id) const;
  // Pinned first, then by Telegram's order. Empty for a group not held.
  [[nodiscard]] const std::vector<std::int32_t> &topics(ChatId chat);
  [[nodiscard]] bool topicsLoaded(ChatId chat) const;  // The first page came.
  [[nodiscard]] bool topicsComplete(ChatId chat) const;
  void loadTopics(ChatId chat);
  // Asks TDLib for the topic again: its updates don't tell the unread count or the order. `done` comes after the
  // answer or the error, unless the group was let go.
  void refreshTopic(ChatId chat, std::int32_t id, std::function<void()> done = nullptr);
  void setTopicMuted(ChatId chat, std::int32_t id, bool muted, Failed failed = nullptr);
  void markTopicRead(ChatId chat, std::int32_t id, Failed failed = nullptr);
  void onTopic(TopicHandler handler, const Lifetime &lifetime);

 private:
  struct ListState {
    std::vector<ChatId> ids;
    bool dirty = false;
    bool loading = false;
    bool complete = false;
    int unreadChats = 0;
  };
  struct Forum {
    std::weak_ptr<void> holder;
    std::unordered_map<std::int32_t, Topic> topics;
    std::vector<std::int32_t> order;
    // Topics asked for again, with what waits for the answer. Asked once more when changed in the meantime.
    std::unordered_map<std::int32_t, std::vector<std::function<void()>>> asked;
    std::set<std::int32_t> askAgain;
    std::int32_t nextDate = 0;
    std::int64_t nextMessage = 0;
    std::int32_t nextTopic = 0;
    bool dirty = false;
    bool loading = false;
    bool loaded = false;
    bool complete = false;
  };
  template <typename Handler>
  struct Subscriber {
    Handler handler;
    std::weak_ptr<void> token;
  };

  void updated(api::Update &update);
  void addChat(api::chat &chat);
  void addUser(api::user &user);
  void setPositions(Chat &chat, std::vector<api::object_ptr<api::chatPosition>> &positions);
  void setPosition(Chat &chat, api::chatPosition &position);
  void groupChanged(std::int64_t peerId, bool supergroup);
  void setLastMessage(Chat &chat, const api::message *message);
  void setNotificationSettings(Chat &chat, const api::chatNotificationSettings &settings);
  void setScopeMuted(int scope, bool muted);
  void setAction(api::updateChatAction &update);
  void setBotInfo(UserId bot, const api::userFullInfo &info);
  void addFile(const api::file &file);
  void chatChanged(ChatId id);
  void listChanged(ListKind kind);
  void topicsUpdated(api::Update &update);
  void setTopic(Forum &forum, api::forumTopic &source);
  void setTopicInfo(Topic &topic, const api::forumTopicInfo &info);
  void setTopicSettings(Topic &topic, const Chat &chat, const api::chatNotificationSettings &settings);
  void topicMessage(ChatId chat, const api::message &message);
  void topicChanged(ChatId chat, std::int32_t id);
  void dropForum(ChatId chat);
  [[nodiscard]] Forum *forum(ChatId chat);
  template <typename Handler, typename... Arguments>
  void notify(std::vector<Subscriber<Handler>> &subscribers, const Arguments &...arguments);

  Client &_client;
  Preview _preview;
  Lifetime _lifetime;
  std::unordered_map<ChatId, Chat> _chats;
  std::unordered_map<UserId, User> _users;
  std::unordered_map<FileId, File> _files;
  std::unordered_map<std::int64_t, Group> _basicGroups;
  std::unordered_map<std::int64_t, Group> _supergroups;
  std::unordered_map<UserId, BotInfo> _bots;
  std::set<UserId> _botsAsked;
  ListState _lists[2];
  std::unordered_map<std::int64_t, std::string> _groupUsernames;  // Only the supergroups that have one.
  std::unordered_map<ChatId, std::vector<ChatAction>> _actions;
  bool _scopeMuted[3] = {};  // Private chats, groups, channels.
  UserId _selfId = 0;
  ChatId _repliesChatId = 0;
  int _captionLimit = 1024;
  api::object_ptr<api::ConnectionState> _connection;
  api::object_ptr<api::ReactionType> _defaultReaction;
  std::vector<Subscriber<ChatHandler>> _chatHandlers;
  std::vector<Subscriber<ListHandler>> _listHandlers;
  std::vector<Subscriber<UserHandler>> _userHandlers;
  std::vector<Subscriber<FileHandler>> _fileHandlers;
  std::vector<Subscriber<std::function<void()>>> _connectionHandlers;
  std::vector<Subscriber<TopicHandler>> _topicHandlers;
  std::unordered_map<ChatId, Forum> _forums;
};

// The topic of a message in a group with topics, 0 for any other.
[[nodiscard]] std::int32_t MessageTopic(const api::message &message);

// "Name Surname" of a user, the title of a deleted account's stand-in when there is none.
[[nodiscard]] std::string DisplayName(const User &user);

}  // namespace Contrail::Td
