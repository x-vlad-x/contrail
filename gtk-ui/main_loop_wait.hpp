#pragma once

#include <glib.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <vector>

namespace Contrail {

// Waits on the main thread for work that finishes in callbacks of the main loop (a pactl command, WebRTC's final
// callback), with a hard deadline. A condition variable can't do that here: the callbacks need this thread. So
// the default main context runs in a loop of its own until `done` holds or the deadline passes. Nothing polls:
// whatever makes `done` true calls WakeMainLoopWaits() from a main loop callback, and the waits check again.
// It may nest (a wait inside a callback that runs during another wait). Main thread only. Returns done().
namespace details {
inline std::vector<GMainLoop *> &MainLoopWaits() {
  static auto loops = std::vector<GMainLoop *>();
  return loops;
}
}  // namespace details

inline void WakeMainLoopWaits() {
  for (auto *loop : details::MainLoopWaits()) g_main_loop_quit(loop);
}

inline bool WaitOnMainLoop(const std::function<bool()> &done, std::chrono::milliseconds timeout) {
  if (done()) return true;
  const auto deadline = g_get_monotonic_time() + std::chrono::microseconds(timeout).count();
  auto *loop = g_main_loop_new(nullptr, FALSE);
  auto &loops = details::MainLoopWaits();
  loops.push_back(loop);
  while (!done()) {
    const auto left = deadline - g_get_monotonic_time();
    if (left <= 0) break;
    // Rounded up: the loop ends at the deadline or later, never a little before it and around again.
    auto *timer = g_timeout_source_new(guint((left + 999) / 1000));
    g_source_set_callback(timer, +[](gpointer data) -> gboolean {
      g_main_loop_quit(static_cast<GMainLoop *>(data));
      return G_SOURCE_REMOVE;
    }, loop, nullptr);
    g_source_attach(timer, nullptr);
    g_main_loop_run(loop);
    g_source_destroy(timer);
    g_source_unref(timer);
  }
  loops.erase(std::find(loops.begin(), loops.end(), loop));
  g_main_loop_unref(loop);
  return done();
}

}  // namespace Contrail
