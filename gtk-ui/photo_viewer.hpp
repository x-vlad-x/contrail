#pragma once

#include "td/store.hpp"

#include <gtk/gtk.h>

#include <cstdint>
#include <string>

namespace Contrail {

class ChatView;
class MainWindow;

// Fullscreen media from the open chat, with the gallery scoped to its topic where applicable.
void ShowPhotoViewer(ChatView &chat, const Td::api::message &message, const Td::api::photo &photo, bool sponsored);
// A tapped video plays here, the gallery around it. False when it can't (a secret or self-destructing one).
bool ShowVideoViewer(ChatView &chat, const Td::api::message &message, bool sponsored);
void ClosePhotoViewer(ChatView &chat);

// For the debug actions: "state" (the size shown, the zoom, the textures alive), "save", "close", or what zoom_view.hpp's
// ZoomViewDebug takes.
void PhotoViewerDebug(MainWindow &window, const std::string &action);

}  // namespace Contrail
