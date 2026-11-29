#pragma once

#include "app.hpp"

#include <functional>

namespace Contrail {

// 0 leaves the gesture to the list. Negative is leftward, positive is rightward.
[[nodiscard]] int HorizontalSwipe(double dx, double dy);
[[nodiscard]] bool SwipeArmed(double dx, double dy);

// The preview is told about an eligible horizontal drag and reset before the action is run.
// Keep the handlers with the view if its widgets may outlive it during a transition.
GtkGesture *AddTouchSwipe(GtkWidget *widget, std::function<bool(int)> allowed,
                          std::function<void(int, bool)> preview, std::function<void(int)> committed,
                          SignalConnections *connections = nullptr, std::function<bool(double, double)> start = {});
void CancelTouchSwipe(GtkGesture *gesture);

GtkWidget *AddSwipeHint(GtkOverlay *overlay);
void ShowSwipeHint(GtkWidget *hint, int direction, bool armed, const char *icon, const char *label = nullptr);

// The same actions as a pointer-triggered popover, presented within reach of a thumb.
AdwDialog *MakeTouchMenu(GMenuModel *model, GActionGroup *actions, GtkWidget *extra = nullptr);
void TouchMenuDebug(AdwDialog *dialog, const std::string &action);

}  // namespace Contrail
