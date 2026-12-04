#pragma once

#include "app.hpp"

#include <functional>

namespace Contrail {

// 0 leaves the gesture to the list. Negative is leftward, positive is rightward.
[[nodiscard]] int HorizontalSwipe(double dx, double dy);
[[nodiscard]] int LogicalSwipeDirection(GtkWidget *widget, int direction);
enum class SwipeKind { Reply, Chat };
[[nodiscard]] bool SwipeArmed(double dx, double dy, SwipeKind kind, int width = 0);

// The preview gets the signed visual offset. A slide-out delays its action until the row is offscreen.
// Keep the handlers with the view if its widgets may outlive it during a transition.
GtkGesture *AddTouchSwipe(GtkWidget *widget, SwipeKind kind, std::function<bool(int)> allowed,
                          std::function<void(int, bool, double)> preview, std::function<void(int)> committed,
                          SignalConnections &connections, std::function<bool(double, double)> start,
                          std::function<bool(int)> slideOut = {});
void CancelTouchSwipe(GtkGesture *gesture);

GtkWidget *AddSwipeHint(GtkOverlay *overlay, GtkAlign align);
void ShowSwipeHint(GtkWidget *hint, double progress, bool armed, const char *icon, const char *label = nullptr);

// The same actions as a pointer-triggered popover, presented within reach of a thumb.
AdwDialog *MakeTouchMenu(GMenuModel *model, GActionGroup *actions, GtkWidget *extra = nullptr);
void TouchMenuDebug(AdwDialog *dialog, const std::string &action);

}  // namespace Contrail
