#include "zoom_view.hpp"

#include "zoom_geometry.hpp"
#include "gesture_velocity.hpp"
#include "motion.hpp"

#include <algorithm>

#include <cmath>
#include <utility>

namespace Contrail {
namespace {

struct ZoomData {
  GdkTexture *texture = nullptr;
  GtkMediaStream *video = nullptr;
  Zoom::Size image;
  Zoom::Size view;
  Zoom::State state;
  // A pinch going on: the state and the point between the fingers it started from.
  Zoom::State pinchStart;
  Zoom::Point pinchCenter;
  bool pinching = false;
  bool pinched = false;
  // A drag going on: how far it went already (it goes on with one finger after a pinch).
  Zoom::Point dragged;
  Zoom::Point slide;
  Zoom::Point pointer;
  bool navigating = false;
  GtkOrientation axis = GTK_ORIENTATION_HORIZONTAL;
  bool locked = false;
  bool settling = false;
  GestureVelocity velocity;
  AdwAnimation *settle = nullptr;
  // A dismiss going off the screen: the photo and the background fade out on the way.
  bool exiting = false;
  double exitFrom = 0.;
  double exitTo = 0.;
  double opacity = 1.;
  // A double tap's zoom or a zoomed photo's fling after the finger left.
  AdwAnimation *motion = nullptr;
  bool flinging = false;
  Zoom::State motionFrom;
  Zoom::State motionTo;
  Zoom::Point flingVelocity;
  GdkTexture *previous = nullptr;
  GdkTexture *next = nullptr;
  Zoom::Point firstTap;
  bool tapReleased = false;
  bool doubleTap = false;
  guint tapSource = 0;
  std::function<void()> tap;
  std::function<bool(int)> canPage;
  std::function<void(int)> page;
  std::function<void()> dismiss;
  std::function<void(double, double)> fade;
  std::function<void(bool)> zoomed;
};

}  // namespace
}  // namespace Contrail

struct _ContrailZoomView {
  GtkWidget parent_instance;
  Contrail::ZoomData *data;
};

G_DECLARE_FINAL_TYPE(ContrailZoomView, contrail_zoom_view, CONTRAIL, ZOOM_VIEW, GtkWidget)
G_DEFINE_FINAL_TYPE(ContrailZoomView, contrail_zoom_view, GTK_TYPE_WIDGET)

namespace Contrail {
namespace {

ZoomData &Data(GtkWidget *widget) {
  return *CONTRAIL_ZOOM_VIEW(widget)->data;
}

void Apply(GtkWidget *widget, const Zoom::State &state) {
  auto &data = Data(widget);
  const auto wasZoomed = data.state.scale > Zoom::kMinScale;
  data.state = Zoom::Clamp(state, data.image, data.view);
  if (data.zoomed && wasZoomed != (data.state.scale > Zoom::kMinScale)) {
    data.zoomed(data.state.scale > Zoom::kMinScale);
  }
  gtk_widget_queue_draw(widget);
}

Zoom::Point Center(GtkGesture *gesture) {
  double x = 0, y = 0;
  gtk_gesture_get_bounding_box_center(gesture, &x, &y);
  return {x, y};
}

void CancelTap(ZoomData &data) {
  if (data.tapSource) g_source_remove(std::exchange(data.tapSource, 0));
}

void StopAnimation(AdwAnimation *&animation) {
  if (!animation) return;
  adw_animation_pause(animation);
  g_clear_object(&animation);
}

// The background goes from 1 to 0.3 over the first 160 lp of a dismiss, the panels go within 48 lp.
void FadeFor(ZoomData &data, double dy) {
  if (data.fade) data.fade(1. - std::min(std::abs(dy) / 160., 1.) * .7, 1. - std::min(std::abs(dy) / 48., 1.));
}

void OnDone(AdwAnimation *animation, std::function<void()> done) {
  auto *closure = new std::function<void()>(std::move(done));
  g_signal_connect_data(animation, "done", G_CALLBACK(+[](AdwAnimation *, gpointer user) {
    // A copy: the call may drop the animation and with it this closure.
    const auto call = *static_cast<std::function<void()> *>(user);
    call();
  }), closure, +[](gpointer user, GClosure *) { delete static_cast<std::function<void()> *>(user); }, G_CONNECT_DEFAULT);
}

// After the finger left a page or dismiss drag: on to the neighbour, off the screen, or back (03 §6).
void Settle(GtkWidget *widget, bool commit = false, double speed = 0.) {
  auto &data = Data(widget);
  if (!data.locked) return;
  data.locked = false;
  const auto vertical = data.axis == GTK_ORIENTATION_VERTICAL;
  const auto offset = vertical ? data.slide.y : data.slide.x;
  const auto direction = offset < 0. ? -1 : 1;
  const auto motion = MotionPreference(widget);
  auto done = [widget, commit, vertical, direction] {
    auto &data = Data(widget);
    data.settling = data.exiting = false;
    data.slide = {};
    data.opacity = 1.;
    if (data.fade) data.fade(1., 1.);
    gtk_widget_queue_draw(widget);
    if (!commit) return;
    if (vertical) {
      if (const auto dismiss = data.dismiss) dismiss();
    } else {
      if (const auto page = data.page) page(-direction);
    }
  };
  // Reduced motion keeps only the dismiss fade; nothing slides.
  if (!offset || motion == Motion::Off || (motion == Motion::Reduced && (!commit || !vertical))) {
    done();
    return;
  }
  StopAnimation(data.settle);
  data.settling = true;
  auto *target = adw_callback_animation_target_new(+[](double value, gpointer user) {
    auto *widget = GTK_WIDGET(user);
    auto &data = Data(widget);
    if (data.axis == GTK_ORIENTATION_HORIZONTAL) {
      data.slide.x = value;
    } else if (MotionPreference(widget) == Motion::Reduced) {
      data.slide.y = 0.;
      data.opacity = 1. - value;
      if (data.fade) data.fade(1. - value, 0.);
    } else if (data.exiting) {
      data.slide.y = value;
      const auto left = 1. - std::clamp((value - data.exitFrom) / (data.exitTo - data.exitFrom), 0., 1.);
      data.opacity = left;
      if (data.fade) data.fade((1. - std::min(std::abs(data.exitFrom) / 160., 1.) * .7) * left, 0.);
    } else {
      data.slide.y = value;
      FadeFor(data, value);
    }
    gtk_widget_queue_draw(widget);
  }, widget, nullptr);
  if (commit && vertical) {
    // Off the screen in 200 ms, a little further for a faster flick.
    data.exiting = true;
    data.exitFrom = offset;
    data.exitTo = direction * (data.view.height + std::min(std::abs(speed) * .1, data.view.height));
    if (motion == Motion::Reduced) data.slide = {};
    data.settle = motion == Motion::Reduced
        ? adw_timed_animation_new(widget, 0., 1., 100, target)
        : adw_timed_animation_new(widget, offset, data.exitTo, 200, target);
  } else {
    // spring.page to the neighbour 24 lp away, spring.snap back (07 §2).
    const auto end = commit ? direction * (data.view.width + 24.) : 0.;
    data.settle = adw_spring_animation_new(widget, offset, end,
        adw_spring_params_new(1., commit ? .5 : 1., commit ? 500. : 1000.), target);
    adw_spring_animation_set_initial_velocity(ADW_SPRING_ANIMATION(data.settle), speed);
    adw_spring_animation_set_clamp(ADW_SPRING_ANIMATION(data.settle), TRUE);
  }
  OnDone(data.settle, std::move(done));
  adw_animation_play(data.settle);
}

// A double tap's zoom (spring.snap timing, 250 ms) or a zoomed photo's fling, both within the photo's edges.
void Animate(GtkWidget *widget, bool fling) {
  auto &data = Data(widget);
  StopAnimation(data.motion);
  data.flinging = fling;
  data.motionFrom = data.state;
  auto *target = adw_callback_animation_target_new(+[](double value, gpointer user) {
    auto *widget = GTK_WIDGET(user);
    auto &data = Data(widget);
    auto state = data.motionFrom;
    if (data.flinging) {
      // GTK's kinetic deceleration: the photo goes v·τ further in all, most of it at once.
      constexpr auto kTau = .325;
      const auto travelled = kTau * (1. - std::exp(-value / kTau));
      state.offset.x += data.flingVelocity.x * travelled;
      state.offset.y += data.flingVelocity.y * travelled;
    } else {
      state.scale += (data.motionTo.scale - state.scale) * value;
      state.offset.x += (data.motionTo.offset.x - state.offset.x) * value;
      state.offset.y += (data.motionTo.offset.y - state.offset.y) * value;
    }
    Apply(widget, state);
  }, widget, nullptr);
  data.motion = fling ? adw_timed_animation_new(widget, 0., 1.3, 1300, target)
                      : adw_timed_animation_new(widget, 0., 1., 250, target);
  adw_timed_animation_set_easing(ADW_TIMED_ANIMATION(data.motion), fling ? ADW_LINEAR : ADW_EASE_OUT_CUBIC);
  adw_animation_play(data.motion);
}

void ZoomTo(GtkWidget *widget, const Zoom::State &target) {
  auto &data = Data(widget);
  if (MotionPreference(widget) != Motion::Full) {
    StopAnimation(data.motion);
    Apply(widget, target);
    return;
  }
  data.motionTo = Zoom::Clamp(target, data.image, data.view);
  Animate(widget, false);
}

// The drag, apart from GTK's gesture so that the debug command goes through the same steps.
bool DragBegin(GtkWidget *widget, guint32 time) {
  auto &data = Data(widget);
  if (data.settling) return false;
  StopAnimation(data.motion);
  data.dragged = {};
  data.slide = {};
  data.locked = false;
  data.velocity.clear();
  data.velocity.add(time, 0., 0.);
  data.pinched = data.pinching;
  data.navigating = data.state.scale <= Zoom::kMinScale;
  return true;
}

void DragUpdate(GtkWidget *widget, double dx, double dy, guint32 time) {
  auto &data = Data(widget);
  const auto delta = Zoom::Point{dx - data.dragged.x, dy - data.dragged.y};
  data.dragged = {dx, dy};
  if (std::hypot(dx, dy) >= 6.) CancelTap(data);
  // While pinching the fingers move the photo already.
  if (data.pinching || data.settling) return;
  data.velocity.add(time, dx, dy);
  if (data.state.scale > Zoom::kMinScale) {
    Apply(widget, Zoom::Pan(data.state, delta, data.image, data.view));
    return;
  }
  if (!data.navigating || data.pinched || !data.page) return;
  if (!data.locked) {
    // 6 lp decide the axis, 2:1 (03 §6).
    if (std::abs(dx) >= 6. && std::abs(dx) >= std::abs(dy) * 2.) {
      data.axis = GTK_ORIENTATION_HORIZONTAL;
    } else if (std::abs(dy) >= 6. && std::abs(dy) >= std::abs(dx) * 2.) {
      data.axis = GTK_ORIENTATION_VERTICAL;
    } else {
      return;
    }
    data.locked = true;
  }
  if (data.axis == GTK_ORIENTATION_VERTICAL) {
    data.slide = {0., dy};
    FadeFor(data, dy);
  } else {
    // No neighbour that way: the photo resists.
    data.slide = {data.canPage && data.canPage(dx < 0. ? 1 : -1) ? dx : dx / 3., 0.};
  }
  gtk_widget_queue_draw(widget);
}

void DragEnd(GtkWidget *widget, double dx, double dy, guint32 time) {
  auto &data = Data(widget);
  if (data.pinched || data.pinching) {
    Settle(widget);
    return;
  }
  const auto [vx, vy] = data.velocity.at(time);
  if (!data.locked) {
    if (data.state.scale > Zoom::kMinScale && std::hypot(vx, vy) >= 100. && MotionPreference(widget) == Motion::Full) {
      data.flingVelocity = {vx, vy};
      Animate(widget, true);
    }
    return;
  }
  const auto vertical = data.axis == GTK_ORIENTATION_VERTICAL;
  const auto offset = vertical ? dy : dx;
  const auto speed = vertical ? vy : vx;
  const auto available = vertical || (data.canPage && data.canPage(offset < 0. ? 1 : -1));
  // Page: W/4, or 24 lp at 500 lp/s. Dismiss, up or down: 120 lp, or 24 lp at 700 lp/s.
  const auto commit = available && CommitSwipe(std::abs(offset) >= (vertical ? 120. : data.view.width / 4.),
      std::abs(offset), offset < 0. ? -speed : speed, 24., vertical ? 700. : 500.);
  Settle(widget, commit, speed);
}

guint32 EventTime(GtkGestureDrag *drag) {
  return gtk_event_controller_get_current_event_time(GTK_EVENT_CONTROLLER(drag));
}

void SetupGestures(GtkWidget *widget) {
  auto *pinch = gtk_gesture_zoom_new();
  g_signal_connect(pinch, "begin", G_CALLBACK((+[](GtkGesture *gesture, GdkEventSequence *, GtkWidget *widget) {
    auto &data = Data(widget);
    data.pinching = true;
    data.pinched = true;
    StopAnimation(data.motion);
    // A second finger ends a page or dismiss drag where it is.
    if (data.locked) Settle(widget);
    CancelTap(data);
    data.pinchStart = data.state;
    data.pinchCenter = Center(gesture);
  })), widget);
  g_signal_connect(pinch, "scale-changed", G_CALLBACK((+[](GtkGestureZoom *gesture, double scale, GtkWidget *widget) {
    auto &data = Data(widget);
    if (!data.pinching) return;
    Apply(widget, Zoom::Pinch(data.pinchStart, data.pinchCenter, scale, Center(GTK_GESTURE(gesture)), data.image,
                              data.view));
  })), widget);
  g_signal_connect(pinch, "end", G_CALLBACK((+[](GtkGesture *, GdkEventSequence *, GtkWidget *widget) {
    Data(widget).pinching = false;
  })), widget);
  g_signal_connect(pinch, "cancel", G_CALLBACK((+[](GtkGesture *, GdkEventSequence *, GtkWidget *widget) {
    Data(widget).pinching = false;
  })), widget);
  gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(pinch));

  // Moving a zoomed photo, or paging and dismissing a fitted one. A second finger turns the drag into a pinch.
  auto *drag = gtk_gesture_drag_new();
  g_signal_connect(drag, "drag-begin", G_CALLBACK((+[](GtkGestureDrag *drag, double, double, GtkWidget *widget) {
    if (!DragBegin(widget, EventTime(drag))) gtk_gesture_set_state(GTK_GESTURE(drag), GTK_EVENT_SEQUENCE_DENIED);
  })), widget);
  g_signal_connect(drag, "drag-update", G_CALLBACK((+[](GtkGestureDrag *drag, double dx, double dy, GtkWidget *widget) {
    DragUpdate(widget, dx, dy, EventTime(drag));
  })), widget);
  g_signal_connect(drag, "drag-end", G_CALLBACK((+[](GtkGestureDrag *drag, double dx, double dy, GtkWidget *widget) {
    DragEnd(widget, dx, dy, EventTime(drag));
  })), widget);
  g_signal_connect(drag, "cancel", G_CALLBACK((+[](GtkGesture *, GdkEventSequence *, GtkWidget *widget) {
    Settle(widget);
  })), widget);
  gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(drag));
  gtk_gesture_group(GTK_GESTURE(pinch), GTK_GESTURE(drag));

  // Taps of its own: a second press within 300 ms and 24 lp zooms (GTK checks no distance for touch), a
  // single tap toggles the panels 290 ms after its press rather than after the double-click time from release.
  auto *click = gtk_gesture_click_new();
  g_signal_connect(click, "pressed", G_CALLBACK((+[](GtkGestureClick *, int, double x, double y, GtkWidget *widget) {
    auto &data = Data(widget);
    if (data.settling || data.pinching) return;
    data.doubleTap = data.tapSource && data.tapReleased && std::hypot(x - data.firstTap.x, y - data.firstTap.y) <= 24.;
    if (data.doubleTap) {
      CancelTap(data);
      return;
    }
    if (data.tapSource && data.tapReleased) {
      CancelTap(data);
      if (const auto tap = data.tap) tap();
    }
    data.firstTap = {x, y};
    data.tapReleased = false;
    data.tapSource = g_timeout_add_once(290, +[](gpointer widget) {
      auto &current = Data(GTK_WIDGET(widget));
      current.tapSource = 0;
      if (current.tapReleased && current.tap) {
        const auto tap = current.tap;
        tap();
      }
    }, widget);
  })), widget);
  g_signal_connect(click, "released", G_CALLBACK((+[](GtkGestureClick *, int, double x, double y, GtkWidget *widget) {
    auto &data = Data(widget);
    if (data.pinched || data.settling || std::hypot(data.dragged.x, data.dragged.y) >= 6.) return;
    if (std::exchange(data.doubleTap, false)) {
      ZoomTo(widget, Zoom::DoubleTap(data.state, {x, y}, data.image, data.view));
    } else {
      data.tapReleased = true;
    }
  })), widget);
  gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(click));

  // With a mouse: Ctrl+wheel (or a touchpad's pinch, sent as one) zooms around the pointer.
  auto *motion = gtk_event_controller_motion_new();
  g_signal_connect(motion, "motion", G_CALLBACK((+[](GtkEventControllerMotion *, double x, double y, GtkWidget *widget) {
    Data(widget).pointer = {x, y};
  })), widget);
  gtk_widget_add_controller(widget, motion);
  auto *scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
  g_signal_connect(scroll, "scroll", G_CALLBACK((+[](GtkEventControllerScroll *controller, double, double dy, GtkWidget *widget) -> gboolean {
    const auto state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(controller));
    if (!(state & GDK_CONTROL_MASK)) return FALSE;
    auto &data = Data(widget);
    const auto anchor = Zoom::ImagePointAt(data.state, data.image, data.view, data.pointer);
    Apply(widget, Zoom::Place(data.state.scale * std::pow(1.15, -dy), anchor, data.pointer, data.image, data.view));
    return TRUE;
  })), widget);
  gtk_widget_add_controller(widget, scroll);
}

}  // namespace

GtkWidget *ZoomViewNew() {
  return GTK_WIDGET(g_object_new(contrail_zoom_view_get_type(), nullptr));
}

void ZoomViewSetPhoto(GtkWidget *view, GdkTexture *texture, int width, int height) {
  auto &data = Data(view);
  if (data.video) {
    g_signal_handlers_disconnect_by_data(data.video, view);
    gtk_media_stream_pause(data.video);
    g_clear_object(&data.video);
  }
  g_set_object(&data.texture, texture);
  data.image = {double(std::max(width, 1)), double(std::max(height, 1))};
  data.state = Zoom::State();
  data.slide = {};
  data.locked = data.settling = data.exiting = false;
  data.opacity = 1.;
  StopAnimation(data.settle);
  StopAnimation(data.motion);
  if (data.fade) data.fade(1., 1.);
  gtk_widget_queue_draw(view);
}

void ZoomViewSetVideo(GtkWidget *view, GtkMediaStream *stream, int width, int height) {
  ZoomViewSetPhoto(view, nullptr, width, height);
  auto &data = Data(view);
  data.video = GTK_MEDIA_STREAM(g_object_ref(stream));
  g_signal_connect_swapped(stream, "invalidate-contents", G_CALLBACK(gtk_widget_queue_draw), view);
  gtk_widget_queue_draw(view);
}

void ZoomViewSetNavigation(GtkWidget *view, std::function<void()> tap,
                           std::function<bool(int)> canPage, std::function<void(int)> page,
                           std::function<void()> dismiss, std::function<void(double, double)> fade,
                           std::function<void(bool)> zoomed) {
  auto &data = Data(view);
  CancelTap(data);
  data.tap = std::move(tap);
  data.canPage = std::move(canPage);
  data.page = std::move(page);
  data.dismiss = std::move(dismiss);
  data.fade = std::move(fade);
  data.zoomed = std::move(zoomed);
}

void ZoomViewSetSurrounding(GtkWidget *view, GdkTexture *previous, GdkTexture *next) {
  auto &data = Data(view);
  g_set_object(&data.previous, previous);
  g_set_object(&data.next, next);
  gtk_widget_queue_draw(view);
}

void ZoomViewSetTexture(GtkWidget *view, GdkTexture *texture) {
  g_set_object(&Data(view).texture, texture);
  gtk_widget_queue_draw(view);
}

GtkWidget *ZoomViewFind(GtkWidget *root) {
  if (!root) return nullptr;
  if (G_TYPE_CHECK_INSTANCE_TYPE(root, contrail_zoom_view_get_type())) return root;
  for (auto *child = gtk_widget_get_first_child(root); child; child = gtk_widget_get_next_sibling(child)) {
    if (auto *found = ZoomViewFind(child)) return found;
  }
  return nullptr;
}

std::string ZoomViewState(GtkWidget *view) {
  const auto &data = Data(view);
  const auto rect = Zoom::Displayed(data.state, data.image, data.view);
  const auto middle = Zoom::ImagePointAt(data.state, data.image, data.view, {data.view.width / 2., data.view.height / 2.});
  // With a point whatever the locale says: the tests read it.
  const auto number = [](double value, const char *format) {
    char buffer[G_ASCII_DTOSTR_BUF_SIZE];
    return std::string(g_ascii_formatd(buffer, sizeof(buffer), format, value));
  };
  return "scale=" + number(data.state.scale, "%.3f") + " photo=" + number(rect.x, "%.1f") + "," + number(rect.y, "%.1f")
      + " " + number(rect.width, "%.1f") + "x" + number(rect.height, "%.1f") + " view=" + number(data.view.width, "%.0f")
      + "x" + number(data.view.height, "%.0f") + " middle=" + number(middle.x, "%.4f") + "," + number(middle.y, "%.4f")
      + " texture=" + std::to_string(data.texture ? gdk_texture_get_width(data.texture) : 0) + "x"
      + std::to_string(data.texture ? gdk_texture_get_height(data.texture) : 0);
}

void ZoomViewDebug(GtkWidget *view, const std::string &action) {
  auto &data = Data(view);
  const auto middle = Zoom::Point{data.view.width / 2., data.view.height / 2.};
  // The numbers with a point, whatever the locale.
  const auto gap = action.find(' ');
  const auto name = action.substr(0, gap);
  const char *rest = gap == std::string::npos ? nullptr : action.c_str() + gap + 1;
  char *end = nullptr;
  const auto a = rest ? g_ascii_strtod(rest, &end) : 0.;
  const auto has = rest && end != rest;
  const auto b = has ? g_ascii_strtod(end, nullptr) : 0.;
  const auto is = [&](const char *what) { return has && name == what; };
  if (is("pinch")) {
    Apply(view, Zoom::Pinch(data.state, middle, a, middle, data.image, data.view));
  } else if (is("pan")) {
    Apply(view, Zoom::Pan(data.state, {a, b}, data.image, data.view));
  } else if (is("double")) {
    Apply(view, Zoom::DoubleTap(data.state, {a, b}, data.image, data.view));
  } else if (is("drag")) {
    // drag DX DY MS: a finger moving evenly by DX, DY over MS milliseconds, then let go.
    char *last = nullptr;
    g_ascii_strtod(end, &last);
    const auto ms = std::max(g_ascii_strtod(last, nullptr), 16.);
    const auto steps = std::max(int(ms / 8.), 2);
    const auto from = guint32(g_get_monotonic_time() / 1000);
    if (!DragBegin(view, from)) return;
    for (auto i = 1; i <= steps; ++i) {
      DragUpdate(view, a * i / steps, b * i / steps, from + guint32(ms * i / steps));
    }
    DragEnd(view, a, b, from + guint32(ms));
  } else if (is("wheel")) {
    const auto anchor = Zoom::ImagePointAt(data.state, data.image, data.view, middle);
    Apply(view, Zoom::Place(data.state.scale * std::pow(1.15, -a), anchor, middle, data.image, data.view));
  }
}

}  // namespace Contrail

static void contrail_zoom_view_snapshot(GtkWidget *widget, GtkSnapshot *snapshot) {
  const auto &data = Contrail::Data(widget);
  if (data.slide.x) {
    auto *neighbor = data.slide.x < 0. ? data.next : data.previous;
    if (neighbor) {
      const auto image = Contrail::Zoom::Size{double(gdk_texture_get_width(neighbor)), double(gdk_texture_get_height(neighbor))};
      const auto rect = Contrail::Zoom::Displayed({}, image, data.view);
      const auto origin = data.slide.x + (data.slide.x < 0. ? 1. : -1.) * (data.view.width + 24.);
      const auto bounds = graphene_rect_t{{float(rect.x + origin), float(rect.y)}, {float(rect.width), float(rect.height)}};
      gtk_snapshot_append_scaled_texture(snapshot, neighbor, GSK_SCALING_FILTER_TRILINEAR, &bounds);
    }
  }
  if (!data.texture && !data.video) return;
  const auto fading = data.opacity < 1.;
  if (fading) gtk_snapshot_push_opacity(snapshot, std::max(data.opacity, 0.));
  const auto rect = Contrail::Zoom::Displayed(data.state, data.image, data.view);
  const auto start = graphene_point_t{float(rect.x + data.slide.x), float(rect.y + data.slide.y)};
  const auto bounds = graphene_rect_t{start, {float(rect.width), float(rect.height)}};
  // Mipmapped: a 2560 px photo shown small stays sharp, without shimmering while it is zoomed.
  if (data.texture) {
    gtk_snapshot_append_scaled_texture(snapshot, data.texture, GSK_SCALING_FILTER_TRILINEAR, &bounds);
  } else {
    gtk_snapshot_save(snapshot);
    gtk_snapshot_translate(snapshot, &start);
    gdk_paintable_snapshot(GDK_PAINTABLE(data.video), snapshot, rect.width, rect.height);
    gtk_snapshot_restore(snapshot);
  }
  if (fading) gtk_snapshot_pop(snapshot);
}

static void contrail_zoom_view_size_allocate(GtkWidget *widget, int width, int height, int) {
  auto &data = Contrail::Data(widget);
  const auto size = Contrail::Zoom::Size{double(width), double(height)};
  if (size.width != data.view.width || size.height != data.view.height) {
    data.state = Contrail::Zoom::Resize(data.state, data.image, data.view, size);
    data.view = size;
  }
}

static void contrail_zoom_view_measure(GtkWidget *, GtkOrientation, int, int *minimum, int *natural, int *, int *) {
  *minimum = *natural = 0;
}

static void contrail_zoom_view_finalize(GObject *object) {
  auto *self = CONTRAIL_ZOOM_VIEW(object);
  Contrail::CancelTap(*self->data);
  if (self->data->video) {
    g_signal_handlers_disconnect_by_data(self->data->video, object);
    gtk_media_stream_pause(self->data->video);
    g_clear_object(&self->data->video);
  }
  Contrail::StopAnimation(self->data->settle);
  Contrail::StopAnimation(self->data->motion);
  g_clear_object(&self->data->previous);
  g_clear_object(&self->data->next);
  g_clear_object(&self->data->texture);
  delete self->data;
  G_OBJECT_CLASS(contrail_zoom_view_parent_class)->finalize(object);
}

static void contrail_zoom_view_class_init(ContrailZoomViewClass *klass) {
  G_OBJECT_CLASS(klass)->finalize = contrail_zoom_view_finalize;
  auto *widget = GTK_WIDGET_CLASS(klass);
  widget->snapshot = contrail_zoom_view_snapshot;
  widget->size_allocate = contrail_zoom_view_size_allocate;
  widget->measure = contrail_zoom_view_measure;
  gtk_widget_class_set_css_name(widget, "zoom-view");
}

static void contrail_zoom_view_init(ContrailZoomView *self) {
  self->data = new Contrail::ZoomData();
  auto *widget = GTK_WIDGET(self);
  gtk_widget_set_overflow(widget, GTK_OVERFLOW_HIDDEN);
  gtk_widget_set_hexpand(widget, TRUE);
  gtk_widget_set_vexpand(widget, TRUE);
  Contrail::SetupGestures(widget);
}
