// One TDLib client from start to close: its parameters, options and authorization state.
#pragma once

#include "td/client.hpp"
#include "td/db_key.hpp"

#include <functional>
#include <memory>
#include <string>

namespace Contrail::Td {

enum class DatabaseError {
  WrongKey,       // Existing database rejected both the keyring key and an empty key.
  KeyMissing,     // Existing database is encrypted and no keyring service is available.
  KeyringLocked,  // Keyring service exists, but remained locked or unlock was cancelled.
  OpenFailed,     // Other error opening the TDLib database.
};

struct SessionConfig {
  using KeyResolver = std::function<void(bool fresh, std::function<void(DatabaseKey)> done)>;

  std::string directory;  // Database and files of this client.
  std::string language;   // Language pack id.
  std::string version;    // Shown in the list of the account's sessions.
  KeyResolver resolveKey; // Optional: resolves database_encryption_key; empty opens unencrypted.
};

class Session final {
 public:
  using AuthorizationHandler = std::function<void(api::AuthorizationState &state)>;

  Session(std::unique_ptr<Transport> transport, SessionConfig config);
  ~Session();

  [[nodiscard]] Client &client() { return _client; }
  // Called for every state after setup; the first call says whether a login is needed.
  void setAuthorizationHandler(AuthorizationHandler handler) { _handler = std::move(handler); }
  // Called when TDLib cannot open its database (wrong/missing key or locked keyring). The database is left intact.
  void setDatabaseErrorHandler(std::function<void(DatabaseError)> handler) { _databaseError = std::move(handler); }
  // Telegram ended the session (or the user logged out) and TDLib has wiped its data. Comes after the Closed state.
  void setClosedHandler(std::function<void(bool lost)> handler) { _closed = std::move(handler); }
  // Retries opening the database with a fresh key lookup after a DatabaseError.
  void retryOpen();
  // The user asked to log out: the end of the session is then not a loss.
  void logOut();
  // Closes the client and wipes its data without a logout: for a sign-in given up before it was done (the
  // account's slot goes with it). Comes back as the Closed state, not a loss.
  void destroy();
  // Tells Telegram whether the user is here.
  void setOnline(bool online);

 private:
  void updated(api::Update &update);
  void authorization(api::AuthorizationState &state);
  void requestKeyAndSendParameters(bool fresh);
  void sendParameters(const std::string &encryptionKey, bool tryingLegacyFallback);
  void migrateEncryptionKey();

  Client _client;
  SessionConfig _config;
  Lifetime _lifetime;
  AuthorizationHandler _handler;
  std::function<void(DatabaseError)> _databaseError;
  std::function<void(bool lost)> _closed;
  std::string _pendingMigrationKey;
  bool _optionsSent = false;
  bool _waitingParameters = false;
  bool _opening = false;
  bool _loggingOutByUser = false;
  bool _lost = false;
};

// Sends TDLib's own log to <directory>.log. Before the first client.
void SetUpLog(const std::string &directory);

// Where this program keeps its data: separate from the stable Contrail, which keeps working next to it. The first
// account lives right there (with the interface's state file and TDLib's log beside it); further accounts in
// sibling directories: AccountDirectory(2) is <DataDirectory()>-2.
[[nodiscard]] std::string DataDirectory();
[[nodiscard]] std::string AccountDirectory(int slot);
// CONTRAIL_TEST_DC=1: Telegram's test servers (DataDirectory() is then a folder of their own).
[[nodiscard]] bool TestServers();

}  // namespace Contrail::Td
