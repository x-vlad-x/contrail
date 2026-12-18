#include "devices.hpp"

#include "td/strings.hpp"

#include <algorithm>
#include <string>

namespace Contrail {
namespace {

void AddInfoRow(GtkWidget *group, const std::string &title, const std::string &value) {
  if (value.empty()) return;
  auto *row = adw_action_row_new();
  SetRowTitle(row, title);
  SetRowSubtitle(row, value);
  gtk_widget_add_css_class(row, "property");
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
}

void ClearGroupRows(GtkWidget *group, std::vector<GtkWidget *> &rows) {
  for (auto *row : rows) adw_preferences_group_remove(ADW_PREFERENCES_GROUP(group), row);
  rows.clear();
}

}  // namespace

DevicesView::DevicesView(Td::Store &store) : _store(store), _model(store.client()) {
  auto *view = adw_toolbar_view_new();
  auto *header = adw_header_bar_new();
  _refresh = MakeIconButton("view-refresh-symbolic", Tr("lng_settings_sessions_title").c_str(), "flat");
  gtk_widget_add_css_class(_refresh, "touch-target");
  _connections.clicked(_refresh, [this] { reload(); });
  adw_header_bar_pack_end(ADW_HEADER_BAR(header), _refresh);
  adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), header);

  auto *prefs = adw_preferences_page_new();
  adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), prefs);

  _currentGroup = adw_preferences_group_new();
  adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(_currentGroup), Escape(Tr("lng_sessions_header")).c_str());
  _terminateAllRow = adw_button_row_new();
  SetRowTitle(_terminateAllRow, Tr("lng_sessions_terminate_all"));
  adw_button_row_set_start_icon_name(ADW_BUTTON_ROW(_terminateAllRow), "user-trash-symbolic");
  gtk_widget_add_css_class(_terminateAllRow, "destructive-action");
  gtk_widget_set_visible(_terminateAllRow, FALSE);
  _connections.connect<void(AdwButtonRow *)>(_terminateAllRow, "activated",
                                             [this](AdwButtonRow *) { confirmTerminateAll(); });
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(_currentGroup), _terminateAllRow);
  adw_preferences_page_add(ADW_PREFERENCES_PAGE(prefs), ADW_PREFERENCES_GROUP(_currentGroup));

  _incompleteGroup = adw_preferences_group_new();
  adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(_incompleteGroup),
                                  Escape(Tr("lng_sessions_incomplete")).c_str());
  adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(_incompleteGroup),
                                        Escape(Tr("lng_sessions_incomplete_about")).c_str());
  gtk_widget_set_visible(_incompleteGroup, FALSE);
  adw_preferences_page_add(ADW_PREFERENCES_PAGE(prefs), ADW_PREFERENCES_GROUP(_incompleteGroup));

  _otherGroup = adw_preferences_group_new();
  adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(_otherGroup), Escape(Tr("lng_sessions_other_header")).c_str());
  adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(_otherGroup),
                                        Escape(Tr("lng_sessions_other_desc")).c_str());
  adw_preferences_page_add(ADW_PREFERENCES_PAGE(prefs), ADW_PREFERENCES_GROUP(_otherGroup));

  auto *ttlGroup = adw_preferences_group_new();
  adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(ttlGroup),
                                  Escape(Tr("lng_settings_terminate_title")).c_str());
  adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(ttlGroup),
                                        Escape(Tr("lng_self_destruct_sessions_description")).c_str());
  _ttlRow = adw_combo_row_new();
  SetRowTitle(_ttlRow, Tr("lng_settings_terminate_if"));
  _connections.connect<void(GObject *, GParamSpec *)>(_ttlRow, "notify::selected", [this](GObject *row, GParamSpec *) {
    if (_syncing) return;
    const auto selected = adw_combo_row_get_selected(ADW_COMBO_ROW(row));
    if (selected < _ttlOptions.size()) {
      _model.setInactiveTtl(_ttlOptions[selected]);
    }
  });
  adw_preferences_group_add(ADW_PREFERENCES_GROUP(ttlGroup), _ttlRow);
  adw_preferences_page_add(ADW_PREFERENCES_PAGE(prefs), ADW_PREFERENCES_GROUP(ttlGroup));

  _page = adw_navigation_page_new(view, Tr("lng_settings_sessions_title").c_str());
  adw_navigation_page_set_tag(_page, "devices");
  g_object_ref_sink(_page);

  _model.setChanged([this] { rebuild(); });
  rebuild();
  reload();
}

DevicesView::~DevicesView() {
  if (_detailSource) g_source_remove(_detailSource);
  _detailConnections.clear();
  if (_detail) {
    adw_dialog_force_close(_detail);
    g_object_unref(_detail);
    _detail = nullptr;
  }
  _rowConnections.clear();
  _connections.clear();
  g_object_unref(_page);
}

void DevicesView::reload() {
  _model.load();
}

void DevicesView::rebuild() {
  const auto &snapshot = _model.snapshot();
  _rowConnections.clear();
  ClearGroupRows(_currentGroup, _currentRows);
  ClearGroupRows(_incompleteGroup, _incompleteRows);
  ClearGroupRows(_otherGroup, _otherRows);

  if (snapshot.current) {
    auto *row = makeSessionRow(*snapshot.current, false);
    g_object_ref(_terminateAllRow);
    adw_preferences_group_remove(ADW_PREFERENCES_GROUP(_currentGroup), _terminateAllRow);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(_currentGroup), row);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(_currentGroup), _terminateAllRow);
    g_object_unref(_terminateAllRow);
    _currentRows.push_back(row);
  }
  const auto hasOther = !snapshot.incomplete.empty() || !snapshot.others.empty();
  gtk_widget_set_visible(_terminateAllRow, hasOther);
  gtk_widget_set_sensitive(_terminateAllRow, snapshot.loaded && !snapshot.busy);
  gtk_widget_set_sensitive(_refresh, !snapshot.busy);

  gtk_widget_set_visible(_incompleteGroup, !snapshot.incomplete.empty());
  for (const auto &session : snapshot.incomplete) {
    auto *row = makeSessionRow(session, true);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(_incompleteGroup), row);
    _incompleteRows.push_back(row);
  }

  for (const auto &session : snapshot.others) {
    auto *row = makeSessionRow(session, true);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(_otherGroup), row);
    _otherRows.push_back(row);
  }

  rebuildTtl();
}

void DevicesView::rebuildTtl() {
  const auto &snapshot = _model.snapshot();
  _syncing = true;
  const auto options = Td::StandardInactiveTtlOptions(snapshot.inactiveTtlDays);
  if (options != _ttlOptions) {
    _ttlOptions = options;
    auto labels = std::vector<std::string>();
    labels.reserve(_ttlOptions.size());
    auto pointers = std::vector<const char *>();
    pointers.reserve(_ttlOptions.size() + 1);
    for (const auto days : _ttlOptions) {
      labels.push_back(Td::FormatInactiveSessionTtl(days));
      pointers.push_back(labels.back().c_str());
    }
    pointers.push_back(nullptr);
    auto *model = gtk_string_list_new(pointers.data());
    adw_combo_row_set_model(ADW_COMBO_ROW(_ttlRow), G_LIST_MODEL(model));
    g_object_unref(model);
  }
  if (const auto it = std::ranges::find(_ttlOptions, snapshot.inactiveTtlDays); it != _ttlOptions.end()) {
    adw_combo_row_set_selected(ADW_COMBO_ROW(_ttlRow), guint(std::distance(_ttlOptions.begin(), it)));
  }
  gtk_widget_set_sensitive(_ttlRow, snapshot.loaded && !snapshot.busy);
  _syncing = false;
}

GtkWidget *DevicesView::makeSessionRow(const Td::SessionInfo &session, bool removable) {
  auto *row = adw_action_row_new();
  SetRowTitle(row, Td::SessionTitle(session));
  SetRowSubtitle(row, Td::SessionSubtitle(session));
  auto *icon = gtk_image_new_from_icon_name(Td::SessionDeviceIcon(session.deviceTypeId));
  gtk_widget_set_valign(icon, GTK_ALIGN_CENTER);
  adw_action_row_add_prefix(ADW_ACTION_ROW(row), icon);
  gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
  _rowConnections.connect<void(AdwActionRow *)>(row, "activated", [this, session](AdwActionRow *) {
    openDetail(session);
  });
  if (removable) {
    auto *terminate = MakeIconButton("user-trash-symbolic", Tr("lng_sessions_terminate").c_str(), "flat");
    gtk_widget_add_css_class(terminate, "touch-target");
    gtk_widget_set_valign(terminate, GTK_ALIGN_CENTER);
    gtk_widget_set_sensitive(terminate, !_model.snapshot().busy);
    _rowConnections.clicked(terminate, [this, session] { confirmTerminateOne(session); });
    adw_action_row_add_suffix(ADW_ACTION_ROW(row), terminate);
  }
  return row;
}

void DevicesView::openDetail(const Td::SessionInfo &session) {
  if (_detail || !gtk_widget_get_root(GTK_WIDGET(_page))) return;
  _detail = adw_dialog_new();
  g_object_ref_sink(_detail);
  adw_dialog_set_title(_detail, Td::SessionTitle(session).c_str());
  adw_dialog_set_content_width(_detail, 400);

  auto *view = adw_toolbar_view_new();
  adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), adw_header_bar_new());
  auto *page = adw_preferences_page_new();

  auto *info = adw_preferences_group_new();
  adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(info), Escape(Tr("lng_sessions_info")).c_str());
  adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(info), Escape(Tr("lng_sessions_location_about")).c_str());
  AddInfoRow(info, Tr("lng_sessions_application"), Td::SessionAppText(session));
  AddInfoRow(info, Tr("lng_sessions_system"), Td::SessionSystemText(session));
  AddInfoRow(info, Tr("lng_sessions_ip"), session.ipAddress);
  AddInfoRow(info, Tr("lng_sessions_location"), session.location);
  adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), ADW_PREFERENCES_GROUP(info));

  if (!session.isCurrent) {
    auto *actions = adw_preferences_group_new();
    if (session.isUnconfirmed) {
      auto *confirm = adw_button_row_new();
      SetRowTitle(confirm, Tr("lng_unconfirmed_auth_confirm"));
      gtk_widget_add_css_class(confirm, "suggested-action");
      _detailConnections.connect<void(AdwButtonRow *)>(confirm, "activated", [this, id = session.id](AdwButtonRow *) {
        if (_detail) adw_dialog_close(_detail);
        _model.confirmSession(id);
      });
      adw_preferences_group_add(ADW_PREFERENCES_GROUP(actions), confirm);
    }
    auto *terminate = adw_button_row_new();
    SetRowTitle(terminate, Tr("lng_sessions_terminate"));
    gtk_widget_add_css_class(terminate, "destructive-action");
    _detailConnections.connect<void(AdwButtonRow *)>(terminate, "activated", [this, session](AdwButtonRow *) {
      if (_detail) adw_dialog_close(_detail);
      confirmTerminateOne(session);
    });
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(actions), terminate);
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), ADW_PREFERENCES_GROUP(actions));
  }

  adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), page);
  adw_dialog_set_child(_detail, view);
  _detailConnections.connect<void(AdwDialog *)>(_detail, "closed", [this](AdwDialog *) { detailClosed(); });
  adw_dialog_present(_detail, GTK_WIDGET(_page));
}

void DevicesView::detailClosed() {
  if (_detailSource) return;
  _detailSource = g_idle_add_once(+[](gpointer data) {
    auto *self = static_cast<DevicesView *>(data);
    self->_detailSource = 0;
    self->_detailConnections.clear();
    if (self->_detail) {
      g_object_unref(self->_detail);
      self->_detail = nullptr;
    }
  }, this);
}

void DevicesView::confirmTerminateOne(const Td::SessionInfo &session) {
  if (session.isCurrent || !gtk_widget_get_root(GTK_WIDGET(_page))) return;
  const auto body = Td::SessionTitle(session) + "\n" + Tr("lng_settings_reset_one_sure");
  auto *dialog = adw_alert_dialog_new(Tr("lng_sessions_terminate").c_str(), body.c_str());
  adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", Tr("lng_cancel").c_str(), "terminate",
                                 Tr("lng_settings_reset_button").c_str(), nullptr);
  adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "terminate", ADW_RESPONSE_DESTRUCTIVE);
  adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
  Connect<void(AdwAlertDialog *, const char *)>(
      dialog, "response", [this, weak = std::weak_ptr<void>(_alive), id = session.id](AdwAlertDialog *,
                                                                                      const char *response) {
        if (!weak.expired() && g_strcmp0(response, "terminate") == 0) {
          _model.terminateSession(id);
        }
      });
  adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(_page));
}

void DevicesView::confirmTerminateAll() {
  if (!gtk_widget_get_root(GTK_WIDGET(_page))) return;
  auto *dialog = adw_alert_dialog_new(Tr("lng_sessions_terminate_all").c_str(),
                                      Tr("lng_sessions_terminate_all_about").c_str());
  adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", Tr("lng_cancel").c_str(), "terminate",
                                 Tr("lng_settings_reset_button").c_str(), nullptr);
  adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "terminate", ADW_RESPONSE_DESTRUCTIVE);
  adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
  Connect<void(AdwAlertDialog *, const char *)>(
      dialog, "response", [this, weak = std::weak_ptr<void>(_alive)](AdwAlertDialog *, const char *response) {
        if (!weak.expired() && g_strcmp0(response, "terminate") == 0) {
          _model.terminateAllOtherSessions();
        }
      });
  adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(_page));
}

void DevicesView::debugState() const {
  const auto &snapshot = _model.snapshot();
  const auto formatList = [](const std::vector<Td::SessionInfo> &sessions) {
    auto out = std::string();
    for (std::size_t i = 0; i != sessions.size(); ++i) {
      if (i) out += ";";
      out += std::to_string(i) + ":\"" + Td::SessionTitle(sessions[i]) + "\"";
      if (sessions[i].isUnconfirmed) out += "(unconfirmed)";
      if (sessions[i].isPasswordPending) out += "(pending)";
    }
    return out;
  };
  g_message("devices: loaded=%d ttl=%d current=\"%s\" incomplete=[%s] others=[%s]",
            int(snapshot.loaded), int(snapshot.inactiveTtlDays),
            snapshot.current ? Td::SessionTitle(*snapshot.current).c_str() : "",
            formatList(snapshot.incomplete).c_str(), formatList(snapshot.others).c_str());
}

void DevicesView::debugDetail(int index) {
  const auto &snapshot = _model.snapshot();
  if (index == -1 && snapshot.current) {
    openDetail(*snapshot.current);
  } else if (index >= 0 && std::size_t(index) < snapshot.others.size()) {
    openDetail(snapshot.others[std::size_t(index)]);
  } else {
    g_message("devices: no session %d", index);
  }
}

void DevicesView::debugConfirm(int index) {
  const auto &snapshot = _model.snapshot();
  if (index >= 0 && std::size_t(index) < snapshot.others.size()) {
    if (_detail) adw_dialog_close(_detail);
    _model.confirmSession(snapshot.others[std::size_t(index)].id);
  } else {
    g_message("devices: no session %d", index);
  }
}

void DevicesView::debugTerminate(int index) {
  const auto &snapshot = _model.snapshot();
  if (index >= 0 && std::size_t(index) < snapshot.others.size()) {
    confirmTerminateOne(snapshot.others[std::size_t(index)]);
  } else {
    g_message("devices: no session %d", index);
  }
}

void DevicesView::debugTerminateAll() {
  confirmTerminateAll();
}

void DevicesView::debugTtl(int days) {
  const auto it = std::ranges::find(_ttlOptions, days);
  if (it == _ttlOptions.end()) {
    g_message("devices: no ttl %d", days);
    return;
  }
  adw_combo_row_set_selected(ADW_COMBO_ROW(_ttlRow), guint(std::distance(_ttlOptions.begin(), it)));
}

}  // namespace Contrail
