#pragma once

#include <adwaita.h>

namespace Contrail {

enum class Motion { Full, Reduced, Off };
[[nodiscard]] Motion MotionPreference(GtkWidget *widget);

// A visual translation leaves GTK's child allocation and hit area alone.
GtkWidget *MakeSlideBin(GtkWidget *child);
void SetSlideOffset(GtkWidget *bin, double x, double y);
// A bar that fades in and out without animating its size. GTK's crossfading revealer keeps its child's size while
// hidden, so this one is taken out of the layout once faded out, and starts so.
[[nodiscard]] GtkWidget *MakeFadeRevealer(GtkWidget *child);
void RevealWithFade(GtkWidget *revealer, bool revealed);

}  // namespace Contrail
