#include "zoom_view.hpp"

#include "zoom_geometry.hpp"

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
  guint tapSource = 0;
  std::function<void()> tap;
  std::function<void(double, double)> swipe;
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
  data.state = Zoom::Clamp(state, data.image, data.view);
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

void SetupGestures(GtkWidget *widget) {
  auto *pinch = gtk_gesture_zoom_new();
  g_signal_connect(pinch, "begin", G_CALLBACK((+[](GtkGesture *gesture, GdkEventSequence *, GtkWidget *widget) {
    auto &data = Data(widget);
    data.pinching = true;
    data.pinched = true;
    data.slide = {};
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

  // Moving a zoomed photo. A second finger turns the drag into a pinch.
  auto *drag = gtk_gesture_drag_new();
  g_signal_connect(drag, "drag-begin", G_CALLBACK((+[](GtkGestureDrag *, double, double, GtkWidget *widget) {
    auto &data = Data(widget);
    data.dragged = {};
    data.slide = {};
    data.pinched = data.pinching;
    data.navigating = data.state.scale <= Zoom::kMinScale;
  })), widget);
  g_signal_connect(drag, "drag-update", G_CALLBACK((+[](GtkGestureDrag *, double dx, double dy, GtkWidget *widget) {
    auto &data = Data(widget);
    const auto delta = Zoom::Point{dx - data.dragged.x, dy - data.dragged.y};
    data.dragged = {dx, dy};
    if (std::hypot(dx, dy) > 10.) CancelTap(data);
    // While pinching the fingers move the photo already.
    if (data.pinching) return;
    if (data.state.scale > Zoom::kMinScale) {
      Apply(widget, Zoom::Pan(data.state, delta, data.image, data.view));
    } else if (data.navigating && !data.pinched && data.swipe) {
      const auto horizontal = std::abs(dx) > std::abs(dy) * 1.2;
      data.slide = horizontal ? Zoom::Point{dx, 0.} : Zoom::Point{0., std::max(dy, 0.)};
      gtk_widget_queue_draw(widget);
    }
  })), widget);
  g_signal_connect(drag, "drag-end", G_CALLBACK((+[](GtkGestureDrag *, double dx, double dy, GtkWidget *widget) {
    auto &data = Data(widget);
    data.slide = {};
    gtk_widget_queue_draw(widget);
    if (data.navigating && !data.pinched && data.state.scale <= Zoom::kMinScale && data.swipe) {
      const auto swipe = data.swipe;
      swipe(dx, dy);
    }
  })), widget);
  g_signal_connect(drag, "cancel", G_CALLBACK((+[](GtkGesture *, GdkEventSequence *, GtkWidget *widget) {
    Data(widget).slide = {};
    gtk_widget_queue_draw(widget);
  })), widget);
  gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(drag));
  gtk_gesture_group(GTK_GESTURE(pinch), GTK_GESTURE(drag));

  auto *click = gtk_gesture_click_new();
  g_signal_connect(click, "pressed", G_CALLBACK((+[](GtkGestureClick *, int count, double x, double y, GtkWidget *widget) {
    if (count != 2) return;
    auto &data = Data(widget);
    CancelTap(data);
    Apply(widget, Zoom::DoubleTap(data.state, {x, y}, data.image, data.view));
  })), widget);
  g_signal_connect(click, "released", G_CALLBACK((+[](GtkGestureClick *, int count, double, double, GtkWidget *widget) {
    auto &data = Data(widget);
    if (count != 1 || !data.tap || data.pinched || std::hypot(data.dragged.x, data.dragged.y) > 10.) return;
    CancelTap(data);
    guint doubleClickTime = 250;
    g_object_get(gtk_widget_get_settings(widget), "gtk-double-click-time", &doubleClickTime, nullptr);
    data.tapSource = g_timeout_add_once(doubleClickTime, +[](gpointer widget) {
      auto &current = Data(GTK_WIDGET(widget));
      current.tapSource = 0;
      if (const auto tap = current.tap) tap();
    }, widget);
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
  gtk_widget_queue_draw(view);
}

void ZoomViewSetVideo(GtkWidget *view, GtkMediaStream *stream, int width, int height) {
  ZoomViewSetPhoto(view, nullptr, width, height);
  auto &data = Data(view);
  data.video = GTK_MEDIA_STREAM(g_object_ref(stream));
  g_signal_connect_swapped(stream, "invalidate-contents", G_CALLBACK(gtk_widget_queue_draw), view);
  gtk_widget_queue_draw(view);
}

void ZoomViewSetNavigation(GtkWidget *view, std::function<void()> tap, std::function<void(double, double)> swipe) {
  auto &data = Data(view);
  CancelTap(data);
  data.tap = std::move(tap);
  data.swipe = std::move(swipe);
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
  } else if (is("wheel")) {
    const auto anchor = Zoom::ImagePointAt(data.state, data.image, data.view, middle);
    Apply(view, Zoom::Place(data.state.scale * std::pow(1.15, -a), anchor, middle, data.image, data.view));
  }
}

}  // namespace Contrail

static void contrail_zoom_view_snapshot(GtkWidget *widget, GtkSnapshot *snapshot) {
  const auto &data = Contrail::Data(widget);
  if (!data.texture && !data.video) return;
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
