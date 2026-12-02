#pragma once

#include <gtk/gtk.h>

#include <functional>
#include <string>

namespace Contrail {

// A photo that can be zoomed (1x to 6x) and moved: pinch keeps the point between the fingers under
// them, a drag moves a zoomed photo within its edges, a double tap zooms to 2.5x around the tap and
// back, Ctrl+wheel zooms around the pointer. The photo is drawn scaled by the GPU, never re-laid out.
// See zoom_geometry.hpp for the arithmetic.
GtkWidget *ZoomViewNew();

// A new photo of `width` x `height` (its own size): the view starts from the whole photo.
void ZoomViewSetPhoto(GtkWidget *view, GdkTexture *texture, int width, int height);
// A better picture of the same photo (the full size after the thumbnail): the view stays where it is.
void ZoomViewSetTexture(GtkWidget *view, GdkTexture *texture);
void ZoomViewSetVideo(GtkWidget *view, GtkMediaStream *stream, int width, int height);
// A tap or a swipe on the fitted image belongs to the viewer; a zoomed image keeps its drag for panning.
// The photo follows the finger: sideways it pages when `canPage(1)` (newer) or `canPage(-1)` (older) says
// there is a photo that way, and `page` is called once it has slid there; up or down it dismisses, `fade`
// getting the background's and the panels' opacity on the way, and `dismiss` once it left the screen.
// `zoomed` tells when the photo goes past or back to its fitted size (to decode it at full size).
void ZoomViewSetNavigation(GtkWidget *view, std::function<void()> tap,
                           std::function<bool(int)> canPage = {},
                           std::function<void(int)> page = {},
                           std::function<void()> dismiss = {},
                           std::function<void(double, double)> fade = {},
                           std::function<void(bool)> zoomed = {});
// The pictures that come into view beside the photo while it is dragged sideways (nullptr: none ready).
void ZoomViewSetSurrounding(GtkWidget *view, GdkTexture *previous, GdkTexture *next);

// For the debug actions: the zoom view under `root`, and where it is (scale, the photo's rectangle, the
// point of the photo in the middle of the view, the texture's size).
GtkWidget *ZoomViewFind(GtkWidget *root);
std::string ZoomViewState(GtkWidget *view);
// What a finger or the mouse does, for the debug actions: "pinch SCALE" (around the middle), "pan DX DY",
// "double X Y" (a double tap there), "wheel DY" (Ctrl+wheel over the middle).
void ZoomViewDebug(GtkWidget *view, const std::string &action);

}  // namespace Contrail
