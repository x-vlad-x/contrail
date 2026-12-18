#include "td/privacy.hpp"

#include "td/dates.hpp"
#include "td/strings.hpp"

#include <algorithm>

namespace Contrail::Td {
namespace {

[[nodiscard]] std::size_t SettingIndex(PrivacySetting setting) {
  return static_cast<std::size_t>(setting);
}

[[nodiscard]] PrivacyLevel ClampLevel(PrivacySetting setting, PrivacyLevel level) {
  if (!PrivacySettingAllowsNobody(setting) && level == PrivacyLevel::Nobody) {
    return PrivacyLevel::Contacts;
  }
  return level;
}

[[nodiscard]] bool KeepExceptionForLevel(PrivacyLevel level, PrivacyExceptionKind kind) {
  const auto isAllow = kind == PrivacyExceptionKind::AllowUsers || kind == PrivacyExceptionKind::AllowChatMembers
      || kind == PrivacyExceptionKind::AllowPremiumUsers || kind == PrivacyExceptionKind::AllowBots;
  const auto isRestrict = kind == PrivacyExceptionKind::RestrictUsers
      || kind == PrivacyExceptionKind::RestrictChatMembers || kind == PrivacyExceptionKind::RestrictBots
      || kind == PrivacyExceptionKind::RestrictContacts;
  switch (level) {
    case PrivacyLevel::Everyone:
      return isRestrict;
    case PrivacyLevel::Contacts:
      return isAllow || (isRestrict && kind != PrivacyExceptionKind::RestrictContacts);
    case PrivacyLevel::Nobody:
      return isAllow;
  }
  return false;
}

[[nodiscard]] std::string JoinNonEmpty(std::initializer_list<std::string_view> parts, std::string_view separator) {
  auto result = std::string();
  for (const auto part : parts) {
    if (part.empty()) continue;
    if (!result.empty()) result += separator;
    result += part;
  }
  return result;
}

[[nodiscard]] SessionInfo CopySession(const api::session &session) {
  return SessionInfo{
      .id = session.id_,
      .isCurrent = session.is_current_,
      .isPasswordPending = session.is_password_pending_,
      .isUnconfirmed = session.is_unconfirmed_,
      .canAcceptSecretChats = session.can_accept_secret_chats_,
      .canAcceptCalls = session.can_accept_calls_,
      .deviceTypeId = session.device_type_ ? session.device_type_->get_id() : 0,
      .applicationName = session.application_name_,
      .applicationVersion = session.application_version_,
      .isOfficialApplication = session.is_official_application_,
      .deviceModel = session.device_model_,
      .platform = session.platform_,
      .systemVersion = session.system_version_,
      .logInDate = session.log_in_date_,
      .lastActiveDate = session.last_active_date_,
      .ipAddress = session.ip_address_,
      .location = session.location_,
  };
}

}  // namespace

// --- Privacy settings -----------------------------------------------------------------------------------

int PrivacyRuleState::exceptionCount() const {
  auto count = 0;
  for (const auto &exception : exceptions) {
    switch (exception.kind) {
      case PrivacyExceptionKind::AllowUsers:
      case PrivacyExceptionKind::AllowChatMembers:
      case PrivacyExceptionKind::RestrictUsers:
      case PrivacyExceptionKind::RestrictChatMembers:
        count += static_cast<int>(exception.ids.size());
        break;
      case PrivacyExceptionKind::AllowPremiumUsers:
      case PrivacyExceptionKind::AllowBots:
      case PrivacyExceptionKind::RestrictBots:
      case PrivacyExceptionKind::RestrictContacts:
        count += 1;
        break;
    }
  }
  return count;
}

api::object_ptr<api::UserPrivacySetting> MakePrivacySetting(PrivacySetting setting) {
  switch (setting) {
    case PrivacySetting::ShowPhoneNumber:
      return api::make_object<api::userPrivacySettingShowPhoneNumber>();
    case PrivacySetting::AllowFindingByPhoneNumber:
      return api::make_object<api::userPrivacySettingAllowFindingByPhoneNumber>();
    case PrivacySetting::ShowStatus:
      return api::make_object<api::userPrivacySettingShowStatus>();
    case PrivacySetting::ShowProfilePhoto:
      return api::make_object<api::userPrivacySettingShowProfilePhoto>();
    case PrivacySetting::ShowBio:
      return api::make_object<api::userPrivacySettingShowBio>();
    case PrivacySetting::ShowBirthdate:
      return api::make_object<api::userPrivacySettingShowBirthdate>();
    case PrivacySetting::ShowLinkInForwardedMessages:
      return api::make_object<api::userPrivacySettingShowLinkInForwardedMessages>();
    case PrivacySetting::AllowCalls:
      return api::make_object<api::userPrivacySettingAllowCalls>();
    case PrivacySetting::AllowPeerToPeerCalls:
      return api::make_object<api::userPrivacySettingAllowPeerToPeerCalls>();
    case PrivacySetting::AllowChatInvites:
      return api::make_object<api::userPrivacySettingAllowChatInvites>();
  }
  return nullptr;
}

std::optional<PrivacySetting> PrivacySettingFromId(std::int32_t id) {
  switch (id) {
    case api::userPrivacySettingShowPhoneNumber::ID: return PrivacySetting::ShowPhoneNumber;
    case api::userPrivacySettingAllowFindingByPhoneNumber::ID: return PrivacySetting::AllowFindingByPhoneNumber;
    case api::userPrivacySettingShowStatus::ID: return PrivacySetting::ShowStatus;
    case api::userPrivacySettingShowProfilePhoto::ID: return PrivacySetting::ShowProfilePhoto;
    case api::userPrivacySettingShowBio::ID: return PrivacySetting::ShowBio;
    case api::userPrivacySettingShowBirthdate::ID: return PrivacySetting::ShowBirthdate;
    case api::userPrivacySettingShowLinkInForwardedMessages::ID: return PrivacySetting::ShowLinkInForwardedMessages;
    case api::userPrivacySettingAllowCalls::ID: return PrivacySetting::AllowCalls;
    case api::userPrivacySettingAllowPeerToPeerCalls::ID: return PrivacySetting::AllowPeerToPeerCalls;
    case api::userPrivacySettingAllowChatInvites::ID: return PrivacySetting::AllowChatInvites;
    default: return std::nullopt;
  }
}

const char *PrivacySettingKey(PrivacySetting setting) {
  switch (setting) {
    case PrivacySetting::ShowPhoneNumber: return "phone";
    case PrivacySetting::AllowFindingByPhoneNumber: return "find_phone";
    case PrivacySetting::ShowStatus: return "last_seen";
    case PrivacySetting::ShowProfilePhoto: return "profile_photo";
    case PrivacySetting::ShowBio: return "bio";
    case PrivacySetting::ShowBirthdate: return "birthdate";
    case PrivacySetting::ShowLinkInForwardedMessages: return "forwards";
    case PrivacySetting::AllowCalls: return "calls";
    case PrivacySetting::AllowPeerToPeerCalls: return "p2p_calls";
    case PrivacySetting::AllowChatInvites: return "groups";
  }
  return "";
}

std::optional<PrivacySetting> PrivacySettingFromKey(std::string_view key) {
  for (const auto setting : kAllPrivacySettings) {
    if (key == PrivacySettingKey(setting)) return setting;
  }
  return std::nullopt;
}

const char *PrivacyLevelKey(PrivacyLevel level) {
  switch (level) {
    case PrivacyLevel::Everyone: return "everyone";
    case PrivacyLevel::Contacts: return "contacts";
    case PrivacyLevel::Nobody: return "nobody";
  }
  return "";
}

std::optional<PrivacyLevel> PrivacyLevelFromKey(std::string_view key) {
  if (key == "everyone") return PrivacyLevel::Everyone;
  if (key == "contacts") return PrivacyLevel::Contacts;
  if (key == "nobody") return PrivacyLevel::Nobody;
  return std::nullopt;
}

bool PrivacySettingAllowsNobody(PrivacySetting setting) {
  return setting != PrivacySetting::AllowFindingByPhoneNumber;
}

PrivacyRuleState ParsePrivacyRules(const api::userPrivacySettingRules &rules, PrivacySetting setting) {
  auto result = PrivacyRuleState{.loaded = true, .level = PrivacyLevel::Nobody};
  auto foundBase = false;
  for (const auto &rule : rules.rules_) {
    if (!rule) continue;
    switch (rule->get_id()) {
      case api::userPrivacySettingRuleAllowAll::ID:
        if (!foundBase) {
          result.level = PrivacyLevel::Everyone;
          foundBase = true;
        }
        break;
      case api::userPrivacySettingRuleAllowContacts::ID:
        if (!foundBase) {
          result.level = PrivacyLevel::Contacts;
          foundBase = true;
        }
        break;
      case api::userPrivacySettingRuleRestrictAll::ID:
        if (!foundBase) {
          result.level = PrivacyLevel::Nobody;
          foundBase = true;
        }
        break;
      case api::userPrivacySettingRuleAllowUsers::ID: {
        const auto &typed = static_cast<const api::userPrivacySettingRuleAllowUsers &>(*rule);
        if (!typed.user_ids_.empty()) {
          result.exceptions.push_back(PrivacyException{PrivacyExceptionKind::AllowUsers, typed.user_ids_});
        }
        break;
      }
      case api::userPrivacySettingRuleAllowChatMembers::ID: {
        const auto &typed = static_cast<const api::userPrivacySettingRuleAllowChatMembers &>(*rule);
        if (!typed.chat_ids_.empty()) {
          result.exceptions.push_back(PrivacyException{PrivacyExceptionKind::AllowChatMembers, typed.chat_ids_});
        }
        break;
      }
      case api::userPrivacySettingRuleRestrictUsers::ID: {
        const auto &typed = static_cast<const api::userPrivacySettingRuleRestrictUsers &>(*rule);
        if (!typed.user_ids_.empty()) {
          result.exceptions.push_back(PrivacyException{PrivacyExceptionKind::RestrictUsers, typed.user_ids_});
        }
        break;
      }
      case api::userPrivacySettingRuleRestrictChatMembers::ID: {
        const auto &typed = static_cast<const api::userPrivacySettingRuleRestrictChatMembers &>(*rule);
        if (!typed.chat_ids_.empty()) {
          result.exceptions.push_back(PrivacyException{PrivacyExceptionKind::RestrictChatMembers, typed.chat_ids_});
        }
        break;
      }
      case api::userPrivacySettingRuleAllowPremiumUsers::ID:
        result.exceptions.push_back(PrivacyException{PrivacyExceptionKind::AllowPremiumUsers, {}});
        break;
      case api::userPrivacySettingRuleAllowBots::ID:
        result.exceptions.push_back(PrivacyException{PrivacyExceptionKind::AllowBots, {}});
        break;
      case api::userPrivacySettingRuleRestrictBots::ID:
        result.exceptions.push_back(PrivacyException{PrivacyExceptionKind::RestrictBots, {}});
        break;
      case api::userPrivacySettingRuleRestrictContacts::ID:
        result.exceptions.push_back(PrivacyException{PrivacyExceptionKind::RestrictContacts, {}});
        break;
      default:
        break;
    }
  }
  result.level = ClampLevel(setting, result.level);
  if (setting == PrivacySetting::AllowFindingByPhoneNumber) {
    result.exceptions.clear();
  }
  return result;
}

std::vector<PrivacyException> FilterPrivacyExceptions(PrivacySetting setting, PrivacyLevel level,
                                                      const std::vector<PrivacyException> &exceptions) {
  if (setting == PrivacySetting::AllowFindingByPhoneNumber) return {};
  const auto clamped = ClampLevel(setting, level);
  auto kept = std::vector<PrivacyException>();
  for (const auto &exception : exceptions) {
    if (!KeepExceptionForLevel(clamped, exception.kind)) continue;
    const auto needsIds = exception.kind == PrivacyExceptionKind::AllowUsers
        || exception.kind == PrivacyExceptionKind::AllowChatMembers
        || exception.kind == PrivacyExceptionKind::RestrictUsers
        || exception.kind == PrivacyExceptionKind::RestrictChatMembers;
    if (needsIds && exception.ids.empty()) continue;
    kept.push_back(exception);
  }
  return kept;
}

api::object_ptr<api::userPrivacySettingRules> BuildPrivacyRules(
    PrivacySetting setting, PrivacyLevel level, const std::vector<PrivacyException> &exceptions) {
  const auto clamped = ClampLevel(setting, level);
  auto rules = std::vector<api::object_ptr<api::UserPrivacySettingRule>>();
  auto kept = FilterPrivacyExceptions(setting, clamped, exceptions);
  for (auto &exception : kept) {
    switch (exception.kind) {
      case PrivacyExceptionKind::AllowUsers:
        rules.push_back(api::make_object<api::userPrivacySettingRuleAllowUsers>(std::move(exception.ids)));
        break;
      case PrivacyExceptionKind::AllowChatMembers:
        rules.push_back(api::make_object<api::userPrivacySettingRuleAllowChatMembers>(std::move(exception.ids)));
        break;
      case PrivacyExceptionKind::RestrictUsers:
        rules.push_back(api::make_object<api::userPrivacySettingRuleRestrictUsers>(std::move(exception.ids)));
        break;
      case PrivacyExceptionKind::RestrictChatMembers:
        rules.push_back(api::make_object<api::userPrivacySettingRuleRestrictChatMembers>(std::move(exception.ids)));
        break;
      case PrivacyExceptionKind::AllowPremiumUsers:
        rules.push_back(api::make_object<api::userPrivacySettingRuleAllowPremiumUsers>());
        break;
      case PrivacyExceptionKind::AllowBots:
        rules.push_back(api::make_object<api::userPrivacySettingRuleAllowBots>());
        break;
      case PrivacyExceptionKind::RestrictBots:
        rules.push_back(api::make_object<api::userPrivacySettingRuleRestrictBots>());
        break;
      case PrivacyExceptionKind::RestrictContacts:
        rules.push_back(api::make_object<api::userPrivacySettingRuleRestrictContacts>());
        break;
    }
  }
  switch (clamped) {
    case PrivacyLevel::Everyone:
      rules.push_back(api::make_object<api::userPrivacySettingRuleAllowAll>());
      break;
    case PrivacyLevel::Contacts:
      rules.push_back(api::make_object<api::userPrivacySettingRuleAllowContacts>());
      if (setting != PrivacySetting::AllowFindingByPhoneNumber) {
        rules.push_back(api::make_object<api::userPrivacySettingRuleRestrictAll>());
      }
      break;
    case PrivacyLevel::Nobody:
      rules.push_back(api::make_object<api::userPrivacySettingRuleRestrictAll>());
      break;
  }
  return api::make_object<api::userPrivacySettingRules>(std::move(rules));
}

PrivacyModel::PrivacyModel(Client &client) : _client(client) {
  _client.subscribe(
      [this](api::Update &update) {
        if (update.get_id() != api::updateUserPrivacySettingRules::ID) return;
        const auto &changed = static_cast<const api::updateUserPrivacySettingRules &>(update);
        if (!changed.setting_ || !changed.rules_) return;
        if (const auto setting = PrivacySettingFromId(changed.setting_->get_id())) {
          applyRemoteRules(*setting, *changed.rules_);
        }
      },
      _lifetime);
}

void PrivacyModel::setChanged(std::function<void()> onChanged) {
  _changed = std::move(onChanged);
}

void PrivacyModel::load() {
  _loadReportedError = false;
  for (const auto setting : kAllPrivacySettings) {
    const auto index = SettingIndex(setting);
    const auto generation = _generations[index];
    _client.request<api::userPrivacySettingRules>(
        api::make_object<api::getUserPrivacySettingRules>(MakePrivacySetting(setting)), _lifetime,
        [this, setting, index, generation](api::userPrivacySettingRules &rules) {
          if (_generations[index] != generation) return;
          applyRemoteRules(setting, rules);
        },
        [this, index, generation](api::error &error) {
          if (_generations[index] != generation) return;
          if (!_loadReportedError) {
            _loadReportedError = true;
            _client.reportError(error);
          }
          notifyChanged();
        });
  }
}

void PrivacyModel::setLevel(PrivacySetting setting, PrivacyLevel level) {
  const auto clamped = ClampLevel(setting, level);
  const auto index = SettingIndex(setting);
  auto &current = _states[index];
  if (current.loaded && !current.saving && current.level == clamped) return;

  const auto kept = FilterPrivacyExceptions(setting, clamped, current.exceptions);
  auto rules = BuildPrivacyRules(setting, clamped, current.exceptions);
  const auto generation = ++_generations[index];
  current.saving = true;
  notifyChanged();

  _client.request<api::ok>(
      api::make_object<api::setUserPrivacySettingRules>(MakePrivacySetting(setting), std::move(rules)), _lifetime,
      [this, index, generation, clamped, kept](api::ok &) {
        if (_generations[index] != generation) return;
        auto &entry = _states[index];
        entry.loaded = true;
        entry.saving = false;
        entry.level = clamped;
        entry.exceptions = kept;
        notifyChanged();
      },
      [this, index, generation](api::error &error) {
        if (_generations[index] != generation) return;
        _states[index].saving = false;
        notifyChanged();
        _client.reportError(error);
      });
}

const PrivacyRuleState &PrivacyModel::state(PrivacySetting setting) const {
  return _states[SettingIndex(setting)];
}

void PrivacyModel::notifyChanged() {
  if (_changed) _changed();
}

void PrivacyModel::applyRemoteRules(PrivacySetting setting, const api::userPrivacySettingRules &rules) {
  const auto index = SettingIndex(setting);
  auto parsed = ParsePrivacyRules(rules, setting);
  parsed.saving = _states[index].saving;
  _states[index] = std::move(parsed);
  notifyChanged();
}

// --- Active sessions ------------------------------------------------------------------------------------

SessionsSnapshot ParseSessions(const api::sessions &sessions) {
  auto result = SessionsSnapshot{
      .loaded = true,
      .inactiveTtlDays = sessions.inactive_session_ttl_days_,
  };
  for (const auto &entry : sessions.sessions_) {
    if (!entry) continue;
    auto info = CopySession(*entry);
    if (info.isCurrent) {
      result.current = std::move(info);
    } else if (info.isPasswordPending) {
      result.incomplete.push_back(std::move(info));
    } else {
      result.others.push_back(std::move(info));
    }
  }
  const auto byDate = [](const SessionInfo &a, const SessionInfo &b) {
    if (a.lastActiveDate != b.lastActiveDate) return a.lastActiveDate > b.lastActiveDate;
    return a.id < b.id;
  };
  std::ranges::sort(result.incomplete, byDate);
  std::ranges::sort(result.others, [](const SessionInfo &a, const SessionInfo &b) {
    if (a.isUnconfirmed != b.isUnconfirmed) return a.isUnconfirmed > b.isUnconfirmed;
    if (a.lastActiveDate != b.lastActiveDate) return a.lastActiveDate > b.lastActiveDate;
    return a.id < b.id;
  });
  return result;
}

std::string SessionTitle(const SessionInfo &session) {
  if (!session.deviceModel.empty()) return session.deviceModel;
  if (!session.applicationName.empty()) return session.applicationName;
  return "Telegram";
}

std::string SessionAppText(const SessionInfo &session) {
  return JoinNonEmpty({session.applicationName, session.applicationVersion}, " ");
}

std::string SessionSystemText(const SessionInfo &session) {
  return JoinNonEmpty({session.platform, session.systemVersion}, " ");
}

std::string SessionSubtitle(const SessionInfo &session) {
  const auto app = SessionAppText(session);
  const auto status = session.isCurrent ? Tr("lng_status_online")
      : session.lastActiveDate > 0      ? FormatListDate(session.lastActiveDate)
                                        : std::string();
  const auto unconfirmed = session.isUnconfirmed ? Tr("contrail_session_unconfirmed") : std::string();
  return JoinNonEmpty({app, session.location, status, unconfirmed}, " · ");
}

const char *SessionDeviceIcon(std::int32_t deviceTypeId) {
  switch (deviceTypeId) {
    case api::sessionDeviceTypeAndroid::ID:
    case api::sessionDeviceTypeIphone::ID:
      return "phone-symbolic";
    case api::sessionDeviceTypeIpad::ID:
      return "tablet-symbolic";
    case api::sessionDeviceTypeChrome::ID:
    case api::sessionDeviceTypeFirefox::ID:
    case api::sessionDeviceTypeSafari::ID:
    case api::sessionDeviceTypeEdge::ID:
    case api::sessionDeviceTypeOpera::ID:
    case api::sessionDeviceTypeBrave::ID:
    case api::sessionDeviceTypeVivaldi::ID:
      return "web-browser-symbolic";
    default:
      return "computer-symbolic";
  }
}

std::vector<std::int32_t> StandardInactiveTtlOptions(std::int32_t currentDays) {
  auto options = std::vector<std::int32_t>{7, 30, 90, 180, 365};
  if (currentDays >= 1 && currentDays <= 366 && std::ranges::find(options, currentDays) == options.end()) {
    options.push_back(currentDays);
    std::ranges::sort(options);
  }
  return options;
}

std::string FormatInactiveSessionTtl(std::int32_t days) {
  if (days <= 0) return {};
  if (days == 7) return TrCount("lng_weeks", 1);
  if (days == 30) return TrCount("lng_months", 1);
  if (days == 90) return TrCount("lng_months", 3);
  if (days == 180) return TrCount("lng_months", 6);
  if (days == 365 || days == 366) return TrCount("lng_years", 1);
  if (days % 30 == 0) return TrCount("lng_months", days / 30);
  if (days % 7 == 0) return TrCount("lng_weeks", days / 7);
  return TrCount("lng_days", days);
}

SessionsModel::SessionsModel(Client &client) : _client(client) {}

void SessionsModel::setChanged(std::function<void()> onChanged) {
  _changed = std::move(onChanged);
}

void SessionsModel::load() {
  const auto generation = ++_loadGeneration;
  _client.request<api::sessions>(
      api::make_object<api::getActiveSessions>(), _lifetime,
      [this, generation](api::sessions &sessions) {
        if (_loadGeneration != generation) return;
        const auto busy = false;
        _snapshot = ParseSessions(sessions);
        _snapshot.busy = busy;
        notifyChanged();
      },
      [this, generation](api::error &error) {
        if (_loadGeneration != generation) return;
        _snapshot.busy = false;
        notifyChanged();
        _client.reportError(error);
      });
}

void SessionsModel::terminateSession(std::int64_t id) {
  if (_snapshot.current && _snapshot.current->id == id) return;
  _snapshot.busy = true;
  notifyChanged();
  _client.request<api::ok>(
      api::make_object<api::terminateSession>(id), _lifetime,
      [this](api::ok &) { load(); },
      [this](api::error &error) {
        _snapshot.busy = false;
        notifyChanged();
        _client.reportError(error);
      });
}

void SessionsModel::terminateAllOtherSessions() {
  _snapshot.busy = true;
  notifyChanged();
  _client.request<api::ok>(
      api::make_object<api::terminateAllOtherSessions>(), _lifetime,
      [this](api::ok &) { load(); },
      [this](api::error &error) {
        _snapshot.busy = false;
        notifyChanged();
        _client.reportError(error);
      });
}

void SessionsModel::confirmSession(std::int64_t id) {
  if (_snapshot.current && _snapshot.current->id == id) return;
  _snapshot.busy = true;
  notifyChanged();
  _client.request<api::ok>(
      api::make_object<api::confirmSession>(id), _lifetime,
      [this](api::ok &) { load(); },
      [this](api::error &error) {
        _snapshot.busy = false;
        notifyChanged();
        _client.reportError(error);
      });
}

void SessionsModel::setInactiveTtl(std::int32_t days) {
  if (days < 1 || days > 366) return;
  const auto generation = ++_ttlGeneration;
  _snapshot.busy = true;
  notifyChanged();
  _client.request<api::ok>(
      api::make_object<api::setInactiveSessionTtl>(days), _lifetime,
      [this, generation, days](api::ok &) {
        if (_ttlGeneration != generation) return;
        _snapshot.inactiveTtlDays = days;
        _snapshot.busy = false;
        notifyChanged();
      },
      [this, generation](api::error &error) {
        if (_ttlGeneration != generation) return;
        _snapshot.busy = false;
        notifyChanged();
        _client.reportError(error);
      });
}

void SessionsModel::notifyChanged() {
  if (_changed) _changed();
}

}  // namespace Contrail::Td
