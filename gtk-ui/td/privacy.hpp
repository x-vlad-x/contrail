// Pure TDLib model and rule helpers for user privacy settings and active sessions.
#pragma once

#include "td/client.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Contrail::Td {

// --- Privacy settings -----------------------------------------------------------------------------------

enum class PrivacySetting {
  ShowPhoneNumber,
  AllowFindingByPhoneNumber,
  ShowStatus,
  ShowProfilePhoto,
  ShowBio,
  ShowBirthdate,
  ShowLinkInForwardedMessages,
  AllowCalls,
  AllowPeerToPeerCalls,
  AllowChatInvites,
};

inline constexpr std::array<PrivacySetting, 10> kAllPrivacySettings = {
    PrivacySetting::ShowPhoneNumber,
    PrivacySetting::AllowFindingByPhoneNumber,
    PrivacySetting::ShowStatus,
    PrivacySetting::ShowProfilePhoto,
    PrivacySetting::ShowBio,
    PrivacySetting::ShowBirthdate,
    PrivacySetting::ShowLinkInForwardedMessages,
    PrivacySetting::AllowCalls,
    PrivacySetting::AllowPeerToPeerCalls,
    PrivacySetting::AllowChatInvites,
};

enum class PrivacyLevel {
  Everyone,
  Contacts,
  Nobody,
};

enum class PrivacyExceptionKind {
  AllowUsers,
  AllowChatMembers,
  RestrictUsers,
  RestrictChatMembers,
  AllowPremiumUsers,
  AllowBots,
  RestrictBots,
  RestrictContacts,
};

struct PrivacyException {
  PrivacyExceptionKind kind = PrivacyExceptionKind::AllowUsers;
  std::vector<std::int64_t> ids;

  bool operator==(const PrivacyException &) const = default;
};

struct PrivacyRuleState {
  bool loaded = false;
  bool saving = false;
  PrivacyLevel level = PrivacyLevel::Everyone;
  std::vector<PrivacyException> exceptions;

  [[nodiscard]] int exceptionCount() const;
};

[[nodiscard]] api::object_ptr<api::UserPrivacySetting> MakePrivacySetting(PrivacySetting setting);
[[nodiscard]] std::optional<PrivacySetting> PrivacySettingFromId(std::int32_t id);
[[nodiscard]] const char *PrivacySettingKey(PrivacySetting setting);
[[nodiscard]] std::optional<PrivacySetting> PrivacySettingFromKey(std::string_view key);
[[nodiscard]] const char *PrivacyLevelKey(PrivacyLevel level);
[[nodiscard]] std::optional<PrivacyLevel> PrivacyLevelFromKey(std::string_view key);
[[nodiscard]] bool PrivacySettingAllowsNobody(PrivacySetting setting);

[[nodiscard]] PrivacyRuleState ParsePrivacyRules(const api::userPrivacySettingRules &rules, PrivacySetting setting);
[[nodiscard]] std::vector<PrivacyException> FilterPrivacyExceptions(PrivacySetting setting, PrivacyLevel level,
                                                                    const std::vector<PrivacyException> &exceptions);
[[nodiscard]] api::object_ptr<api::userPrivacySettingRules> BuildPrivacyRules(
    PrivacySetting setting, PrivacyLevel level, const std::vector<PrivacyException> &exceptions);

class PrivacyModel final {
 public:
  explicit PrivacyModel(Client &client);

  void setChanged(std::function<void()> onChanged);
  void load();
  void setLevel(PrivacySetting setting, PrivacyLevel level);
  [[nodiscard]] const PrivacyRuleState &state(PrivacySetting setting) const;

 private:
  void notifyChanged();
  void applyRemoteRules(PrivacySetting setting, const api::userPrivacySettingRules &rules);

  Client &_client;
  Lifetime _lifetime;
  std::function<void()> _changed;
  std::array<PrivacyRuleState, kAllPrivacySettings.size()> _states{};
  std::array<std::uint64_t, kAllPrivacySettings.size()> _generations{};
  bool _loadReportedError = false;
};

// --- Active sessions ------------------------------------------------------------------------------------

struct SessionInfo {
  std::int64_t id = 0;
  bool isCurrent = false;
  bool isPasswordPending = false;
  bool isUnconfirmed = false;
  bool canAcceptSecretChats = false;
  bool canAcceptCalls = false;
  std::int32_t deviceTypeId = 0;
  std::string applicationName;
  std::string applicationVersion;
  bool isOfficialApplication = false;
  std::string deviceModel;
  std::string platform;
  std::string systemVersion;
  std::int32_t logInDate = 0;
  std::int32_t lastActiveDate = 0;
  std::string ipAddress;
  std::string location;

  bool operator==(const SessionInfo &) const = default;
};

struct SessionsSnapshot {
  bool loaded = false;
  bool busy = false;
  std::optional<SessionInfo> current;
  std::vector<SessionInfo> incomplete;
  std::vector<SessionInfo> others;
  std::int32_t inactiveTtlDays = 0;
};

[[nodiscard]] SessionsSnapshot ParseSessions(const api::sessions &sessions);
[[nodiscard]] std::string SessionTitle(const SessionInfo &session);
[[nodiscard]] std::string SessionAppText(const SessionInfo &session);
[[nodiscard]] std::string SessionSystemText(const SessionInfo &session);
[[nodiscard]] std::string SessionSubtitle(const SessionInfo &session);
[[nodiscard]] const char *SessionDeviceIcon(std::int32_t deviceTypeId);
[[nodiscard]] std::vector<std::int32_t> StandardInactiveTtlOptions(std::int32_t currentDays);
[[nodiscard]] std::string FormatInactiveSessionTtl(std::int32_t days);

class SessionsModel final {
 public:
  explicit SessionsModel(Client &client);

  void setChanged(std::function<void()> onChanged);
  void load();
  void terminateSession(std::int64_t id);
  void terminateAllOtherSessions();
  void confirmSession(std::int64_t id);
  void setInactiveTtl(std::int32_t days);
  [[nodiscard]] const SessionsSnapshot &snapshot() const { return _snapshot; }

 private:
  void notifyChanged();

  Client &_client;
  Lifetime _lifetime;
  std::function<void()> _changed;
  SessionsSnapshot _snapshot;
  std::uint64_t _loadGeneration = 0;
  std::uint64_t _ttlGeneration = 0;
};

}  // namespace Contrail::Td
