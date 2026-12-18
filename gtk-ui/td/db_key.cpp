#include "td/db_key.hpp"

#include "contrail_app.h"
#include "td/session.hpp"

#include <gio/gio.h>
#include <gio/gunixfdlist.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <fcntl.h>
#include <unistd.h>

#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Contrail::Td {
namespace {

constexpr char kPortalName[] = "org.freedesktop.portal.Desktop";
constexpr char kPortalPath[] = "/org/freedesktop/portal/desktop";
constexpr char kPortalSecret[] = "org.freedesktop.portal.Secret";
constexpr char kPortalRequest[] = "org.freedesktop.portal.Request";

constexpr char kSecretsName[] = "org.freedesktop.secrets";
constexpr char kSecretsPath[] = "/org/freedesktop/secrets";
constexpr char kSecretsService[] = "org.freedesktop.Secret.Service";
constexpr char kSecretsCollection[] = "org.freedesktop.Secret.Collection";
constexpr char kSecretsItem[] = "org.freedesktop.Secret.Item";
constexpr char kSecretsSession[] = "org.freedesktop.Secret.Session";
constexpr char kSecretsPrompt[] = "org.freedesktop.Secret.Prompt";
constexpr char kProperties[] = "org.freedesktop.DBus.Properties";

constexpr std::size_t kKeyLength = 32;
constexpr std::size_t kMaxPortalRead = 4096;

struct KeyResolverCache {
  std::optional<DatabaseKey> cached;
  bool inFlight = false;
  std::vector<std::function<void(DatabaseKey)>> waiters;
};

KeyResolverCache &Cache() {
  static KeyResolverCache cache;
  return cache;
}

void CompleteResolution(DatabaseKey result) {
  auto &cache = Cache();
  cache.inFlight = false;
  if (result.state != DatabaseKey::State::Locked) cache.cached = result;
  auto waiters = std::move(cache.waiters);
  cache.waiters.clear();
  for (auto &waiter : waiters) waiter(result);
}

bool InFlatpak() {
  return g_file_test("/.flatpak-info", G_FILE_TEST_EXISTS);
}

int HexValue(unsigned char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  return -1;
}

std::string RandomHexToken() {
  unsigned char bytes[8];
  if (RAND_bytes(bytes, sizeof(bytes)) != 1) return std::to_string(g_get_monotonic_time());
  return EncodeHexKey(std::string(reinterpret_cast<const char *>(bytes), sizeof(bytes)));
}

void CallDbus(GDBusConnection *bus, const char *name, const char *path, const char *interface, const char *method,
              GVariant *parameters, const GVariantType *replyType,
              std::function<void(GVariant *reply, GError *error)> done) {
  g_dbus_connection_call(
      bus, name, path, interface, method, parameters, replyType, G_DBUS_CALL_FLAGS_NONE, -1, nullptr,
      +[](GObject *source, GAsyncResult *result, gpointer data) {
        const auto cb = std::unique_ptr<std::function<void(GVariant *, GError *)>>(
            static_cast<std::function<void(GVariant *, GError *)> *>(data));
        GError *error = nullptr;
        auto *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
        (*cb)(reply, error);
        if (reply) g_variant_unref(reply);
        if (error) g_error_free(error);
      },
      new std::function<void(GVariant *, GError *)>(std::move(done)));
}

// --- Flatpak Secret portal ---------------------------------------------------

struct PortalResolve : std::enable_shared_from_this<PortalResolve> {
  GDBusConnection *bus = nullptr;
  int readFd = -1;
  guint signalId = 0;
  std::string requestPath;
  bool finished = false;

  explicit PortalResolve(GDBusConnection *bus) : bus(bus ? G_DBUS_CONNECTION(g_object_ref(bus)) : nullptr) {}

  ~PortalResolve() {
    if (signalId && bus) g_dbus_connection_signal_unsubscribe(bus, std::exchange(signalId, 0));
    if (readFd >= 0) close(std::exchange(readFd, -1));
    if (bus) g_object_unref(std::exchange(bus, nullptr));
  }

  void finish(DatabaseKey key) {
    if (finished) return;
    finished = true;
    if (signalId && bus) g_dbus_connection_signal_unsubscribe(bus, std::exchange(signalId, 0));
    if (readFd >= 0) close(std::exchange(readFd, -1));
    CompleteResolution(std::move(key));
  }

  void subscribe(const std::string &path) {
    if (signalId) g_dbus_connection_signal_unsubscribe(bus, std::exchange(signalId, 0));
    requestPath = path;
    auto *holder = new std::shared_ptr<PortalResolve>(shared_from_this());
    signalId = g_dbus_connection_signal_subscribe(
        bus, kPortalName, kPortalRequest, "Response", requestPath.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        +[](GDBusConnection *, const gchar *, const gchar *, const gchar *, const gchar *, GVariant *parameters,
            gpointer data) {
          auto self = *static_cast<std::shared_ptr<PortalResolve> *>(data);
          self->onResponse(parameters);
        },
        holder, +[](gpointer data) { delete static_cast<std::shared_ptr<PortalResolve> *>(data); });
  }

  void onResponse(GVariant *parameters) {
    if (finished) return;
    guint32 response = 2;
    g_variant_get_child(parameters, 0, "u", &response);
    if (response == 1) {
      finish(DatabaseKey{DatabaseKey::State::Locked, {}});
      return;
    }
    if (response != 0) {
      g_message("db-key: Secret portal returned response %u", unsigned(response));
      finish({});
      return;
    }
    std::string raw;
    char buffer[256];
    while (raw.size() < kMaxPortalRead) {
      const auto n = read(readFd, buffer, std::min(sizeof(buffer), kMaxPortalRead - raw.size()));
      if (n > 0) {
        raw.append(buffer, std::size_t(n));
      } else if (n == 0) {
        break;
      } else if (errno != EINTR) {
        break;
      }
    }
    OPENSSL_cleanse(buffer, sizeof(buffer));
    auto derived = DeriveDatabaseKey(raw, TestServers());
    ClearSensitive(raw);
    if (derived.empty()) {
      g_message("db-key: Secret portal returned an empty key");
      finish({});
      return;
    }
    finish(DatabaseKey{DatabaseKey::State::Ready, std::move(derived)});
  }

  void start() {
    int fds[2] = {-1, -1};
    if (pipe2(fds, O_CLOEXEC) != 0) {
      g_message("db-key: pipe failed for Secret portal");
      finish({});
      return;
    }
    auto *fdList = g_unix_fd_list_new();
    GError *fdError = nullptr;
    const auto fdIndex = g_unix_fd_list_append(fdList, fds[1], &fdError);
    close(fds[1]);
    if (fdIndex < 0) {
      if (fdError) g_error_free(fdError);
      g_object_unref(fdList);
      close(fds[0]);
      finish({});
      return;
    }
    readFd = fds[0];

    const auto token = "contrail_db_" + RandomHexToken();
    const auto *unique = g_dbus_connection_get_unique_name(bus);
    auto sender = std::string(unique ? unique : "");
    if (!sender.empty() && sender.front() == ':') sender.erase(0, 1);
    for (auto &c : sender) {
      if (c == '.') c = '_';
    }
    if (!sender.empty()) {
      subscribe("/org/freedesktop/portal/desktop/request/" + sender + "/" + token);
    }

    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&options, "{sv}", "handle_token", g_variant_new_string(token.c_str()));
    auto *params = g_variant_new("(ha{sv})", fdIndex, &options);
    auto *holder = new std::shared_ptr<PortalResolve>(shared_from_this());
    g_dbus_connection_call_with_unix_fd_list(
        bus, kPortalName, kPortalPath, kPortalSecret, "RetrieveSecret", params, G_VARIANT_TYPE("(o)"),
        G_DBUS_CALL_FLAGS_NONE, -1, fdList, nullptr,
        +[](GObject *source, GAsyncResult *result, gpointer data) {
          const auto self = std::unique_ptr<std::shared_ptr<PortalResolve>>(
              static_cast<std::shared_ptr<PortalResolve> *>(data));
          GError *error = nullptr;
          auto *reply = g_dbus_connection_call_with_unix_fd_list_finish(G_DBUS_CONNECTION(source), nullptr, result, &error);
          if (error) {
            g_error_free(error);
            g_message("db-key: Secret portal unavailable");
            (*self)->finish({});
            return;
          }
          const gchar *handle = nullptr;
          g_variant_get_child(reply, 0, "&o", &handle);
          if (!(*self)->finished && handle && *handle && (*self)->requestPath != handle) {
            (*self)->subscribe(handle);
          }
          g_variant_unref(reply);
        },
        holder);
    g_object_unref(fdList);
  }
};

// --- Freedesktop Secret Service ----------------------------------------------

struct SecretServiceResolve : std::enable_shared_from_this<SecretServiceResolve> {
  enum class PromptOutcome { Completed, Dismissed, Failed };

  GDBusConnection *bus = nullptr;
  std::string sessionPath;
  bool retriedSearchAfterUnlock = false;
  bool finished = false;

  explicit SecretServiceResolve(GDBusConnection *bus) : bus(bus ? G_DBUS_CONNECTION(g_object_ref(bus)) : nullptr) {}

  ~SecretServiceResolve() {
    closeSession();
    if (bus) g_object_unref(std::exchange(bus, nullptr));
  }

  void closeSession() {
    if (sessionPath.empty() || !bus) return;
    g_dbus_connection_call(bus, kSecretsName, sessionPath.c_str(), kSecretsSession, "Close", nullptr, nullptr,
                           G_DBUS_CALL_FLAGS_NONE, -1, nullptr, nullptr, nullptr);
    sessionPath.clear();
  }

  void finish(DatabaseKey key) {
    if (finished) return;
    finished = true;
    closeSession();
    CompleteResolution(std::move(key));
  }

  static GVariant *BuildAttributes() {
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{ss}"));
    g_variant_builder_add(&builder, "{ss}", "application", kAppId);
    g_variant_builder_add(&builder, "{ss}", "service", "contrail-tdlib-database");
    g_variant_builder_add(&builder, "{ss}", "scope", TestServers() ? "test-dc" : "main");
    return g_variant_builder_end(&builder);
  }

  static std::vector<std::string> ExtractObjectPaths(GVariant *arrayVariant) {
    std::vector<std::string> paths;
    GVariantIter iter;
    g_variant_iter_init(&iter, arrayVariant);
    const gchar *item = nullptr;
    while (g_variant_iter_next(&iter, "&o", &item)) {
      if (item && *item) paths.emplace_back(item);
    }
    return paths;
  }

  void start() {
    auto self = shared_from_this();
    CallDbus(bus, kSecretsName, kSecretsPath, kSecretsService, "OpenSession",
             g_variant_new("(sv)", "plain", g_variant_new_string("")), G_VARIANT_TYPE("(vo)"),
             [self](GVariant *reply, GError *error) {
               if (error || !reply) {
                 g_message("db-key: system keyring unavailable, using unencrypted database");
                 self->finish({});
                 return;
               }
               const gchar *session = nullptr;
               g_variant_get_child(reply, 1, "&o", &session);
               if (!session || !*session) {
                 self->finish({});
                 return;
               }
               self->sessionPath = session;
               self->searchItems();
             });
  }

  void runPrompt(const std::string &promptPath, std::function<void(PromptOutcome)> done) {
    struct PromptState {
      std::shared_ptr<SecretServiceResolve> owner;
      guint signalId = 0;
      std::function<void(PromptOutcome)> done;
      bool resolved = false;
    };
    auto prompt = std::make_shared<PromptState>();
    prompt->owner = shared_from_this();
    prompt->done = std::move(done);

    auto *holder = new std::shared_ptr<PromptState>(prompt);
    prompt->signalId = g_dbus_connection_signal_subscribe(
        bus, kSecretsName, kSecretsPrompt, "Completed", promptPath.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        +[](GDBusConnection *conn, const gchar *, const gchar *, const gchar *, const gchar *, GVariant *parameters,
            gpointer data) {
          auto state = *static_cast<std::shared_ptr<PromptState> *>(data);
          if (state->resolved) return;
          state->resolved = true;
          if (state->signalId) g_dbus_connection_signal_unsubscribe(conn, std::exchange(state->signalId, 0));
          gboolean dismissed = FALSE;
          g_variant_get_child(parameters, 0, "b", &dismissed);
          state->done(dismissed ? PromptOutcome::Dismissed : PromptOutcome::Completed);
        },
        holder, +[](gpointer data) { delete static_cast<std::shared_ptr<PromptState> *>(data); });

    CallDbus(bus, kSecretsName, promptPath.c_str(), kSecretsPrompt, "Prompt", g_variant_new("(s)", ""), nullptr,
             [prompt, bus = bus](GVariant *, GError *error) {
               if (!error || prompt->resolved) return;
               prompt->resolved = true;
               if (prompt->signalId) g_dbus_connection_signal_unsubscribe(bus, std::exchange(prompt->signalId, 0));
               prompt->done(PromptOutcome::Failed);
             });
  }

  void searchItems() {
    auto self = shared_from_this();
    CallDbus(bus, kSecretsName, kSecretsPath, kSecretsService, "SearchItems", g_variant_new("(@a{ss})", BuildAttributes()),
             G_VARIANT_TYPE("(aoao)"), [self](GVariant *reply, GError *error) {
               if (error || !reply) {
                 g_message("db-key: system keyring search failed");
                 self->finish({});
                 return;
               }
               auto *unlockedVar = g_variant_get_child_value(reply, 0);
               auto *lockedVar = g_variant_get_child_value(reply, 1);
               const auto unlocked = ExtractObjectPaths(unlockedVar);
               const auto locked = ExtractObjectPaths(lockedVar);
               g_variant_unref(unlockedVar);
               g_variant_unref(lockedVar);

               if (!unlocked.empty()) {
                 self->readItem(unlocked.front());
               } else if (!locked.empty()) {
                 self->unlockItem(locked.front());
               } else if (!self->retriedSearchAfterUnlock) {
                 self->resolveDefaultCollection();
               } else {
                 self->finish({});
               }
             });
  }

  void unlockItem(const std::string &itemPath) {
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE("ao"));
    g_variant_builder_add(&builder, "o", itemPath.c_str());
    auto self = shared_from_this();
    CallDbus(bus, kSecretsName, kSecretsPath, kSecretsService, "Unlock", g_variant_new("(ao)", &builder),
             G_VARIANT_TYPE("(aoo)"), [self, itemPath](GVariant *reply, GError *error) {
               if (error || !reply) {
                 self->finish({});
                 return;
               }
               auto *unlockedVar = g_variant_get_child_value(reply, 0);
               const auto unlocked = ExtractObjectPaths(unlockedVar);
               g_variant_unref(unlockedVar);
               const gchar *prompt = nullptr;
               g_variant_get_child(reply, 1, "&o", &prompt);
               if (prompt && *prompt && std::string_view(prompt) != "/") {
                 self->runPrompt(prompt, [self, itemPath](PromptOutcome outcome) {
                   if (outcome == PromptOutcome::Completed) self->readItem(itemPath);
                   else if (outcome == PromptOutcome::Dismissed) self->finish(DatabaseKey{DatabaseKey::State::Locked, {}});
                   else self->finish({});
                 });
                 return;
               }
               if (!unlocked.empty()) self->readItem(unlocked.front());
               else self->finish(DatabaseKey{DatabaseKey::State::Locked, {}});
             });
  }

  void readItem(const std::string &itemPath) {
    auto self = shared_from_this();
    CallDbus(bus, kSecretsName, itemPath.c_str(), kSecretsItem, "GetSecret", g_variant_new("(o)", sessionPath.c_str()),
             G_VARIANT_TYPE("((oayays))"), [self](GVariant *reply, GError *error) {
               if (error || !reply) {
                 self->finish({});
                 return;
               }
               auto *tuple = g_variant_get_child_value(reply, 0);
               auto *valueVar = g_variant_get_child_value(tuple, 2);
               gsize len = 0;
               const auto *ptr = static_cast<const char *>(g_variant_get_fixed_array(valueVar, &len, 1));
               auto stored = (ptr && len) ? std::string(ptr, len) : std::string();
               g_variant_unref(valueVar);
               g_variant_unref(tuple);

               auto raw = DecodeHexKey(stored);
               if (raw.empty()) raw = std::move(stored);
               else ClearSensitive(stored);

               auto derived = DeriveDatabaseKey(raw, TestServers());
               ClearSensitive(raw);
               if (derived.empty()) {
                 self->finish({});
                 return;
               }
               self->finish(DatabaseKey{DatabaseKey::State::Ready, std::move(derived)});
             });
  }

  void resolveDefaultCollection() {
    auto self = shared_from_this();
    CallDbus(bus, kSecretsName, kSecretsPath, kSecretsService, "ReadAlias", g_variant_new("(s)", "default"),
             G_VARIANT_TYPE("(o)"), [self](GVariant *reply, GError *error) {
               if (error || !reply) {
                 self->finish({});
                 return;
               }
               const gchar *collection = nullptr;
               g_variant_get_child(reply, 0, "&o", &collection);
               if (!collection || !*collection || std::string_view(collection) == "/") {
                 g_message("db-key: no default keyring collection, using unencrypted database");
                 self->finish({});
                 return;
               }
               self->ensureCollectionUnlocked(collection);
             });
  }

  void ensureCollectionUnlocked(const std::string &collectionPath) {
    auto self = shared_from_this();
    CallDbus(bus, kSecretsName, collectionPath.c_str(), kProperties, "Get",
             g_variant_new("(ss)", kSecretsCollection, "Locked"), G_VARIANT_TYPE("(v)"),
             [self, collectionPath](GVariant *reply, GError *error) {
               if (error || !reply) {
                 self->createItem(collectionPath);
                 return;
               }
               GVariant *boxed = nullptr;
               g_variant_get(reply, "(v)", &boxed);
               const auto locked = boxed && g_variant_is_of_type(boxed, G_VARIANT_TYPE_BOOLEAN)
                                   && g_variant_get_boolean(boxed) != FALSE;
               if (boxed) g_variant_unref(boxed);
               if (!locked) {
                 self->createItem(collectionPath);
                 return;
               }
               self->unlockCollection(collectionPath);
             });
  }

  void unlockCollection(const std::string &collectionPath) {
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE("ao"));
    g_variant_builder_add(&builder, "o", collectionPath.c_str());
    auto self = shared_from_this();
    CallDbus(bus, kSecretsName, kSecretsPath, kSecretsService, "Unlock", g_variant_new("(ao)", &builder),
             G_VARIANT_TYPE("(aoo)"), [self, collectionPath](GVariant *reply, GError *error) {
               if (error || !reply) {
                 self->finish({});
                 return;
               }
               auto *unlockedVar = g_variant_get_child_value(reply, 0);
               const auto unlocked = ExtractObjectPaths(unlockedVar);
               g_variant_unref(unlockedVar);
               const gchar *prompt = nullptr;
               g_variant_get_child(reply, 1, "&o", &prompt);
               auto afterUnlock = [self, collectionPath] {
                 self->retriedSearchAfterUnlock = true;
                 CallDbus(self->bus, kSecretsName, kSecretsPath, kSecretsService, "SearchItems",
                          g_variant_new("(@a{ss})", BuildAttributes()), G_VARIANT_TYPE("(aoao)"),
                          [self, collectionPath](GVariant *searchReply, GError *searchError) {
                            if (!searchError && searchReply) {
                              auto *uVar = g_variant_get_child_value(searchReply, 0);
                              const auto uPaths = ExtractObjectPaths(uVar);
                              g_variant_unref(uVar);
                              if (!uPaths.empty()) {
                                self->readItem(uPaths.front());
                                return;
                              }
                            }
                            self->createItem(collectionPath);
                          });
               };
               if (prompt && *prompt && std::string_view(prompt) != "/") {
                 self->runPrompt(prompt, [self, afterUnlock](PromptOutcome outcome) {
                   if (outcome == PromptOutcome::Completed) afterUnlock();
                   else if (outcome == PromptOutcome::Dismissed) self->finish(DatabaseKey{DatabaseKey::State::Locked, {}});
                   else self->finish({});
                 });
                 return;
               }
               if (!unlocked.empty()) afterUnlock();
               else self->finish(DatabaseKey{DatabaseKey::State::Locked, {}});
             });
  }

  void createItem(const std::string &collectionPath) {
    auto raw = std::string(kKeyLength, '\0');
    if (RAND_bytes(reinterpret_cast<unsigned char *>(raw.data()), int(raw.size())) != 1) {
      ClearSensitive(raw);
      finish({});
      return;
    }
    auto hex = EncodeHexKey(raw);

    GVariantBuilder props;
    g_variant_builder_init(&props, G_VARIANT_TYPE("a{sv}"));
    const auto label = std::string(kAppName) + " database";
    g_variant_builder_add(&props, "{sv}", "org.freedesktop.Secret.Item.Label", g_variant_new_string(label.c_str()));
    g_variant_builder_add(&props, "{sv}", "org.freedesktop.Secret.Item.Attributes", BuildAttributes());

    auto *emptyParams = g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, nullptr, 0, 1);
    auto *hexValue = g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, hex.data(), hex.size(), 1);
    ClearSensitive(hex);
    auto *secretTuple = g_variant_new("(o@ay@ays)", sessionPath.c_str(), emptyParams, hexValue, "text/plain");
    auto *params = g_variant_new("(a{sv}@(oayays)b)", &props, secretTuple, TRUE);

    auto derived = std::make_shared<std::string>(DeriveDatabaseKey(raw, TestServers()));
    ClearSensitive(raw);

    auto self = shared_from_this();
    CallDbus(bus, kSecretsName, collectionPath.c_str(), kSecretsCollection, "CreateItem", params,
             G_VARIANT_TYPE("(oo)"), [self, derived](GVariant *reply, GError *error) {
               if (error || !reply) {
                 ClearSensitive(*derived);
                 g_message("db-key: couldn't store key in keyring, using unencrypted database");
                 self->finish({});
                 return;
               }
               const gchar *prompt = nullptr;
               g_variant_get_child(reply, 1, "&o", &prompt);
               if (prompt && *prompt && std::string_view(prompt) != "/") {
                 self->runPrompt(prompt, [self, derived](PromptOutcome outcome) {
                   if (outcome == PromptOutcome::Completed && !derived->empty()) {
                     self->finish(DatabaseKey{DatabaseKey::State::Ready, std::move(*derived)});
                   } else {
                     ClearSensitive(*derived);
                     self->finish(outcome == PromptOutcome::Dismissed
                                      ? DatabaseKey{DatabaseKey::State::Locked, {}}
                                      : DatabaseKey{});
                   }
                 });
                 return;
               }
               if (derived->empty()) self->finish({});
               else self->finish(DatabaseKey{DatabaseKey::State::Ready, std::move(*derived)});
             });
  }
};

}  // namespace

void ClearSensitive(std::string &value) {
  if (!value.empty()) OPENSSL_cleanse(value.data(), value.size());
  value.clear();
}

std::string DeriveDatabaseKey(const std::string &master, bool testDc) {
  if (master.empty()) return {};
  const std::string_view context = testDc ? "contrail-tdlib-db-v1:test" : "contrail-tdlib-db-v1";
  unsigned char digest[EVP_MAX_MD_SIZE];
  unsigned int length = 0;
  if (!HMAC(EVP_sha256(), master.data(), int(master.size()),
            reinterpret_cast<const unsigned char *>(context.data()), context.size(), digest, &length)) {
    return {};
  }
  auto result = std::string(reinterpret_cast<const char *>(digest), length);
  OPENSSL_cleanse(digest, sizeof(digest));
  return result;
}

std::string EncodeHexKey(const std::string &raw) {
  static constexpr char kHex[] = "0123456789abcdef";
  auto out = std::string();
  out.reserve(raw.size() * 2);
  for (unsigned char byte : raw) {
    out.push_back(kHex[byte >> 4]);
    out.push_back(kHex[byte & 0x0f]);
  }
  return out;
}

std::string DecodeHexKey(const std::string &hex) {
  if (hex.empty() || hex.size() % 2 != 0) return {};
  auto out = std::string();
  out.reserve(hex.size() / 2);
  for (std::size_t i = 0; i < hex.size(); i += 2) {
    const int hi = HexValue(static_cast<unsigned char>(hex[i]));
    const int lo = HexValue(static_cast<unsigned char>(hex[i + 1]));
    if (hi < 0 || lo < 0) {
      ClearSensitive(out);
      return {};
    }
    out.push_back(static_cast<char>((hi << 4) | lo));
  }
  return out;
}

void ResolveDatabaseKey(std::function<void(DatabaseKey)> done, bool fresh) {
  auto &cache = Cache();
  if (fresh && cache.cached) {
    ClearSensitive(cache.cached->bytes);
    cache.cached.reset();
  }
  if (cache.cached) {
    done(*cache.cached);
    return;
  }
  cache.waiters.push_back(std::move(done));
  if (cache.inFlight) return;
  cache.inFlight = true;

  g_bus_get(G_BUS_TYPE_SESSION, nullptr, +[](GObject *, GAsyncResult *result, gpointer) {
    GError *error = nullptr;
    auto *bus = g_bus_get_finish(result, &error);
    if (error) g_error_free(error);
    if (!bus) {
      g_message("db-key: no session bus, using unencrypted database");
      CompleteResolution({});
      return;
    }
    if (InFlatpak()) {
      std::make_shared<PortalResolve>(bus)->start();
    } else {
      std::make_shared<SecretServiceResolve>(bus)->start();
    }
    g_object_unref(bus);
  }, nullptr);
}

void ClearCachedDatabaseKey() {
  auto &cache = Cache();
  if (cache.cached) {
    ClearSensitive(cache.cached->bytes);
    cache.cached.reset();
  }
}

}  // namespace Contrail::Td
