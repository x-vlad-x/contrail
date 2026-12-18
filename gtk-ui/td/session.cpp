#include "td/session.hpp"

#include "contrail_api.h"
#include "contrail_app.h"
#include "td/request_errors.hpp"

#include <td/telegram/Client.h>

#include <glib.h>
#include <glib/gstdio.h>

#include <cerrno>
#include <cstdint>
#include <string>

namespace Contrail::Td {
namespace {

template <typename Value, typename Argument>
void SetOption(Client &client, const char *name, Argument value) {
  client.send(api::make_object<api::setOption>(name, api::make_object<Value>(value)));
}

std::string FirstLine(const char *path) {
  auto *contents = static_cast<gchar *>(nullptr);
  if (!g_file_get_contents(path, &contents, nullptr, nullptr)) return {};
  auto result = std::string(contents);
  g_free(contents);
  const auto end = result.find_first_of(std::string("\n\0", 2));
  return end == std::string::npos ? result : result.substr(0, end);
}

// Shown in the account's list of sessions.
std::string DeviceModel() {
  for (const auto path : {"/sys/firmware/devicetree/base/model", "/sys/devices/virtual/dmi/id/product_name"}) {
    if (auto model = FirstLine(path); !model.empty()) return model;
  }
  return "Linux";
}

std::string SystemVersion() {
  auto *name = g_get_os_info(G_OS_INFO_KEY_PRETTY_NAME);
  auto result = std::string(name ? name : "Linux");
  g_free(name);
  return result;
}

// Errors only: TDLib's warnings and more carry links, numbers and requests of the user. CONTRAIL_TD_VERBOSITY=N sets
// another level for a bug report: 2 also says why TDLib lost a session (and wiped its database: the log lives beside
// it), 3 and more every request.
int LogVerbosity() {
  if (const auto value = g_getenv("CONTRAIL_TD_VERBOSITY")) {
    auto *end = static_cast<gchar *>(nullptr);
    const auto level = g_ascii_strtoll(value, &end, 10);
    if (end != value && !*end && level >= 0 && level <= 1023) return int(level);
    g_warning("CONTRAIL_TD_VERBOSITY=%s isn't a level from 0 to 1023", value);
  }
  return 1;
}

}  // namespace

// CONTRAIL_TEST_DC=1: Telegram's test servers, for checking the app with accounts made for it (99966XYYYY,
// the code is X five times), never the real one.
bool TestServers() {
  const auto value = g_getenv("CONTRAIL_TEST_DC");
  return value && *value && std::string(value) != "0";
}

std::string DataDirectory() {
  if (const auto custom = g_getenv("CONTRAIL_TD_DIR")) return custom;
  // An account of Telegram's test servers never shares the database of the real one.
  const auto name = std::string(kDataName) + (TestServers() ? "-test-dc" : "");
  auto *path = g_build_filename(g_get_user_data_dir(), name.c_str(), nullptr);
  auto result = std::string(path);
  g_free(path);
  return result;
}

std::string AccountDirectory(int slot) {
  return slot <= 1 ? DataDirectory() : DataDirectory() + "-" + std::to_string(slot);
}

void SetUpLog(const std::string &directory) {
  const auto verbosity = LogVerbosity();
  // Errors are rare and short; a raised level writes much more. TDLib keeps two files of this size: the log and the
  // one before it.
  const auto limit = std::int64_t(verbosity > 1 ? 16 : 1) * 1024 * 1024;
  auto *parent = g_path_get_dirname(directory.c_str());
  g_mkdir_with_parents(parent, 0700);
  g_free(parent);
  // A larger file was written at a raised level or by a version that logged warnings: it goes now, not only when
  // the next error makes TDLib start a new one.
  const auto path = directory + ".log";
  for (const auto &file : {path, path + ".old"}) {
    GStatBuf info;
    if (g_stat(file.c_str(), &info) == 0 && info.st_size > limit && g_remove(file.c_str()) != 0) {
      const auto *which = file == path ? "the log" : "the one before it";
      g_warning("TDLib log: %s not removed: %s", which, g_strerror(errno));
    }
  }
  const auto stream = td::ClientManager::execute(
      api::make_object<api::setLogStream>(api::make_object<api::logStreamFile>(path, limit, false)));
  if (stream && stream->get_id() == api::error::ID) {
    // Nowhere rather than TDLib's default, the journal.
    g_warning("TDLib log: off, %s", LoggedErrorText(static_cast<const api::error &>(*stream).message_).c_str());
    const auto off = td::ClientManager::execute(api::make_object<api::setLogStream>(api::make_object<api::logStreamEmpty>()));
    if (off && off->get_id() == api::error::ID) g_warning("TDLib log: still in the journal");
  }
  td::ClientManager::execute(api::make_object<api::setLogVerbosityLevel>(verbosity));
}

Session::Session(std::unique_ptr<Transport> transport, SessionConfig config)
    : _client(std::move(transport)), _config(std::move(config)) {
  _client.subscribe([this](api::Update &update) { updated(update); }, _lifetime);
}

Session::~Session() {
  ClearSensitive(_pendingMigrationKey);
}

void Session::retryOpen() {
  requestKeyAndSendParameters(true);
}

void Session::logOut() {
  _loggingOutByUser = true;
  _client.send(api::make_object<api::logOut>());
}

void Session::destroy() {
  _loggingOutByUser = true;
  _client.send(api::make_object<api::destroy>());
}

void Session::setOnline(bool online) {
  SetOption<api::optionValueBoolean>(_client, "online", online);
}

void Session::updated(api::Update &update) {
  if (update.get_id() == api::updateAuthorizationState::ID) {
    authorization(*static_cast<api::updateAuthorizationState &>(update).authorization_state_);
  }
}

void Session::authorization(api::AuthorizationState &state) {
  switch (state.get_id()) {
    case api::authorizationStateWaitTdlibParameters::ID:
      _waitingParameters = true;
      requestKeyAndSendParameters(false);
      return;
    case api::authorizationStateReady::ID:
      _waitingParameters = false;
      if (!_pendingMigrationKey.empty()) migrateEncryptionKey();
      break;
    case api::authorizationStateLoggingOut::ID:
      _waitingParameters = false;
      _lost = !_loggingOutByUser;
      break;
    case api::authorizationStateClosed::ID:
      _waitingParameters = false;
      if (_handler) _handler(state);
      if (_closed) _closed(_lost);
      return;
    default:
      _waitingParameters = false;
      break;
  }
  if (_handler) _handler(state);
}

void Session::requestKeyAndSendParameters(bool fresh) {
  if (!_waitingParameters || _opening) return;
  _opening = true;
  if (!_config.resolveKey) {
    sendParameters({}, false);
    return;
  }
  const auto token = _lifetime.token();
  _config.resolveKey(fresh, [this, token](DatabaseKey resolved) {
    if (token.expired() || !_waitingParameters) return;
    if (resolved.state == DatabaseKey::State::Locked) {
      _opening = false;
      if (_databaseError) _databaseError(DatabaseError::KeyringLocked);
      return;
    }
    if (resolved.state == DatabaseKey::State::Ready && !resolved.bytes.empty()) {
      sendParameters(resolved.bytes, false);
    } else {
      sendParameters({}, false);
    }
  });
}

void Session::sendParameters(const std::string &encryptionKey, bool tryingLegacyFallback) {
  g_mkdir_with_parents(_config.directory.c_str(), 0700);
  if (!_optionsSent) {
    _optionsSent = true;
    // The strings are Telegram Desktop's, the same ones the interface has always used.
    SetOption<api::optionValueString>(_client, "language_pack_database_path", _config.directory + "/language.sqlite");
    SetOption<api::optionValueString>(_client, "localization_target", std::string("tdesktop"));
    SetOption<api::optionValueString>(_client, "language_pack_id", _config.language);
    SetOption<api::optionValueBoolean>(_client, "ignore_file_names", true);
    SetOption<api::optionValueBoolean>(_client, "use_storage_optimizer", true);
    SetOption<api::optionValueBoolean>(_client, "disable_top_chats", true);
    SetOption<api::optionValueBoolean>(_client, "disable_animated_emoji", true);
  }

  auto request = api::make_object<api::setTdlibParameters>();
  request->database_directory_ = _config.directory;
  request->files_directory_ = _config.directory + "/files";
  request->database_encryption_key_ = encryptionKey;
  // Without the databases TDLib would keep every message it has seen in memory.
  request->use_file_database_ = true;
  request->use_chat_info_database_ = true;
  request->use_message_database_ = true;
  request->use_secret_chats_ = false;
  request->use_test_dc_ = TestServers();
  request->api_id_ = kApiId;
  request->api_hash_ = kApiHash;
  request->system_language_code_ = _config.language;
  request->device_model_ = DeviceModel();
  request->system_version_ = SystemVersion();
  request->application_version_ = _config.version;

  auto candidate = std::make_shared<std::string>(encryptionKey);
  _client.send(
      std::move(request),
      [this, candidate, tryingLegacyFallback](ObjectPtr object) {
        if (object && object->get_id() == api::error::ID) {
          const auto &error = static_cast<const api::error &>(*object);
          if (error.code_ == 401) {
            if (!candidate->empty()) {
              // Existing database from before encryption may still use TDLib's empty key: try it, and encrypt in
              // place once signed in.
              _pendingMigrationKey = std::move(*candidate);
              ClearSensitive(*candidate);
              sendParameters({}, true);
              return;
            }
            _opening = false;
            ClearSensitive(_pendingMigrationKey);
            if (_databaseError) {
              _databaseError(tryingLegacyFallback ? DatabaseError::WrongKey : DatabaseError::KeyMissing);
            }
            return;
          }
          _opening = false;
          ClearSensitive(*candidate);
          ClearSensitive(_pendingMigrationKey);
          g_warning("TDLib parameters failed (%d): %s", int(error.code_), LoggedErrorText(error.message_).c_str());
          if (_databaseError) _databaseError(DatabaseError::OpenFailed);
          return;
        }
        _opening = false;
        ClearSensitive(*candidate);
        if (!tryingLegacyFallback) ClearSensitive(_pendingMigrationKey);
      },
      _lifetime);
}

void Session::migrateEncryptionKey() {
  if (_pendingMigrationKey.empty()) return;
  auto request = api::make_object<api::setDatabaseEncryptionKey>(_pendingMigrationKey);
  _client.send(
      std::move(request),
      [this](ObjectPtr object) {
        ClearSensitive(_pendingMigrationKey);
        if (object && object->get_id() == api::error::ID) {
          const auto &error = static_cast<const api::error &>(*object);
          g_warning("TDLib encryption migration failed (%d): %s", int(error.code_),
                    LoggedErrorText(error.message_).c_str());
        } else {
          g_message("db-key: encrypted existing database");
        }
      },
      _lifetime);
}

}  // namespace Contrail::Td
