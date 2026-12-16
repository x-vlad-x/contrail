#include "update_bar.hpp"

#include "app.hpp"
#include "td/strings.hpp"
#include "updates.hpp"

#include <string>

namespace Contrail {

UpdateBar::UpdateBar() {
  auto *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_add_css_class(box, "update-bar");
  _label = gtk_label_new("");
  gtk_label_set_wrap(GTK_LABEL(_label), TRUE);
  gtk_label_set_wrap_mode(GTK_LABEL(_label), PANGO_WRAP_WORD_CHAR);
  gtk_label_set_xalign(GTK_LABEL(_label), 0);
  gtk_widget_set_hexpand(_label, TRUE);
  gtk_box_append(GTK_BOX(box), _label);
  _button = gtk_button_new();
  gtk_widget_add_css_class(_button, "suggested-action");
  gtk_widget_add_css_class(_button, "pill");
  gtk_widget_set_valign(_button, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(box), _button);
  const auto close = Tr("lng_close");
  _close = MakeIconButton("window-close-symbolic", close.c_str(), "flat");
  gtk_widget_add_css_class(_close, "circular");
  gtk_widget_set_valign(_close, GTK_ALIGN_CENTER);
  gtk_accessible_update_property(GTK_ACCESSIBLE(_close), GTK_ACCESSIBLE_PROPERTY_LABEL, close.c_str(), -1);
  gtk_box_append(GTK_BOX(box), _close);
  _revealer = gtk_revealer_new();
  gtk_revealer_set_transition_type(GTK_REVEALER(_revealer), GTK_REVEALER_TRANSITION_TYPE_SLIDE_UP);
  gtk_revealer_set_child(GTK_REVEALER(_revealer), box);
  // Hidden, it takes no room under the list: not even the bar's own edge.
  gtk_widget_set_visible(_revealer, FALSE);
  g_signal_connect(_revealer, "notify::child-revealed", G_CALLBACK(+[](GtkRevealer *revealer, GParamSpec *, gpointer) {
    if (!gtk_revealer_get_reveal_child(revealer) && !gtk_revealer_get_child_revealed(revealer)) {
      gtk_widget_set_visible(GTK_WIDGET(revealer), FALSE);
    }
  }), nullptr);
  // The page holds it; this object may go first (ChatList's page outlives it in a navigation animation).
  g_object_ref_sink(_revealer);
  // The buttons go to UpdateWatch, which lives as long as the process: nothing here is needed by then.
  OnClicked(_button, [] { UpdateWatch::Instance().act(); });
  OnClicked(_close, [] { UpdateWatch::Instance().dismiss(); });
  _watch = UpdateWatch::Instance().watch([this] { refresh(); });
  refresh();
}

UpdateBar::~UpdateBar() {
  _watch.reset();
  g_object_unref(_revealer);
}

void UpdateBar::refresh() {
  const auto &view = UpdateWatch::Instance().view();
  using UpdateCheck::Notice;
  std::string text;
  auto button = view.button;
  if (view.installing) {
    text = Tr("lng_settings_downloading_update", {{"progress", std::to_string(view.progress < 0 ? 0 : view.progress) + "%"}});
    button = false;
  } else if (view.denied) {
    // Flatpak keeps a "no" and asks no more: the button only tries again once it is allowed there.
    text = Tr("contrail_update_not_allowed");
  } else if (view.failed) {
    text = Tr("contrail_update_failed");
  } else if (view.notice == Notice::Installed) {
    text = Tr("lng_settings_update_ready");
  } else if (view.notice == Notice::Available) {
    text = Tr(view.systemUpdates ? "contrail_update_available_system" : "contrail_update_available",
              {{"app", kAppName}});
  }
  gtk_label_set_text(GTK_LABEL(_label), text.c_str());
  gtk_button_set_label(GTK_BUTTON(_button),
                       Tr(view.notice == Notice::Installed ? "lng_settings_restart_now" : "lng_menu_update").c_str());
  gtk_widget_set_visible(_button, button);
  // An update started is told to its end (a failure too): not closed meanwhile.
  gtk_widget_set_visible(_close, !view.installing);
  const auto shown = view.shown && view.notice != Notice::None;
  if (shown) gtk_widget_set_visible(_revealer, TRUE);
  gtk_revealer_set_reveal_child(GTK_REVEALER(_revealer), shown);
}

#ifdef CONTRAIL_TEST_HOOKS
void UpdateBar::debugState() const {
  const auto &view = UpdateWatch::Instance().view();
  const char *notice = view.notice == UpdateCheck::Notice::Installed   ? "installed"
                       : view.notice == UpdateCheck::Notice::Available ? "available"
                                                                       : "none";
  g_message("update: notice=%s shown=%d installing=%d progress=%d failed=%d denied=%d text=\"%s\" button=\"%s\" running=%s",
            notice, int(gtk_revealer_get_reveal_child(GTK_REVEALER(_revealer))), int(view.installing), view.progress,
            int(view.failed), int(view.denied), gtk_label_get_text(GTK_LABEL(_label)),
            gtk_widget_get_visible(_button) ? gtk_button_get_label(GTK_BUTTON(_button)) : "",
            UpdateWatch::Instance().runningVersion().c_str());
}

void UpdateBar::debugTap() const {
  if (gtk_widget_get_visible(_button) && gtk_revealer_get_reveal_child(GTK_REVEALER(_revealer))) {
    gtk_widget_activate(_button);
  }
}

void UpdateBar::debugDismiss() const {
  if (gtk_revealer_get_reveal_child(GTK_REVEALER(_revealer))) gtk_widget_activate(_close);
}
#endif

}  // namespace Contrail
