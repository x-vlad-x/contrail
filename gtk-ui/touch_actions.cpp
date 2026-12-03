#include "touch_actions.hpp"

#include "gesture_velocity.hpp"
#include "motion.hpp"

#include <algorithm>

#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>

namespace Contrail {
namespace {

constexpr auto kLock = 6.;
constexpr auto kEdge = 20.;
constexpr auto kSwipeData = "contrail-touch-swipe";

double ArmDistance(SwipeKind kind, int width) {
  return kind == SwipeKind::Reply ? 46. : std::max(96., width / 4.);
}

struct Swipe {
  GtkWidget *surface;
  SwipeKind kind;
  std::function<bool(int)> allowed;
  std::function<void(int, bool, double)> preview;
  std::function<void(int)> committed;
  std::function<bool(int)> slideOut;
  GestureVelocity velocity;
  AdwAnimation *settle = nullptr;
  int direction = 0;
  bool tracking = false;
  bool armed = false;
  double origin = 0.;
  double offset = 0.;

  ~Swipe() { stopAnimation(); }

  void stopAnimation() {
    if (settle) {
      adw_animation_pause(settle);
      g_clear_object(&settle);
    }
  }

  void reset() {
    stopAnimation();
    if (std::exchange(direction, 0)) preview(0, false, 0.);
    tracking = armed = false;
    origin = offset = 0.;
    velocity.clear();
  }

  void move(double dx, bool haptic) {
    const auto distance = std::max(0., direction * (dx - origin));
    const auto threshold = ArmDistance(kind, gtk_widget_get_width(surface));
    if (armed && distance < threshold - 8.) armed = false;
    if (!armed && distance >= threshold) {
      armed = true;
      if (haptic) TriggerFeedback("button-pressed");
    }
    const auto band = kind == SwipeKind::Reply ? 40. : 60.;
    const auto excess = std::max(distance - threshold, 0.);
    const auto visual = MotionPreference(surface) == Motion::Full
        ? std::min(distance, threshold) + band * excess / (excess + band)
        : std::min(distance, threshold + band);
    offset = direction * (kind == SwipeKind::Reply ? std::min(visual, 96.) : visual);
    preview(direction, armed, offset);
  }

  void finish(bool commit, double speed) {
    if (!tracking) return;
    tracking = false;
    const auto chosen = direction;
    const auto action = committed;
    const auto leaving = commit && slideOut && slideOut(chosen);
    if (!offset || MotionPreference(surface) != Motion::Full) {
      reset();
      if (commit) action(chosen);
      return;
    }
    stopAnimation();
    auto *target = adw_callback_animation_target_new(+[](double value, gpointer data) {
      auto &self = *static_cast<Swipe *>(data);
      self.preview(self.direction, self.armed, value);
    }, this, nullptr);
    const auto end = leaving ? chosen * gtk_widget_get_width(surface) : 0.;
    settle = adw_spring_animation_new(surface, offset, end, adw_spring_params_new(1., 1., 1000.), target);
    adw_spring_animation_set_initial_velocity(ADW_SPRING_ANIMATION(settle), speed);
    adw_spring_animation_set_clamp(ADW_SPRING_ANIMATION(settle), TRUE);
    Connect<void(AdwAnimation *)>(settle, "done", [this, leaving, action, chosen](AdwAnimation *) {
      direction = 0;
      armed = false;
      offset = 0.;
      preview(0, false, 0.);
      if (leaving) action(chosen);
    });
    adw_animation_play(settle);
    if (commit && !leaving) action(chosen);
  }
};

guint32 EventTime(GtkGestureDrag *drag) {
  return gtk_event_controller_get_current_event_time(GTK_EVENT_CONTROLLER(drag));
}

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
  if (std::abs(dx) < kLock || std::abs(dx) < std::abs(dy) * 2.) return 0;
  return dx < 0. ? -1 : 1;
}

bool SwipeArmed(double dx, double dy, SwipeKind kind, int width) {
  return std::abs(dx) - kLock >= ArmDistance(kind, width) && HorizontalSwipe(dx, dy);
}

int LogicalSwipeDirection(GtkWidget *widget, int direction) {
  return gtk_widget_get_direction(widget) == GTK_TEXT_DIR_RTL ? -direction : direction;
}

GtkGesture *AddTouchSwipe(GtkWidget *widget, SwipeKind kind, std::function<bool(int)> allowed,
                          std::function<void(int, bool, double)> preview, std::function<void(int)> committed,
                          SignalConnections &connections, std::function<bool(double, double)> start,
                          std::function<bool(int)> slideOut) {
  auto *gesture = gtk_gesture_drag_new();
  gtk_gesture_single_set_touch_only(GTK_GESTURE_SINGLE(gesture), TRUE);
  gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(gesture), GTK_PHASE_CAPTURE);
  auto *swipe = AttachData(gesture, kSwipeData, std::unique_ptr<Swipe>(new Swipe{
      widget, kind, std::move(allowed), std::move(preview), std::move(committed), std::move(slideOut), {}}));
  connections.connect<void(GtkGestureDrag *, double, double)>(gesture, "drag-begin",
      [swipe, widget, start = std::move(start)](GtkGestureDrag *drag, double x, double y) {
        swipe->reset();
        auto *root = gtk_widget_get_root(widget);
        const auto point = GRAPHENE_POINT_INIT(float(x), float(y));
        graphene_point_t surface;
        // Leave the system and libadwaita's edge navigation space.
        if (!root || !gtk_widget_compute_point(widget, GTK_WIDGET(root), &point, &surface) ||
            surface.x < kEdge || surface.x > gtk_widget_get_width(GTK_WIDGET(root)) - kEdge ||
            !start(x, y)) {
          gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_DENIED);
          return;
        }
        swipe->velocity.add(EventTime(drag), 0., 0.);
      });
  connections.connect<void(GtkGestureDrag *, double, double)>(gesture, "drag-update",
      [swipe](GtkGestureDrag *drag, double dx, double dy) {
        swipe->velocity.add(EventTime(drag), dx, dy);
        if (!swipe->tracking) {
          if (std::max(std::abs(dx), std::abs(dy)) < kLock) return;
          const auto direction = HorizontalSwipe(dx, dy);
          if (!direction || !swipe->allowed(direction) ||
              !gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_CLAIMED)) {
            gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_DENIED);
            return;
          }
          swipe->direction = direction;
          swipe->tracking = true;
          // Even if the first delivered motion crosses the lock point by several pixels, keep their movement.
          swipe->origin = direction * kLock;
        }
        swipe->move(dx, true);
      });
  connections.connect<void(GtkGestureDrag *, double, double)>(gesture, "drag-end",
      [swipe](GtkGestureDrag *drag, double dx, double) {
        if (!swipe->tracking) return;
        const auto speed = swipe->velocity.at(EventTime(drag)).first;
        swipe->move(dx, true);
        const auto distance = std::max(0., swipe->direction * (dx - swipe->origin));
        const auto reply = swipe->kind == SwipeKind::Reply;
        const auto commit = CommitSwipe(swipe->armed, distance, swipe->direction * speed,
                                        reply ? 24. : 32., reply ? 500. : 800.);
        swipe->finish(commit, speed);
      });
  connections.connect<void(GtkGesture *, GdkEventSequence *)>(gesture, "cancel",
      [swipe](GtkGesture *, GdkEventSequence *) { swipe->finish(false, 0.); });
  gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(gesture));
  return gesture;
}

void CancelTouchSwipe(GtkGesture *gesture) {
  if (!gesture) return;
  auto *swipe = static_cast<Swipe *>(g_object_get_data(G_OBJECT(gesture), kSwipeData));
  if (swipe) swipe->reset();
  gtk_event_controller_reset(GTK_EVENT_CONTROLLER(gesture));
}

GtkWidget *AddSwipeHint(GtkOverlay *overlay, GtkAlign align) {
  auto *hint = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_add_css_class(hint, "swipe-hint");
  gtk_widget_set_halign(hint, align);
  gtk_widget_set_valign(hint, GTK_ALIGN_CENTER);
  gtk_widget_set_can_target(hint, FALSE);
  gtk_widget_set_opacity(hint, 0.);
  // Hidden while no swipe moves it: GTK leaves hidden widgets out of every restyle, and a restyle reaches each
  // row's hint (a touch on the list restyles the rows under it).
  gtk_widget_set_visible(hint, FALSE);
  gtk_box_append(GTK_BOX(hint), gtk_image_new());
  gtk_box_append(GTK_BOX(hint), gtk_label_new(nullptr));
  gtk_overlay_add_overlay(overlay, hint);
  return hint;
}

void ShowSwipeHint(GtkWidget *hint, double progress, bool armed, const char *icon, const char *label) {
  const auto opacity = armed ? 1. : std::clamp(progress, 0., 1.) * 0.8;
  gtk_widget_set_opacity(hint, opacity);
  gtk_widget_set_visible(hint, opacity > 0.);
  if (!icon || (!progress && !armed)) return;
  auto *image = GTK_IMAGE(gtk_widget_get_first_child(hint));
  if (g_strcmp0(gtk_image_get_icon_name(image), icon) != 0) gtk_image_set_from_icon_name(image, icon);
  auto *text = GTK_LABEL(gtk_widget_get_next_sibling(GTK_WIDGET(image)));
  if (g_strcmp0(gtk_label_get_text(text), label ? label : "") != 0) gtk_label_set_text(text, label ? label : "");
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
