#include "touch_actions.hpp"

#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>

namespace Contrail {
namespace {

constexpr auto kLock = 12.;
constexpr auto kCommit = 58.;
constexpr auto kEdge = 20.;
constexpr auto kSwipeData = "contrail-touch-swipe";

struct Swipe {
  std::function<bool(int)> allowed;
  std::function<void(int, bool)> preview;
  std::function<void(int)> committed;
  int direction = 0;
  bool armed = false;
  bool signalled = false;

  void reset() {
    if (direction) preview(0, false);
    direction = 0;
    armed = signalled = false;
  }
};

void AddMenuRows(GtkBox *box, GMenuModel *model, GActionGroup *actions, AdwDialog *dialog) {
  for (auto index = 0; index != g_menu_model_get_n_items(model); ++index) {
    if (auto *section = g_menu_model_get_item_link(model, index, G_MENU_LINK_SECTION)) {
      AddMenuRows(box, section, actions, dialog);
      g_object_unref(section);
      continue;
    }
    char *label = nullptr, *action = nullptr;
    g_menu_model_get_item_attribute(model, index, G_MENU_ATTRIBUTE_LABEL, "s", &label);
    g_menu_model_get_item_attribute(model, index, G_MENU_ATTRIBUTE_ACTION, "s", &action);
    if (label && action) {
      const auto detailed = std::string(action);
      const auto dot = detailed.find('.');
      const auto name = dot == std::string::npos ? detailed : detailed.substr(dot + 1);
      auto *button = gtk_button_new_with_label(label);
      gtk_widget_add_css_class(button, "flat");
      gtk_widget_add_css_class(button, "touch-menu-button");
      gtk_label_set_xalign(GTK_LABEL(gtk_button_get_child(GTK_BUTTON(button))), 0.);
      gtk_box_append(box, button);
      OnClicked(button, [dialog, actions, name] {
        const auto chosen = name;
        g_object_ref(actions);
        adw_dialog_close(dialog);
        g_action_group_activate_action(actions, chosen.c_str(), nullptr);
        g_object_unref(actions);
      });
    }
    g_free(label);
    g_free(action);
  }
}

}  // namespace

int HorizontalSwipe(double dx, double dy) {
  if (std::abs(dx) < kLock || std::abs(dx) <= std::abs(dy) * 1.35) return 0;
  return dx < 0. ? -1 : 1;
}

bool SwipeArmed(double dx, double dy) {
  return std::abs(dx) >= kCommit && HorizontalSwipe(dx, dy);
}

GtkGesture *AddTouchSwipe(GtkWidget *widget, std::function<bool(int)> allowed,
                          std::function<void(int, bool)> preview, std::function<void(int)> committed,
                          SignalConnections *connections, std::function<bool(double, double)> start) {
  auto *gesture = gtk_gesture_drag_new();
  gtk_gesture_single_set_touch_only(GTK_GESTURE_SINGLE(gesture), TRUE);
  if (start) gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(gesture), GTK_PHASE_CAPTURE);
  auto *swipe = AttachData(gesture, kSwipeData, std::make_unique<Swipe>(
      Swipe{std::move(allowed), std::move(preview), std::move(committed)}));
  const auto connect = [&]<typename Sig>(const char *name, auto callback) {
    if (connections) connections->connect<Sig>(gesture, name, std::move(callback));
    else Connect<Sig>(gesture, name, std::move(callback));
  };
  connect.template operator()<void(GtkGestureDrag *, double, double)>("drag-begin",
      [swipe, widget, start = std::move(start)](GtkGestureDrag *drag, double x, double y) {
        swipe->reset();
        auto *root = gtk_widget_get_root(widget);
        const auto point = graphene_point_t{float(x), float(y)};
        auto surface = graphene_point_t();
        // Leave the system and libadwaita's edge navigation space.
        if (!root ||
            !gtk_widget_compute_point(widget, GTK_WIDGET(root), &point, &surface) ||
            surface.x < kEdge || surface.x > gtk_widget_get_width(GTK_WIDGET(root)) - kEdge ||
            (start && !start(x, y))) {
          gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_DENIED);
        }
      });
  connect.template operator()<void(GtkGestureDrag *, double, double)>("drag-update",
      [swipe](GtkGestureDrag *drag, double dx, double dy) {
        if (!swipe->direction) {
          const auto direction = HorizontalSwipe(dx, dy);
          if (!direction) {
            if (std::abs(dy) >= kLock || std::abs(dx) >= kCommit) {
              gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_DENIED);
            }
            return;
          }
          if (!swipe->allowed(direction) || !gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_CLAIMED)) {
            gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_DENIED);
            return;
          }
          swipe->direction = direction;
        }
        swipe->armed = SwipeArmed(dx, dy) && HorizontalSwipe(dx, dy) == swipe->direction;
        if (swipe->armed && !swipe->signalled) {
          swipe->signalled = true;
          TriggerFeedback("button-pressed");
        }
        swipe->preview(swipe->direction, swipe->armed);
      });
  connect.template operator()<void(GtkGestureDrag *, double, double)>("drag-end",
      [swipe](GtkGestureDrag *, double dx, double dy) {
        const auto direction = swipe->direction;
        const auto commit = direction && SwipeArmed(dx, dy) && HorizontalSwipe(dx, dy) == direction;
        const auto action = swipe->committed;
        swipe->reset();
        if (commit) action(direction);
      });
  connect.template operator()<void(GtkGesture *, GdkEventSequence *)>("cancel",
      [swipe](GtkGesture *, GdkEventSequence *) { swipe->reset(); });
  gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(gesture));
  return gesture;
}

void CancelTouchSwipe(GtkGesture *gesture) {
  gtk_event_controller_reset(GTK_EVENT_CONTROLLER(gesture));
}

GtkWidget *AddSwipeHint(GtkOverlay *overlay) {
  auto *hint = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_add_css_class(hint, "swipe-hint");
  gtk_widget_set_valign(hint, GTK_ALIGN_CENTER);
  gtk_widget_set_can_target(hint, FALSE);
  gtk_widget_set_visible(hint, FALSE);
  gtk_box_append(GTK_BOX(hint), gtk_image_new());
  gtk_box_append(GTK_BOX(hint), gtk_label_new(nullptr));
  gtk_overlay_add_overlay(overlay, hint);
  return hint;
}

void ShowSwipeHint(GtkWidget *hint, int direction, bool armed, const char *icon, const char *label) {
  gtk_widget_set_visible(hint, direction != 0);
  if (!direction) return;
  gtk_widget_set_halign(hint, direction < 0 ? GTK_ALIGN_END : GTK_ALIGN_START);
  gtk_widget_set_opacity(hint, armed ? 1. : 0.65);
  auto *image = gtk_widget_get_first_child(hint);
  gtk_image_set_from_icon_name(GTK_IMAGE(image), icon);
  auto *text = gtk_widget_get_next_sibling(image);
  gtk_widget_set_visible(text, label != nullptr);
  gtk_label_set_text(GTK_LABEL(text), label ? label : "");
}

AdwDialog *MakeTouchMenu(GMenuModel *model, GActionGroup *actions, GtkWidget *extra) {
  auto *dialog = ADW_DIALOG(adw_dialog_new());
  adw_dialog_set_presentation_mode(dialog, ADW_DIALOG_BOTTOM_SHEET);
  adw_dialog_set_content_width(dialog, 400);
  g_object_set_data_full(G_OBJECT(dialog), "contrail-touch-menu-actions", g_object_ref(actions), g_object_unref);
  auto *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  SetMarginAll(content, 8);
  if (extra) {
    gtk_widget_set_halign(extra, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(content), extra);
  }
  auto *scroll = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 400);
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
  auto *rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  g_object_set_data(G_OBJECT(dialog), "contrail-touch-menu-rows", rows);
  AddMenuRows(GTK_BOX(rows), model, actions, dialog);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), rows);
  gtk_box_append(GTK_BOX(content), scroll);
  adw_dialog_set_child(dialog, content);
  return dialog;
}

void TouchMenuDebug(AdwDialog *dialog, const std::string &action) {
  auto *rows = dialog ? static_cast<GtkWidget *>(g_object_get_data(G_OBJECT(dialog), "contrail-touch-menu-rows")) : nullptr;
  if (action == "state") {
    auto labels = std::string();
    if (rows) {
      for (auto *row = gtk_widget_get_first_child(rows); row; row = gtk_widget_get_next_sibling(row)) {
        labels += std::string(" [") + gtk_button_get_label(GTK_BUTTON(row)) + "]";
      }
    }
    g_message("touch menu: open=%d%s", int(rows != nullptr), labels.c_str());
  } else if (rows && action == "close") {
    adw_dialog_close(dialog);
  } else if (rows && action.starts_with("pick ")) {
    const auto index = std::atoi(action.c_str() + 5);
    auto *row = gtk_widget_get_first_child(rows);
    for (auto i = 0; row && i < index; ++i) row = gtk_widget_get_next_sibling(row);
    if (row && index >= 0) g_signal_emit_by_name(row, "clicked");
  }
}

}  // namespace Contrail
