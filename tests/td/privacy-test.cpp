// Privacy settings and active sessions model tests on a scripted transport: no network, no account.
#include "td/privacy.hpp"

#include "td/dates.hpp"

#include <glib.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace Contrail {
namespace {

namespace api = Td::api;

class ScriptedTransport final : public Td::Transport {
 public:
  struct State {
    Sink sink;
    std::vector<std::pair<std::uint64_t, Td::FunctionPtr>> sent;
  };

  explicit ScriptedTransport(State &state) : _state(state) {}
  void start(Sink sink) override { _state.sink = std::move(sink); }
  void send(std::uint64_t id, Td::FunctionPtr function) override {
    _state.sent.emplace_back(id, std::move(function));
  }

 private:
  State &_state;
};

api::object_ptr<api::session> MakeSession(std::int64_t id, bool current, bool pending, bool unconfirmed,
                                          api::object_ptr<api::SessionDeviceType> type, const char *model,
                                          const char *app, std::int32_t lastActive, const char *location) {
  return api::make_object<api::session>(id, current, pending, unconfirmed, !pending, !pending, std::move(type), 1, app,
                                        "1.0", false, model, "Linux", "14", lastActive - 600, lastActive, "192.0.2.1",
                                        location);
}

void PrivacyRulesParseAndBuild() {
  using namespace Td;

  // Empty rules from TDLib mean Nobody (or Contacts when Nobody is disallowed).
  const auto empty = api::userPrivacySettingRules();
  const auto phoneEmpty = ParsePrivacyRules(empty, PrivacySetting::ShowPhoneNumber);
  g_assert_true(phoneEmpty.loaded);
  g_assert_cmpint(int(phoneEmpty.level), ==, int(PrivacyLevel::Nobody));
  g_assert_cmpint(phoneEmpty.exceptionCount(), ==, 0);

  const auto findEmpty = ParsePrivacyRules(empty, PrivacySetting::AllowFindingByPhoneNumber);
  g_assert_cmpint(int(findEmpty.level), ==, int(PrivacyLevel::Contacts));

  // Contacts with allow & restrict exceptions preserves all valid rules and counts IDs.
  auto rules = api::userPrivacySettingRules();
  rules.rules_.push_back(api::make_object<api::userPrivacySettingRuleAllowUsers>(std::vector<std::int64_t>{10, 20}));
  rules.rules_.push_back(
      api::make_object<api::userPrivacySettingRuleRestrictChatMembers>(std::vector<std::int64_t>{-100}));
  rules.rules_.push_back(api::make_object<api::userPrivacySettingRuleAllowContacts>());
  rules.rules_.push_back(api::make_object<api::userPrivacySettingRuleRestrictAll>());

  const auto parsed = ParsePrivacyRules(rules, PrivacySetting::ShowStatus);
  g_assert_cmpint(int(parsed.level), ==, int(PrivacyLevel::Contacts));
  g_assert_cmpint(parsed.exceptionCount(), ==, 3);

  // Contacts -> Everyone keeps only restrict exceptions.
  const auto toEveryone = BuildPrivacyRules(PrivacySetting::ShowStatus, PrivacyLevel::Everyone, parsed.exceptions);
  g_assert_cmpuint(toEveryone->rules_.size(), ==, 2);
  g_assert_cmpint(toEveryone->rules_[0]->get_id(), ==, api::userPrivacySettingRuleRestrictChatMembers::ID);
  g_assert_cmpint(toEveryone->rules_[1]->get_id(), ==, api::userPrivacySettingRuleAllowAll::ID);

  // Contacts -> Nobody keeps only allow exceptions.
  const auto toNobody = BuildPrivacyRules(PrivacySetting::ShowStatus, PrivacyLevel::Nobody, parsed.exceptions);
  g_assert_cmpuint(toNobody->rules_.size(), ==, 2);
  g_assert_cmpint(toNobody->rules_[0]->get_id(), ==, api::userPrivacySettingRuleAllowUsers::ID);
  g_assert_cmpint(toNobody->rules_[1]->get_id(), ==, api::userPrivacySettingRuleRestrictAll::ID);

  // AllowFindingByPhoneNumber clamps Nobody -> Contacts and emits no exceptions or trailing RestrictAll.
  const auto findBuilt = BuildPrivacyRules(PrivacySetting::AllowFindingByPhoneNumber, PrivacyLevel::Nobody,
                                           parsed.exceptions);
  g_assert_cmpuint(findBuilt->rules_.size(), ==, 1);
  g_assert_cmpint(findBuilt->rules_[0]->get_id(), ==, api::userPrivacySettingRuleAllowContacts::ID);

  // Role-based exception counts as 1.
  auto roleRules = api::userPrivacySettingRules();
  roleRules.rules_.push_back(api::make_object<api::userPrivacySettingRuleAllowPremiumUsers>());
  roleRules.rules_.push_back(api::make_object<api::userPrivacySettingRuleAllowContacts>());
  const auto roleParsed = ParsePrivacyRules(roleRules, PrivacySetting::AllowChatInvites);
  g_assert_cmpint(roleParsed.exceptionCount(), ==, 1);
}

void PrivacyModelScriptedFlow() {
  using namespace Td;

  auto state = ScriptedTransport::State();
  auto client = Client(std::make_unique<ScriptedTransport>(state));
  auto errors = std::vector<std::string>();
  client.setErrorHandler([&](api::error &error) { errors.push_back(error.message_); });

  auto changes = 0;
  auto model = PrivacyModel(client);
  model.setChanged([&] { ++changes; });

  model.load();
  g_assert_cmpuint(state.sent.size(), ==, kAllPrivacySettings.size());

  // Answer every load request; give ShowStatus Contacts + 2 restricted users, P2P Calls Everyone.
  for (const auto &[id, fn] : state.sent) {
    g_assert_cmpint(fn->get_id(), ==, api::getUserPrivacySettingRules::ID);
    const auto &get = static_cast<const api::getUserPrivacySettingRules &>(*fn);
    const auto setting = PrivacySettingFromId(get.setting_->get_id());
    g_assert_true(setting.has_value());
    auto answer = api::make_object<api::userPrivacySettingRules>();
    if (*setting == PrivacySetting::ShowStatus) {
      answer->rules_.push_back(api::make_object<api::userPrivacySettingRuleRestrictUsers>(std::vector<std::int64_t>{1, 2}));
      answer->rules_.push_back(api::make_object<api::userPrivacySettingRuleAllowContacts>());
      answer->rules_.push_back(api::make_object<api::userPrivacySettingRuleRestrictAll>());
    } else if (*setting == PrivacySetting::AllowPeerToPeerCalls) {
      answer->rules_.push_back(api::make_object<api::userPrivacySettingRuleAllowAll>());
    } else {
      answer->rules_.push_back(api::make_object<api::userPrivacySettingRuleAllowContacts>());
    }
    state.sink(id, std::move(answer));
  }
  g_assert_cmpint(int(model.state(PrivacySetting::ShowStatus).level), ==, int(PrivacyLevel::Contacts));
  g_assert_cmpint(model.state(PrivacySetting::ShowStatus).exceptionCount(), ==, 2);
  g_assert_cmpint(int(model.state(PrivacySetting::AllowPeerToPeerCalls).level), ==, int(PrivacyLevel::Everyone));

  // Changing P2P calls to Nobody sends setUserPrivacySettingRules with RestrictAll.
  state.sent.clear();
  model.setLevel(PrivacySetting::AllowPeerToPeerCalls, PrivacyLevel::Nobody);
  g_assert_true(model.state(PrivacySetting::AllowPeerToPeerCalls).saving);
  g_assert_cmpuint(state.sent.size(), ==, 1);
  g_assert_cmpint(state.sent[0].second->get_id(), ==, api::setUserPrivacySettingRules::ID);
  const auto &setP2p = static_cast<const api::setUserPrivacySettingRules &>(*state.sent[0].second);
  g_assert_cmpint(setP2p.setting_->get_id(), ==, api::userPrivacySettingAllowPeerToPeerCalls::ID);
  g_assert_cmpuint(setP2p.rules_->rules_.size(), ==, 1);
  g_assert_cmpint(setP2p.rules_->rules_[0]->get_id(), ==, api::userPrivacySettingRuleRestrictAll::ID);
  state.sink(state.sent[0].first, api::make_object<api::ok>());
  g_assert_false(model.state(PrivacySetting::AllowPeerToPeerCalls).saving);
  g_assert_cmpint(int(model.state(PrivacySetting::AllowPeerToPeerCalls).level), ==, int(PrivacyLevel::Nobody));

  // Changing ShowStatus from Contacts to Everyone keeps the 2 RestrictUsers exceptions.
  state.sent.clear();
  model.setLevel(PrivacySetting::ShowStatus, PrivacyLevel::Everyone);
  g_assert_cmpuint(state.sent.size(), ==, 1);
  const auto &setStatus = static_cast<const api::setUserPrivacySettingRules &>(*state.sent[0].second);
  g_assert_cmpuint(setStatus.rules_->rules_.size(), ==, 2);
  g_assert_cmpint(setStatus.rules_->rules_[0]->get_id(), ==, api::userPrivacySettingRuleRestrictUsers::ID);
  g_assert_cmpint(setStatus.rules_->rules_[1]->get_id(), ==, api::userPrivacySettingRuleAllowAll::ID);
  // Error reverts level and calls error handler.
  state.sink(state.sent[0].first, api::make_object<api::error>(400, "PRIVACY_ERROR"));
  g_assert_false(model.state(PrivacySetting::ShowStatus).saving);
  g_assert_cmpint(int(model.state(PrivacySetting::ShowStatus).level), ==, int(PrivacyLevel::Contacts));
  g_assert_cmpint(model.state(PrivacySetting::ShowStatus).exceptionCount(), ==, 2);
  g_assert_cmpuint(errors.size(), ==, 1);
  g_assert_cmpstr(errors[0].c_str(), ==, "PRIVACY_ERROR");

  // External updateUserPrivacySettingRules updates state live.
  auto remoteRules = api::make_object<api::userPrivacySettingRules>();
  remoteRules->rules_.push_back(api::make_object<api::userPrivacySettingRuleRestrictAll>());
  state.sink(0, api::make_object<api::updateUserPrivacySettingRules>(
                    api::make_object<api::userPrivacySettingShowPhoneNumber>(), std::move(remoteRules)));
  g_assert_cmpint(int(model.state(PrivacySetting::ShowPhoneNumber).level), ==, int(PrivacyLevel::Nobody));
  g_assert_cmpint(changes, >, 0);
}

void PrivacyModelDropsLateAnswers() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  {
    auto model = Td::PrivacyModel(client);
    model.load();
  }
  for (const auto &[id, _] : state.sent) {
    state.sink(id, api::make_object<api::userPrivacySettingRules>());
  }
}

void PrivacyLoadReportsSingleError() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto errors = 0;
  client.setErrorHandler([&](api::error &) { ++errors; });
  auto model = Td::PrivacyModel(client);
  model.load();
  for (const auto &[id, _] : state.sent) {
    state.sink(id, api::make_object<api::error>(500, "OFFLINE"));
  }
  g_assert_cmpint(errors, ==, 1);
}

void SessionsHelpersAndFormatting() {
  using namespace Td;

  auto raw = api::sessions();
  raw.inactive_session_ttl_days_ = 45;
  raw.sessions_.push_back(
      MakeSession(10, false, false, false, api::make_object<api::sessionDeviceTypeFirefox>(), "Firefox", "Web", 1000, "A"));
  raw.sessions_.push_back(
      MakeSession(11, false, false, true, api::make_object<api::sessionDeviceTypeAndroid>(), "", "Android", 500, "B"));
  raw.sessions_.push_back(
      MakeSession(12, true, false, false, api::make_object<api::sessionDeviceTypeLinux>(), "FLX1s", "Contrail", 2000, "C"));
  raw.sessions_.push_back(
      MakeSession(13, false, true, false, api::make_object<api::sessionDeviceTypeChrome>(), "Chrome", "Web", 300, "D"));

  const auto parsed = ParseSessions(raw);
  g_assert_true(parsed.loaded);
  g_assert_cmpint(parsed.inactiveTtlDays, ==, 45);
  g_assert_true(parsed.current.has_value());
  g_assert_cmpint(parsed.current->id, ==, 12);
  g_assert_cmpuint(parsed.incomplete.size(), ==, 1);
  g_assert_cmpint(parsed.incomplete[0].id, ==, 13);
  g_assert_cmpuint(parsed.others.size(), ==, 2);
  // Unconfirmed session sorts before regular session even with older lastActiveDate.
  g_assert_cmpint(parsed.others[0].id, ==, 11);
  g_assert_cmpint(parsed.others[1].id, ==, 10);

  const auto otherTitle = SessionTitle(parsed.others[0]);
  const auto currentTitle = SessionTitle(*parsed.current);
  g_assert_cmpstr(otherTitle.c_str(), ==, "Android");
  g_assert_cmpstr(currentTitle.c_str(), ==, "FLX1s");
  g_assert_cmpstr(SessionDeviceIcon(api::sessionDeviceTypeAndroid::ID), ==, "phone-symbolic");
  g_assert_cmpstr(SessionDeviceIcon(api::sessionDeviceTypeIpad::ID), ==, "tablet-symbolic");
  g_assert_cmpstr(SessionDeviceIcon(api::sessionDeviceTypeFirefox::ID), ==, "web-browser-symbolic");
  g_assert_cmpstr(SessionDeviceIcon(api::sessionDeviceTypeLinux::ID), ==, "computer-symbolic");

  const auto ttlOpts = StandardInactiveTtlOptions(45);
  g_assert_cmpuint(ttlOpts.size(), ==, 6);
  g_assert_cmpint(ttlOpts[0], ==, 7);
  g_assert_cmpint(ttlOpts[2], ==, 45);
  const auto ttl7 = FormatInactiveSessionTtl(7);
  const auto ttl30 = FormatInactiveSessionTtl(30);
  const auto ttl180 = FormatInactiveSessionTtl(180);
  const auto ttl365 = FormatInactiveSessionTtl(365);
  const auto ttl45 = FormatInactiveSessionTtl(45);
  g_assert_cmpstr(ttl7.c_str(), ==, "1 week");
  g_assert_cmpstr(ttl30.c_str(), ==, "1 month");
  g_assert_cmpstr(ttl180.c_str(), ==, "6 months");
  g_assert_cmpstr(ttl365.c_str(), ==, "1 year");
  g_assert_cmpstr(ttl45.c_str(), ==, "45 days");

  const auto currentSubtitle = SessionSubtitle(*parsed.current);
  g_assert_nonnull(g_strstr_len(currentSubtitle.c_str(), -1, "online"));
  const auto unconfirmedSubtitle = SessionSubtitle(parsed.others[0]);
  g_assert_nonnull(g_strstr_len(unconfirmedSubtitle.c_str(), -1, "Unconfirmed"));
}

void SessionsModelScriptedFlow() {
  using namespace Td;

  auto state = ScriptedTransport::State();
  auto client = Client(std::make_unique<ScriptedTransport>(state));
  auto errors = std::vector<std::string>();
  client.setErrorHandler([&](api::error &error) { errors.push_back(error.message_); });

  auto model = SessionsModel(client);
  model.load();
  g_assert_cmpuint(state.sent.size(), ==, 1);
  g_assert_cmpint(state.sent[0].second->get_id(), ==, api::getActiveSessions::ID);

  auto reply = api::make_object<api::sessions>();
  reply->inactive_session_ttl_days_ = 180;
  reply->sessions_.push_back(
      MakeSession(1, true, false, false, api::make_object<api::sessionDeviceTypeLinux>(), "FLX1s", "Contrail", 1000, "C"));
  reply->sessions_.push_back(
      MakeSession(2, false, false, true, api::make_object<api::sessionDeviceTypeAndroid>(), "Pixel", "Android", 900, "P"));
  reply->sessions_.push_back(
      MakeSession(3, false, false, false, api::make_object<api::sessionDeviceTypeFirefox>(), "Firefox", "Web", 800, "W"));
  state.sink(state.sent[0].first, std::move(reply));

  // Refuses to terminate current session.
  state.sent.clear();
  model.terminateSession(1);
  g_assert_cmpuint(state.sent.size(), ==, 0);

  // Confirm unconfirmed session sends confirmSession then reloads.
  model.confirmSession(2);
  g_assert_true(model.snapshot().busy);
  g_assert_cmpuint(state.sent.size(), ==, 1);
  g_assert_cmpint(state.sent[0].second->get_id(), ==, api::confirmSession::ID);
  g_assert_cmpint(static_cast<const api::confirmSession &>(*state.sent[0].second).session_id_, ==, 2);
  state.sink(state.sent[0].first, api::make_object<api::ok>());
  g_assert_cmpuint(state.sent.size(), ==, 2);
  g_assert_cmpint(state.sent[1].second->get_id(), ==, api::getActiveSessions::ID);
  state.sink(state.sent[1].first, api::make_object<api::sessions>());
  g_assert_false(model.snapshot().busy);

  // Terminate single session error clears busy and reports error.
  state.sent.clear();
  model.terminateSession(3);
  g_assert_true(model.snapshot().busy);
  g_assert_cmpint(state.sent[0].second->get_id(), ==, api::terminateSession::ID);
  state.sink(state.sent[0].first, api::make_object<api::error>(400, "SESSION_TOO_FRESH"));
  g_assert_false(model.snapshot().busy);
  g_assert_cmpuint(errors.size(), ==, 1);
  g_assert_cmpstr(errors[0].c_str(), ==, "SESSION_TOO_FRESH");

  // Terminate all other sessions sends terminateAllOtherSessions then reloads.
  state.sent.clear();
  model.terminateAllOtherSessions();
  g_assert_cmpint(state.sent[0].second->get_id(), ==, api::terminateAllOtherSessions::ID);
  state.sink(state.sent[0].first, api::make_object<api::ok>());
  g_assert_cmpuint(state.sent.size(), ==, 2);
  g_assert_cmpint(state.sent[1].second->get_id(), ==, api::getActiveSessions::ID);
  state.sink(state.sent[1].first, api::make_object<api::sessions>());
  g_assert_false(model.snapshot().busy);

  // TTL validation, success, and error rollback.
  state.sent.clear();
  model.setInactiveTtl(0);
  model.setInactiveTtl(400);
  g_assert_cmpuint(state.sent.size(), ==, 0);

  model.setInactiveTtl(90);
  g_assert_cmpint(state.sent[0].second->get_id(), ==, api::setInactiveSessionTtl::ID);
  state.sink(state.sent[0].first, api::make_object<api::ok>());
  g_assert_cmpint(model.snapshot().inactiveTtlDays, ==, 90);

  state.sent.clear();
  model.setInactiveTtl(7);
  state.sink(state.sent[0].first, api::make_object<api::error>(400, "TTL_FAILED"));
  g_assert_cmpint(model.snapshot().inactiveTtlDays, ==, 90);
  g_assert_false(model.snapshot().busy);
  g_assert_cmpuint(errors.size(), ==, 2);
}

}  // namespace
}  // namespace Contrail

int main(int argc, char **argv) {
  using namespace Contrail;
  g_test_init(&argc, &argv, nullptr);
  g_test_add_func("/privacy/rules-parse-and-build", PrivacyRulesParseAndBuild);
  g_test_add_func("/privacy/model-scripted-flow", PrivacyModelScriptedFlow);
  g_test_add_func("/privacy/model-drops-late-answers", PrivacyModelDropsLateAnswers);
  g_test_add_func("/privacy/load-reports-single-error", PrivacyLoadReportsSingleError);
  g_test_add_func("/sessions/helpers-and-formatting", SessionsHelpersAndFormatting);
  g_test_add_func("/sessions/model-scripted-flow", SessionsModelScriptedFlow);
  return g_test_run();
}
