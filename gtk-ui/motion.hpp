#pragma once

#include <adwaita.h>

namespace Contrail {

enum class Motion { Full, Reduced, Off };
[[nodiscard]] Motion MotionPreference(GtkWidget *widget);

// A visual translation leaves GTK's child allocation and hit area alone.
GtkWidget *MakeSlideBin(GtkWidget *child);
void SetSlideOffset(GtkWidget *bin, double x, double y);
void RevealWithFade(GtkWidget *revealer, bool revealed);

}  // namespace Contrail
