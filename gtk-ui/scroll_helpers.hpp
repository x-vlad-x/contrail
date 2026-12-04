#pragma once

#include <gtk/gtk.h>

#include "memory_trim.hpp"

#include <cmath>
#include <unordered_set>

namespace Contrail {

inline bool WidgetViewportY(GtkWidget *widget, GtkWidget *scroll, double &y) {
  const graphene_point_t zero = GRAPHENE_POINT_INIT_ZERO;
  graphene_point_t point;
  if (!gtk_widget_compute_point(widget, scroll, &zero, &point)) return false;
  y = point.y;
  return true;
}

inline bool ScrollWidgetToY(GtkWidget *widget, GtkWidget *scroll, GtkAdjustment *adjustment, double y) {
  double currentY = 0;
  if (!WidgetViewportY(widget, scroll, currentY)) return false;
  // compute_point() includes the viewport's scrolling transform: it is a visible coordinate,
  // not an absolute history offset. Add the current scroll value before positioning the row.
  gtk_adjustment_set_value(adjustment, gtk_adjustment_get_value(adjustment) + currentY - y);
  return true;
}

// Telling a tap from a scroll, as the phone apps do. Links, photos and buttons in messages react
// on release; GTK still delivers that release after a short flick that stayed under the scrolled
// window's drag threshold, or after a touch that only stopped a fling. The messages ask
// TapAllowed() before acting. The window feeds every press, motion and release here (capture
// phase, before the widgets under the finger see them).
struct TapState {
  double x = 0;
  double y = 0;
  bool pressed = false;
  bool moved = false;
  bool stoppedScroll = false;
};
inline TapState tapState;
inline gint64 lastListMotion = 0;
inline gint64 lastFlick = 0;  // When a finger last left after a drag, or a wheel or touchpad scrolled.
inline std::unordered_set<GdkEventSequence *> activeTouches;
constexpr auto kTapSlop = 10.;  // Logical pixels, Android's touch slop is 8dp.

// A scrolled list reports every position change: a press while it moves stops a fling, not a tap.
inline void NoteListMotion() {
  lastListMotion = g_get_monotonic_time();
  PostponeMemoryTrim();
}
inline bool ListMoving() {
  return lastListMotion && g_get_monotonic_time() - lastListMotion < 150 * 1000;
}
// A press stops a scroll only if the user set the list moving: photos coming in above the screen move it too, and a
// tap then is a tap. A fling lasts a few seconds at most.
inline bool FlingMoving() {
  return ListMoving() && lastFlick && g_get_monotonic_time() - lastFlick < 4 * G_USEC_PER_SEC;
}

inline void TrackTap(GdkEvent *event) {
  const auto listMoving = FlingMoving();
  const auto type = gdk_event_get_event_type(event);
  if (type == GDK_TOUCH_BEGIN) activeTouches.insert(gdk_event_get_event_sequence(event));
  if (type == GDK_TOUCH_END || type == GDK_TOUCH_CANCEL) activeTouches.erase(gdk_event_get_event_sequence(event));
  switch (type) {
    case GDK_TOUCH_BEGIN: case GDK_TOUCH_UPDATE: case GDK_TOUCH_END: case GDK_TOUCH_CANCEL:
    case GDK_BUTTON_PRESS: case GDK_BUTTON_RELEASE: case GDK_MOTION_NOTIFY:
    case GDK_SCROLL: case GDK_KEY_PRESS: case GDK_KEY_RELEASE:
      PostponeMemoryTrim();
      break;
    default: break;
  }
  double x = 0, y = 0;
  const auto hasPosition = gdk_event_get_position(event, &x, &y);
  if (type == GDK_TOUCH_BEGIN || type == GDK_BUTTON_PRESS) {
    tapState = {x, y, true, false, listMoving};
  } else if ((type == GDK_TOUCH_UPDATE || type == GDK_MOTION_NOTIFY) && tapState.pressed && hasPosition) {
    if (std::hypot(x - tapState.x, y - tapState.y) > kTapSlop) tapState.moved = true;
  } else if (type == GDK_TOUCH_END || type == GDK_TOUCH_CANCEL || type == GDK_BUTTON_RELEASE) {
    tapState.pressed = false;
    if (type == GDK_TOUCH_CANCEL || (hasPosition && std::hypot(x - tapState.x, y - tapState.y) > kTapSlop)) {
      tapState.moved = true;
    }
    if (tapState.moved) lastFlick = g_get_monotonic_time();
  } else if (type == GDK_KEY_PRESS) {
    tapState = {};
  } else if (type == GDK_SCROLL) {
    lastFlick = g_get_monotonic_time();
  }
}

inline bool TapAllowed() {
  return !tapState.moved && !tapState.stoppedScroll;
}

} // namespace Contrail
