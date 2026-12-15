// What testing switches on: the debug actions on the session bus and the debug log (CONTRAIL_DEBUG=1, debug.cpp),
// the scripted transport (CONTRAIL_SCENARIO, td/scenario.cpp), calls only through Telegram's relays
// (CONTRAIL_CALL_RELAY=1, to test that path on a network where a direct connection would win). Only builds with
// CONTRAIL_TEST_HOOKS have them (gtk-ui/CMakeLists.txt); in the stable packages these variables do nothing.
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
inline bool CallRelayMode() {
  static const auto on = g_getenv("CONTRAIL_CALL_RELAY") != nullptr;
  return on;
}
#else
constexpr bool DebugMode() { return false; }
constexpr bool ScenarioMode() { return false; }
constexpr bool CallRelayMode() { return false; }
#endif

}  // namespace Contrail
