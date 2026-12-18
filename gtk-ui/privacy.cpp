#include "privacy.hpp"

#include "td/strings.hpp"

namespace Contrail {
namespace {

[[nodiscard]] std::size_t SettingIndex(Td::PrivacySetting setting) {
  return static_cast<std::size_t>(setting);
}

[[nodiscard]] guint LevelToIndex(Td::PrivacyLevel level) {
  switch (level) {
    case Td::PrivacyLevel::Everyone: return 0;
    case Td::PrivacyLevel::Contacts: return 1;
    case Td::PrivacyLevel::Nobody: return 2;
  }
  return 0;
}

[[nodiscard]] Td::PrivacyLevel IndexToLevel(Td::PrivacySetting setting, guint index) {
  if (!Td::PrivacySettingAllowsNobody(setting)) {
    return index == 0 ? Td::PrivacyLevel::Everyone : Td::PrivacyLevel::Contacts;
  }
  switch (index) {
    case 0: return Td::PrivacyLevel::Everyone;
    case 1: return Td::PrivacyLevel::Contacts;
    default: return Td::PrivacyLevel::Nobody;
  }
}

}  // namespace

PrivacyView::PrivacyView(Td::Store &store) : _store(store), _model(store.client()) {
  auto *view = adw_toolbar_view_new();
  adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), adw_header_bar_new());
  auto *prefs = adw_preferences_page_new();
  adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), prefs);

  buildPhoneGroup(prefs);
  buildProfileGroup(prefs);
  buildCallsGroup(prefs);

  _page = adw_navigation_page_new(view, Tr("lng_settings_privacy_title").c_str());
  adw_navigation_page_set_tag(_page, "privacy");
  g_object_ref_sink(_page);

  _model.setChanged([this] { sync(); });
  sync();
  reload();
}

PrivacyView::~PrivacyView() {
  _connections.clear();
  g_object_unref(_page);
}

void PrivacyView::reload() {
  _model.load();
}

void PrivacyView::buildPhoneGroup(GtkWidget *prefs) {
  _phoneGroup = adw_preferences_group_new();
  adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(_phoneGroup),
                                  Escape(Tr("lng_settings_phone_number_privacy")).c_str());
  addRuleRow(_phoneGroup, Td::PrivacySetting::ShowPhoneNumber, "lng_edit_privacy_phone_number_header");
  auto *findRow = addRuleRow(_phoneGroup, Td::PrivacySetting::AllowFindingByPhoneNumber,
                             "lng_edit_privacy_phone_number_find");
  gtk_widget_set_visible(findRow, FALSE);
  adw_preferences_page_add(ADW_PREFERENCES_PAGE(prefs), ADW_PREFERENCES_GROUP(_phoneGroup));
}

void PrivacyView::buildProfileGroup(GtkWidget *prefs) {
  auto *group = adw_preferences_group_new();
  adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), Escape(Tr("lng_settings_privacy_title")).c_str());
  addRuleRow(group, Td::PrivacySetting::ShowStatus, "lng_settings_last_seen");
  addRuleRow(group, Td::PrivacySetting::ShowProfilePhoto, "lng_settings_profile_photo_privacy");
  addRuleRow(group, Td::PrivacySetting::ShowBio, "lng_settings_bio_privacy");
  addRuleRow(group, Td::PrivacySetting::ShowBirthdate, "lng_settings_birthday_privacy");
  addRuleRow(group, Td::PrivacySetting::ShowLinkInForwardedMessages, "lng_settings_forwards_privacy");
  addRuleRow(group, Td::PrivacySetting::AllowChatInvites, "lng_settings_groups_invite");
  adw_preferences_page_add(ADW_PREFERENCES_PAGE(prefs), ADW_PREFERENCES_GROUP(group));
}

void PrivacyView::buildCallsGroup(GtkWidget *prefs) {
  auto *group = adw_preferences_group_new();
  adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), Escape(Tr("lng_settings_calls")).c_str());
  adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group),
                                        Escape(Tr("lng_settings_peer_to_peer_about")).c_str());
  addRuleRow(group, Td::PrivacySetting::AllowCalls, "lng_edit_privacy_calls_header");
  addRuleRow(group, Td::PrivacySetting::AllowPeerToPeerCalls, "lng_edit_privacy_calls_p2p_title", true);
  adw_preferences_page_add(ADW_PREFERENCES_PAGE(prefs), ADW_PREFERENCES_GROUP(group));
}

GtkWidget *PrivacyView::addRuleRow(GtkWidget *group, Td::PrivacySetting setting, const char *titleKey,
                                   bool p2pLabels) {
  auto *row = adw_combo_row_new();
  SetRowTitle(row, Tr(titleKey));
  const auto everyone = Tr(p2pLabels ? "lng_edit_privacy_calls_p2p_everyone" : "lng_edit_privacy_everyone");
  const auto contacts = Tr(p2pLabels ? "lng_edit_privacy_calls_p2p_contacts" : "lng_edit_privacy_contacts");
  const auto nobody = Tr(p2pLabels ? "lng_edit_privacy_calls_p2p_nobody" : "lng_edit_privacy_nobody");
  auto *model = Td::PrivacySettingAllowsNobody(setting)
      ? gtk_string_list_new(std::array<const char *, 4>{everyone.c_str(), contacts.c_str(), nobody.c_str(), nullptr}.data())
      : gtk_string_list_new(std::array<const char *, 3>{everyone.c_str(), contacts.c_str(), nullptr}.data());
  adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(model));
  g_object_unref(model);
  _connections.connect<void(GObject *, GParamSpec *)>(
      row, "notify::selected", [this, setting](GObject *object, GParamSpec *) {
        if (_syncing) return;
        const auto index = adw_combo_row_get_selected(ADW_COMBO_ROW(object));
        _model.setLevel(setting, IndexToLevel(setting, index));
      });
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
  _rows[SettingIndex(setting)] = row;
  return row;
}

void PrivacyView::sync() {
  _syncing = true;
  for (const auto setting : Td::kAllPrivacySettings) {
    auto *row = _rows[SettingIndex(setting)];
    if (!row) continue;
    const auto &state = _model.state(setting);
    gtk_widget_set_sensitive(row, state.loaded && !state.saving);
    if (state.loaded) {
      adw_combo_row_set_selected(ADW_COMBO_ROW(row), LevelToIndex(state.level));
      const auto exceptions = state.exceptionCount();
      SetRowSubtitle(row, exceptions > 0 ? TrCount("contrail_privacy_exceptions", exceptions) : std::string());
    } else {
      SetRowSubtitle(row, Tr("contrail_loading"));
    }
  }
  const auto &phone = _model.state(Td::PrivacySetting::ShowPhoneNumber);
  const auto &find = _model.state(Td::PrivacySetting::AllowFindingByPhoneNumber);
  const auto showFind = phone.loaded && phone.level == Td::PrivacyLevel::Nobody;
  if (auto *findRow = _rows[SettingIndex(Td::PrivacySetting::AllowFindingByPhoneNumber)]) {
    gtk_widget_set_visible(findRow, showFind);
  }
  if (_phoneGroup) {
    const auto description = showFind && find.loaded
        ? Escape(Tr(find.level == Td::PrivacyLevel::Everyone ? "lng_edit_privacy_phone_number_warning"
                                                             : "lng_edit_privacy_phone_number_contacts"))
        : std::string();
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(_phoneGroup), description.c_str());
  }
  _syncing = false;
}

void PrivacyView::debugState() const {
  auto line = std::string("privacy:");
  for (const auto setting : Td::kAllPrivacySettings) {
    const auto &state = _model.state(setting);
    line += " ";
    line += Td::PrivacySettingKey(setting);
    line += "=";
    if (!state.loaded) {
      line += "loading";
    } else {
      line += Td::PrivacyLevelKey(state.level);
      if (const auto count = state.exceptionCount(); count > 0) {
        line += "+" + std::to_string(count);
      }
    }
  }
  auto *findRow = _rows[SettingIndex(Td::PrivacySetting::AllowFindingByPhoneNumber)];
  line += " find_visible=" + std::string(findRow && gtk_widget_get_visible(findRow) ? "1" : "0");
  g_message("%s", line.c_str());
}

void PrivacyView::debugSet(const std::string &key, const std::string &level) {
  const auto setting = Td::PrivacySettingFromKey(key);
  const auto parsedLevel = Td::PrivacyLevelFromKey(level);
  if (!setting || !parsedLevel) {
    g_message("privacy: invalid %s %s", key.c_str(), level.c_str());
    return;
  }
  auto *row = _rows[SettingIndex(*setting)];
  if (!row || !gtk_widget_get_sensitive(row)) {
    g_message("privacy: row %s not ready", key.c_str());
    return;
  }
  const auto index = LevelToIndex(*parsedLevel);
  if (!Td::PrivacySettingAllowsNobody(*setting) && index >= 2) {
    g_message("privacy: %s does not allow %s", key.c_str(), level.c_str());
    return;
  }
  adw_combo_row_set_selected(ADW_COMBO_ROW(row), index);
}

}  // namespace Contrail
