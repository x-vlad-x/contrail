#include "settings.hpp"

#include "accounts.hpp"
#include "local_state.hpp"
#include "main_window.hpp"
#include "notifications.hpp"
#include "td/session.hpp"
#include "td/strings.hpp"
#include "userpics.hpp"

namespace Contrail {
namespace {

namespace api = Td::api;

[[nodiscard]] bool *SettingField(AppSettings &settings, const std::string &key) {
  if (key == "notify") return &settings.notify;
  if (key == "sound") return &settings.sound;
  if (key == "preview") return &settings.preview;
  if (key == "background") return &settings.background;
  return nullptr;
}

[[nodiscard]] std::string AccountSubtitle(const std::string &phone, const std::string &username) {
  auto result = phone.empty() ? std::string() : "+" + phone;
  if (!username.empty()) result += (result.empty() ? "@" : "  •  @") + username;
  return result;
}

}  // namespace

SettingsView::SettingsView(Td::Store &store, MainWindow &window) : _store(store), _window(window) {
  auto *view = adw_toolbar_view_new();
  adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), adw_header_bar_new());
  auto *prefs = adw_preferences_page_new();
  adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), prefs);
  buildAccounts(prefs);
  buildNotifications(prefs);
  buildPrivacy(prefs);
  buildBackground(prefs);
  buildOther(prefs);
  syncSensitive();

  _page = adw_navigation_page_new(view, Tr("lng_menu_settings").c_str());
  adw_navigation_page_set_tag(_page, "settings");
  g_object_ref_sink(_page);
}

SettingsView::~SettingsView() {
  g_object_unref(_page);
}

// Every account signed in on this device, the one shown with a check mark: a tap on another shows it. "Add Account"
// while there is room, as the phone apps have it.
void SettingsView::buildAccounts(GtkWidget *prefs) {
  auto *group = adw_preferences_group_new();
  const auto accounts = GetApp().accounts;
  static const auto none = std::vector<std::unique_ptr<Account>>();
  for (const auto &account : accounts ? accounts->all() : none) {
    auto &store = account->store();
    const auto self = store.selfId();
    const auto *user = store.user(self);
    const auto &display = account->display();
    auto *row = adw_action_row_new();
    SetRowTitle(row, user ? Td::DisplayName(*user) : display.name);
    SetRowSubtitle(row, AccountSubtitle(display.phone, user ? user->username : display.username));
    adw_action_row_add_prefix(ADW_ACTION_ROW(row), MakeUserAvatar(store, self, 48));
    const auto slot = account->slot();
    if (&store == &_store) {
      _account = row;
      _phone = display.phone;
      adw_action_row_add_suffix(ADW_ACTION_ROW(row), gtk_image_new_from_icon_name("object-select-symbolic"));
    } else {
      gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
      adw_action_row_add_suffix(ADW_ACTION_ROW(row), gtk_image_new_from_icon_name("go-next-symbolic"));
      Connect<void(AdwActionRow *)>(row, "activated", [this, slot](AdwActionRow *) { _window.showAccount(slot); });
    }
    _accountRows[slot] = row;
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
  }
  if (accounts && accounts->canAdd()) {
    _addAccount = adw_button_row_new();
    SetRowTitle(_addAccount, Tr("lng_menu_add_account"));
    adw_button_row_set_start_icon_name(ADW_BUTTON_ROW(_addAccount), "list-add-symbolic");
    Connect<void(AdwButtonRow *)>(_addAccount, "activated", [](AdwButtonRow *) {
      if (const auto accounts = GetApp().accounts) accounts->add();
    });
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), _addAccount);
  }

  auto *saved = adw_button_row_new();
  SetRowTitle(saved, Tr("lng_saved_messages"));
  adw_button_row_set_start_icon_name(ADW_BUTTON_ROW(saved), "user-bookmarks-symbolic");
  Connect<void(AdwButtonRow *)>(saved, "activated", [this](AdwButtonRow *) {
    _store.client().request<api::chat>(api::make_object<api::createPrivateChat>(_store.selfId(), false), _lifetime,
                                       [this](api::chat &chat) { _window.openChat(chat.id_); },
                                       [](api::error &error) { ShowToast(error.message_); });
  });
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), saved);
  adw_preferences_page_add(ADW_PREFERENCES_PAGE(prefs), ADW_PREFERENCES_GROUP(group));
}

void SettingsView::buildNotifications(GtkWidget *prefs) {
  const auto &settings = Settings();
  auto *group = adw_preferences_group_new();
  adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), Tr("lng_settings_section_notify").c_str());
  addSwitch(group, "notify", Tr("lng_settings_desktop_notify"), settings.notify);
  addSwitch(group, "sound", Tr("lng_settings_sound_allowed"), settings.sound);
  addSwitch(group, "preview", Tr("contrail_settings_show_preview"), settings.preview);
  adw_preferences_page_add(ADW_PREFERENCES_PAGE(prefs), ADW_PREFERENCES_GROUP(group));
}

void SettingsView::buildPrivacy(GtkWidget *prefs) {
  auto *group = adw_preferences_group_new();
  adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), Escape(Tr("lng_settings_section_privacy")).c_str());

  auto *privacy = adw_action_row_new();
  SetRowTitle(privacy, Tr("lng_settings_privacy_title"));
  adw_action_row_add_prefix(ADW_ACTION_ROW(privacy), gtk_image_new_from_icon_name("security-high-symbolic"));
  adw_action_row_add_suffix(ADW_ACTION_ROW(privacy), gtk_image_new_from_icon_name("go-next-symbolic"));
  gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(privacy), TRUE);
  Connect<void(AdwActionRow *)>(privacy, "activated", [this](AdwActionRow *) { _window.openPrivacy(); });
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), privacy);

  auto *devices = adw_action_row_new();
  SetRowTitle(devices, Tr("lng_settings_sessions_title"));
  adw_action_row_add_prefix(ADW_ACTION_ROW(devices), gtk_image_new_from_icon_name("computer-symbolic"));
  adw_action_row_add_suffix(ADW_ACTION_ROW(devices), gtk_image_new_from_icon_name("go-next-symbolic"));
  gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(devices), TRUE);
  Connect<void(AdwActionRow *)>(devices, "activated", [this](AdwActionRow *) { _window.openDevices(); });
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), devices);

  adw_preferences_page_add(ADW_PREFERENCES_PAGE(prefs), ADW_PREFERENCES_GROUP(group));
}

// When the window is closed: quit, or keep receiving messages and calls (with a tray icon on a desktop).
void SettingsView::buildBackground(GtkWidget *prefs) {
  auto *group = adw_preferences_group_new();
  adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), Tr("lng_settings_window_close").c_str());
  addSwitch(group, "background", Tr("lng_settings_run_in_background"), Settings().background);
  adw_preferences_page_add(ADW_PREFERENCES_PAGE(prefs), ADW_PREFERENCES_GROUP(group));

  auto *network = adw_preferences_group_new();
  auto *proxy = adw_button_row_new();
  SetRowTitle(proxy, Tr("lng_proxy_settings"));
  adw_button_row_set_start_icon_name(ADW_BUTTON_ROW(proxy), "network-server-symbolic");
  Connect<void(AdwButtonRow *)>(proxy, "activated", [this](AdwButtonRow *) { _window.openProxy(); });
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(network), proxy);
  adw_preferences_page_add(ADW_PREFERENCES_PAGE(prefs), ADW_PREFERENCES_GROUP(network));
}

void SettingsView::buildOther(GtkWidget *prefs) {
  auto *group = adw_preferences_group_new();
  auto *about = adw_button_row_new();
  SetRowTitle(about, Tr("lng_menu_about") + " Contrail");
  adw_button_row_set_start_icon_name(ADW_BUTTON_ROW(about), "help-about-symbolic");
  Connect<void(AdwButtonRow *)>(about, "activated", [this](AdwButtonRow *) { _window.showAbout(); });
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), about);
  auto *logout = adw_button_row_new();
  SetRowTitle(logout, Tr("lng_settings_logout"));
  adw_button_row_set_start_icon_name(ADW_BUTTON_ROW(logout), "system-log-out-symbolic");
  gtk_widget_add_css_class(logout, "destructive-action");
  Connect<void(AdwButtonRow *)>(logout, "activated", [this](AdwButtonRow *) { ConfirmLogOut(_window.widget()); });
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), logout);
  adw_preferences_page_add(ADW_PREFERENCES_PAGE(prefs), ADW_PREFERENCES_GROUP(group));
}

GtkWidget *SettingsView::addSwitch(GtkWidget *group, const char *key, const std::string &title, bool value) {
  auto *row = adw_switch_row_new();
  SetRowTitle(row, title);
  adw_switch_row_set_active(ADW_SWITCH_ROW(row), value);
  Connect<void(GObject *, GParamSpec *)>(row, "notify::active", [this, key = std::string(key)](GObject *row, GParamSpec *) {
    switched(key, adw_switch_row_get_active(ADW_SWITCH_ROW(row)));
  });
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
  _switches[key] = row;
  return row;
}

void SettingsView::switched(const std::string &key, bool value) {
  auto settings = Settings();
  auto *field = SettingField(settings, key);
  if (!field || *field == value) return;
  *field = value;
  SetSettings(settings);
  syncSensitive();
  if (key == "background") _window.backgroundChanged();
  if (key == "notify" && _window.accounts()) _window.accounts()->notificationSettingsChanged();
}

// Sound and the text of a message mean nothing without notifications.
void SettingsView::syncSensitive() {
  const auto notify = Settings().notify;
  for (const auto *key : {"sound", "preview"}) {
    if (const auto it = _switches.find(key); it != _switches.end()) gtk_widget_set_sensitive(it->second, notify);
  }
}

void SettingsView::debugState() const {
  const auto &settings = Settings();
  auto accounts = std::string();
  for (const auto &[slot, row] : _accountRows) {
    accounts += (accounts.empty() ? "" : ";") + std::to_string(slot) + ":\"" + adw_preferences_row_get_title(ADW_PREFERENCES_ROW(row))
        + "\"" + (row == _account ? "*" : "");
  }
  g_message("settings: notify=%d sound=%d preview=%d background=%d account=\"%s\" phone=%s accounts=[%s] add=%d",
            int(settings.notify), int(settings.sound), int(settings.preview), int(settings.background),
            _account ? adw_preferences_row_get_title(ADW_PREFERENCES_ROW(_account)) : "",
            _phone.empty() ? "-" : _phone.c_str(), accounts.c_str(), int(_addAccount != nullptr));
}

void SettingsView::debugAccount(const std::string &what) {
  if (what == "add") {
    if (_addAccount) g_signal_emit_by_name(_addAccount, "activated");
    else g_message("settings: no Add Account");
    return;
  }
  const auto it = _accountRows.find(std::atoi(what.c_str()));
  if (it == _accountRows.end()) g_message("settings: no account %s", what.c_str());
  else if (it->second == _account) g_message("settings: account %s is the one shown", what.c_str());
  else g_signal_emit_by_name(it->second, "activated");
}

void SettingsView::debugSet(const std::string &key, bool value) {
  const auto it = _switches.find(key);
  if (it == _switches.end()) {
    g_message("settings: no switch %s", key.c_str());
    return;
  }
  adw_switch_row_set_active(ADW_SWITCH_ROW(it->second), value);
}

void ConfirmLogOut(GtkWidget *parent) {
  const auto slot = GetApp().accounts ? GetApp().accounts->activeSlot() : 0;
  auto *dialog = adw_alert_dialog_new(Tr("lng_sure_logout").c_str(), nullptr);
  // A call of this account would end without a word otherwise (UX-088).
  if (GetApp().accounts && GetApp().accounts->inCall(slot)) {
    adw_alert_dialog_set_body(ADW_ALERT_DIALOG(dialog), Tr("contrail_settings_logout_call_warning").c_str());
  }
  adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", Tr("lng_cancel").c_str(), "logout",
                                 Tr("lng_settings_logout").c_str(), nullptr);
  adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "logout", ADW_RESPONSE_DESTRUCTIVE);
  adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
  Connect<void(AdwAlertDialog *, const char *)>(dialog, "response", [slot](AdwAlertDialog *, const char *response) {
    const auto accounts = GetApp().accounts;
    if (g_strcmp0(response, "logout") == 0 && accounts) accounts->logOut(slot);
  });
  adw_dialog_present(ADW_DIALOG(dialog), parent);
}

}  // namespace Contrail
