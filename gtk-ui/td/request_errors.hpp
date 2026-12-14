// What to tell the user about an error of a request that nothing else handled. Kept apart from the window so that
// tests can read it.
#pragma once

#include "td/client.hpp"
#include "td/strings.hpp"

#include <string>

namespace Contrail::Td {

// Empty when there is nothing to tell: Telegram asks clients not to show 406, 401 means the session has ended (the
// login says so), "Request aborted" comes for whatever was still asked when the client closed, and an edit that
// changes nothing (a live location stopped twice) is no failure.
[[nodiscard]] inline std::string RequestErrorText(int code, const std::string &message) {
  if (code == 406 || code == 401 || message == "Request aborted" || message == "MESSAGE_NOT_MODIFIED") return {};
  // TDLib waits out short floods by itself: what comes here is a long one, or a server's "Too Many Requests".
  if (const auto seconds = FloodWaitSeconds(message); seconds > 0 || code == 429) {
    if (!seconds) return Tr("lng_flood_error");
    const auto wait = seconds < 60 ? TrCount("lng_seconds", seconds)
        : seconds < 3600           ? TrCount("lng_minutes", (seconds + 59) / 60)
                                   : TrCount("lng_hours", (seconds + 3599) / 3600);
    return Tr("lng_flood_error") + " (" + wait + ")";
  }
  // TDLib waits for the network too: what still fails because of it is a request that timed out.
  if (code == -503 || message == "Timeout" || message == "Timeout expired" || message == "Request timeout exceeded") {
    return Tr("lng_connecting");
  }
  return message.empty() ? std::to_string(code) : message;
}

}  // namespace Contrail::Td
