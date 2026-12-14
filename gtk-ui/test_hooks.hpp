// What testing switches on: the debug actions on the session bus and the debug log (CONTRAIL_DEBUG=1, debug.cpp),
// the scripted transport (CONTRAIL_SCENARIO, td/scenario.cpp). Only builds with CONTRAIL_TEST_HOOKS have them
// (gtk-ui/CMakeLists.txt); in the stable packages these variables do nothing.
#pragma once

#include <glib.h>

namespace Contrail {

#ifdef CONTRAIL_TEST_HOOKS
inline bool DebugMode() {
  static const auto on = g_getenv("CONTRAIL_DEBUG") != nullptr;
  return on;
}
// Not kept: the tests change it as they go.
inline bool ScenarioMode() { return g_getenv("CONTRAIL_SCENARIO") != nullptr; }
#else
constexpr bool DebugMode() { return false; }
constexpr bool ScenarioMode() { return false; }
#endif

}  // namespace Contrail
