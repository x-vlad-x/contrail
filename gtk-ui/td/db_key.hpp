// Local database encryption key: kept in the system keyring (Secret portal in Flatpak, Freedesktop Secret Service
// otherwise) and derived per database mode so the raw keyring secret never goes straight to TDLib.
#pragma once

#include <functional>
#include <string>

namespace Contrail::Td {

void ClearSensitive(std::string &value);

struct DatabaseKey {
  enum class State {
    None,    // No keyring service is available: new or legacy databases open unencrypted.
    Ready,   // 32-byte key in `bytes`.
    Locked,  // Keyring exists, but stayed locked or the user cancelled unlocking it.
  };

  State state = State::None;
  std::string bytes;

  DatabaseKey() = default;
  DatabaseKey(State state, std::string bytes) : state(state), bytes(std::move(bytes)) {}
  DatabaseKey(const DatabaseKey &) = default;
  DatabaseKey &operator=(const DatabaseKey &) = default;
  DatabaseKey(DatabaseKey &&other) noexcept : state(other.state), bytes(std::move(other.bytes)) {
    other.state = State::None;
    ClearSensitive(other.bytes);
  }
  DatabaseKey &operator=(DatabaseKey &&other) noexcept {
    if (this != &other) {
      ClearSensitive(bytes);
      state = other.state;
      bytes = std::move(other.bytes);
      other.state = State::None;
      ClearSensitive(other.bytes);
    }
    return *this;
  }
  ~DatabaseKey() { ClearSensitive(bytes); }
};

// Derives a 32-byte TDLib database key from `master` using HMAC-SHA256. Empty if `master` is empty.
[[nodiscard]] std::string DeriveDatabaseKey(const std::string &master, bool testDc);
[[nodiscard]] std::string EncodeHexKey(const std::string &raw);
[[nodiscard]] std::string DecodeHexKey(const std::string &hex);

// Resolves the database key asynchronously on the main loop. Coalesces concurrent callers and caches non-locked
// outcomes for the process lifetime unless `fresh` is true.
void ResolveDatabaseKey(std::function<void(DatabaseKey)> done, bool fresh = false);
void ClearCachedDatabaseKey();

}  // namespace Contrail::Td
