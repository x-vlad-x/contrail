// The client, strings and login rules on a scripted transport: no network, no account.
#include "td/client.hpp"
#include "td/db_key.hpp"
#include "td/login_errors.hpp"
#include "td/request_errors.hpp"
#include "td/session.hpp"
#include "td/strings.hpp"

#include <td/telegram/Client.h>

#include <gio/gio.h>
#include <glib.h>
#include <glib/gstdio.h>

#include <algorithm>
#include <chrono>
#include <deque>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#if defined(__SANITIZE_ADDRESS__)
#define CONTRAIL_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define CONTRAIL_ASAN 1
#endif
#endif

#ifdef CONTRAIL_ASAN
extern "C" const char *__lsan_default_suppressions() {
  // Upstream TDLib TdDb::open_impl leaks its Binlog when init_binlog fails with 401, and tdsqlite3 keeps global
  // initialization allocations for the process lifetime.
  return "leak:td::TdDb::open_impl\nleak:tdsqlite3MemMalloc\n";
}
#endif

namespace Contrail {
namespace {

namespace api = Td::api;

class ScriptedTransport final : public Td::Transport {
 public:
  struct State {
    Sink sink;
    std::vector<std::pair<std::uint64_t, std::int32_t>> sent;
    std::vector<std::pair<std::uint64_t, Td::FunctionPtr>> functions;
  };

  explicit ScriptedTransport(State &state) : _state(state) {}
  void start(Sink sink) override { _state.sink = std::move(sink); }
  void send(std::uint64_t id, Td::FunctionPtr function) override {
    _state.sent.emplace_back(id, function->get_id());
    _state.functions.emplace_back(id, std::move(function));
  }

 private:
  State &_state;
};

Td::ObjectPtr Text(const char *value) {
  return api::make_object<api::text>(value);
}

void AnswerReachesItsRequest() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto lifetime = Td::Lifetime();
  auto first = std::string();
  auto second = std::string();
  client.request<api::text>(api::make_object<api::getCountryCode>(), lifetime, [&](api::text &text) { first = text.text_; });
  client.request<api::text>(api::make_object<api::getCountryCode>(), lifetime, [&](api::text &text) { second = text.text_; });
  g_assert_cmpuint(state.sent.size(), ==, 2);
  state.sink(state.sent[1].first, Text("second"));
  state.sink(state.sent[0].first, Text("first"));
  g_assert_cmpstr(first.c_str(), ==, "first");
  g_assert_cmpstr(second.c_str(), ==, "second");
}

void AnswerAfterTheViewClosedIsDropped() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto called = false;
  {
    auto lifetime = Td::Lifetime();
    client.request<api::text>(api::make_object<api::getCountryCode>(), lifetime, [&](api::text &) { called = true; });
  }
  state.sink(state.sent[0].first, Text("late"));
  g_assert_false(called);
}

void ResetDropsWhatWasAskedBefore() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto lifetime = Td::Lifetime();
  auto called = false;
  client.request<api::text>(api::make_object<api::getCountryCode>(), lifetime, [&](api::text &) { called = true; });
  lifetime.reset();
  state.sink(state.sent[0].first, Text("late"));
  g_assert_false(called);
}

void ErrorsGoToTheirHandler() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto lifetime = Td::Lifetime();
  auto specific = 0;
  auto general = std::string();
  client.setErrorHandler([&](api::error &error) { general = error.message_; });
  client.request<api::text>(api::make_object<api::getCountryCode>(), lifetime, [](api::text &) { g_assert_not_reached(); },
                            [&](api::error &error) { specific = error.code_; });
  client.request<api::text>(api::make_object<api::getCountryCode>(), lifetime, [](api::text &) { g_assert_not_reached(); });
  state.sink(state.sent[0].first, api::make_object<api::error>(400, "A"));
  state.sink(state.sent[1].first, api::make_object<api::error>(420, "FLOOD_WAIT_30"));
  g_assert_cmpint(specific, ==, 400);
  g_assert_cmpstr(general.c_str(), ==, "FLOOD_WAIT_30");
  g_assert_cmpint(Td::FloodWaitSeconds(general), ==, 30);
  g_assert_cmpint(Td::FloodWaitSeconds("PHONE_CODE_INVALID"), ==, 0);
  g_assert_cmpint(Td::FloodWaitSeconds("Too Many Requests: retry after 125"), ==, 125);
  g_assert_cmpint(Td::FloodWaitSeconds("FLOOD_WAIT_99999999999999999999"), ==, 14 * 24 * 3600);
  g_assert_cmpint(Td::FloodWaitSeconds("FLOOD_WAIT_-5"), ==, 0);
}

// An action nothing waits for (a message sent, deleted, forwarded): its error still reaches the handler, even
// with no view left to take the answer; its success says nothing.
void ActionsWithoutAnswerTellTheirErrors() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto told = std::vector<std::string>();
  client.setErrorHandler([&](api::error &error) { told.push_back(error.message_); });
  client.perform(api::make_object<api::getCountryCode>());
  client.perform(api::make_object<api::getCountryCode>());
  g_assert_cmpuint(state.sent.size(), ==, 2);
  state.sink(state.sent[0].first, Text("fine"));
  state.sink(state.sent[1].first, api::make_object<api::error>(400, "CHAT_WRITE_FORBIDDEN"));
  g_assert_cmpuint(told.size(), ==, 1);
  g_assert_cmpstr(told[0].c_str(), ==, "CHAT_WRITE_FORBIDDEN");
  // A request with no failure callback of its own and an answer of the wrong type: told too, nothing hangs.
  auto lifetime = Td::Lifetime();
  client.request<api::text>(api::make_object<api::getCountryCode>(), lifetime, [](api::text &) { g_assert_not_reached(); });
  state.sink(state.sent[2].first, api::make_object<api::ok>());
  g_assert_cmpuint(told.size(), ==, 2);
  g_assert_true(told[1] == "Unexpected answer " + std::to_string(api::ok::ID));
}

void RequestErrorTexts() {
  using Td::RequestErrorText;
  // In variables: g_assert_cmpstr would keep the pointer of a temporary past its end.
  const auto flood = RequestErrorText(429, "Too Many Requests: retry after 125");
  const auto seconds = RequestErrorText(420, "FLOOD_WAIT_30");
  const auto hours = RequestErrorText(429, "Too Many Requests: retry after 7200");
  const auto plain = RequestErrorText(429, "Too Many Requests");
  const auto timeout = RequestErrorText(500, "Request timeout exceeded");
  const auto other = RequestErrorText(400, "CHAT_WRITE_FORBIDDEN");
  g_assert_cmpstr(flood.c_str(), ==, "Too many tries. Please try again later. (3 minutes)");
  g_assert_cmpstr(seconds.c_str(), ==, "Too many tries. Please try again later. (30 seconds)");
  g_assert_cmpstr(hours.c_str(), ==, "Too many tries. Please try again later. (2 hours)");
  g_assert_cmpstr(plain.c_str(), ==, "Too many tries. Please try again later.");
  g_assert_cmpstr(timeout.c_str(), ==, "Connecting...");
  g_assert_cmpstr(other.c_str(), ==, "CHAT_WRITE_FORBIDDEN");
  // Nothing to tell: the client closing, the session gone, what Telegram asks not to show, an edit to the same.
  g_assert_true(RequestErrorText(500, "Request aborted").empty());
  g_assert_true(RequestErrorText(401, "Unauthorized").empty());
  g_assert_true(RequestErrorText(406, "UPDATE_APP_TO_LOGIN").empty());
  g_assert_true(RequestErrorText(400, "MESSAGE_NOT_MODIFIED").empty());
}

// What goes to the log of an error: Telegram's codes and TDLib's texts, without what the user gave them.
void LoggedErrorTexts() {
  const auto cases = std::vector<std::pair<std::string, std::string>>{
      {"CHAT_WRITE_FORBIDDEN", "CHAT_WRITE_FORBIDDEN"},
      {"Can't find end of a URL at byte offset 5", "Can't find end of a URL at byte offset 5"},
      {"URL 'https://example.org/it's?a=b' is invalid: Wrong port", "URL '...' is invalid: Wrong port"},
      {"Character '_' is reserved and must be escaped with the preceding '\\'",
       "Character '...' is reserved and must be escaped with the preceding '...'"},
      {"Date \"12.13\" has wrong length", "Date \"...\" has wrong length"},
      {"URL 'unfinished", "URL '..."},
  };
  for (const auto &[message, logged] : cases) {
    const auto result = Td::LoggedErrorText(message);
    g_assert_cmpstr(result.c_str(), ==, logged.c_str());
  }
}

void UpdatesFollowTheirSubscribers() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto seen = 0;
  auto lifetime = std::make_unique<Td::Lifetime>();
  client.subscribe([&](api::Update &) { ++seen; }, *lifetime);
  const auto update = [&] {
    state.sink(0, api::make_object<api::updateAuthorizationState>(api::make_object<api::authorizationStateReady>()));
  };
  update();
  g_assert_cmpint(seen, ==, 1);
  lifetime = nullptr;
  update();
  g_assert_cmpint(seen, ==, 1);
}

void SessionAsksForTheParametersAndTellsALoss() {
  auto state = ScriptedTransport::State();
  auto session = Td::Session(std::make_unique<ScriptedTransport>(state),
                             {g_get_tmp_dir() + std::string("/contrail-client-test"), "ru", "test"});
  auto closed = -1;
  session.setClosedHandler([&](bool lost) { closed = lost; });
  const auto authorization = [&](auto state2) {
    state.sink(0, api::make_object<api::updateAuthorizationState>(std::move(state2)));
  };
  authorization(api::make_object<api::authorizationStateWaitTdlibParameters>());
  g_assert_cmpint(state.sent.back().second, ==, api::setTdlibParameters::ID);
  authorization(api::make_object<api::authorizationStateLoggingOut>());
  authorization(api::make_object<api::authorizationStateClosed>());
  g_assert_cmpint(closed, ==, 1);
}

void LoggingOutOnPurposeIsNotALoss() {
  auto state = ScriptedTransport::State();
  auto session = Td::Session(std::make_unique<ScriptedTransport>(state), {"", "en", "test"});
  auto closed = -1;
  session.setClosedHandler([&](bool lost) { closed = lost; });
  session.logOut();
  state.sink(0, api::make_object<api::updateAuthorizationState>(api::make_object<api::authorizationStateLoggingOut>()));
  state.sink(0, api::make_object<api::updateAuthorizationState>(api::make_object<api::authorizationStateClosed>()));
  g_assert_cmpint(closed, ==, 0);
}

void PluralRules() {
  // kShift: 1 one, 3 few, 4 many, 5 other.
  g_assert_cmpint(PluralForm("en", 1), ==, 1);
  g_assert_cmpint(PluralForm("en", 2), ==, 5);
  g_assert_cmpint(PluralForm("ru", 1), ==, 1);
  g_assert_cmpint(PluralForm("ru", 21), ==, 1);
  g_assert_cmpint(PluralForm("ru", 3), ==, 3);
  g_assert_cmpint(PluralForm("ru", 11), ==, 4);
  g_assert_cmpint(PluralForm("ru", 25), ==, 4);
  g_assert_cmpint(PluralForm("uk", 2), ==, 3);
  g_assert_cmpint(PluralForm("pl", 5), ==, 4);
  g_assert_cmpint(PluralForm("ar", 0), ==, 0);
  g_assert_cmpint(PluralForm("pt-br", 1), ==, 1);
  g_assert_cmpint(PluralForm("ja", 1), ==, 5);
}

void BuiltInStrings() {
  // In variables: g_assert_cmpstr would keep the pointer of a temporary past its end.
  const auto plain = Tr("lng_cancel");
  const auto unknown = Tr("lng_no_such_key_at_all");
  const auto formatted = Tr("lng_signin_hint", {{"password_hint", "cat"}});
  g_assert_cmpstr(plain.c_str(), ==, "Cancel");
  g_assert_cmpstr(unknown.c_str(), ==, "lng_no_such_key_at_all");
  g_assert_cmpstr(formatted.c_str(), ==, "Hint: cat");
  // Contrail's own, in English until a language is set.
  const auto own = Tr("contrail_call_proxy_bypassed");
  g_assert_cmpstr(own.c_str(), ==, "Through Telegram's servers, not the proxy");
}

// The update bar's Telegram keys beside Contrail's own words: in the language chosen before its pack came (offline
// with no pack cached it never does), the pack's own words once it came. Changes the language: after the rest.
void PackOrOwnStrings() {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto lifetime = Td::Lifetime();
  auto done = false;
  LoadStrings(client, lifetime, "ru", [&] { done = true; });
  g_assert_cmpuint(state.sent.size(), ==, 1);
  const auto ready = Tr("lng_settings_update_ready");
  const auto own = Tr("contrail_update_failed");
  const auto other = Tr("lng_cancel");
  g_assert_cmpstr(ready.c_str(), ==, "Новая версия готова");
  g_assert_cmpstr(own.c_str(), ==, "Не удалось обновить");
  g_assert_cmpstr(other.c_str(), ==, "Cancel");
  auto strings = std::vector<api::object_ptr<api::languagePackString>>();
  strings.push_back(api::make_object<api::languagePackString>(
      "lng_settings_update_ready", api::make_object<api::languagePackStringValueOrdinary>("Из пакета")));
  state.sink(state.sent[0].first, api::make_object<api::languagePackStrings>(std::move(strings)));
  g_assert_true(done);
  const auto packed = Tr("lng_settings_update_ready");
  const auto unpacked = Tr("lng_settings_restart_now");
  g_assert_cmpstr(packed.c_str(), ==, "Из пакета");
  g_assert_cmpstr(unpacked.c_str(), ==, "Перезапустить");
}

void LoginErrors() {
  using Td::ClassifyLoginError;
  using Td::LoginError;
  g_assert_true(ClassifyLoginError(400, "PHONE_CODE_INVALID") == LoginError::BadCode);
  g_assert_true(ClassifyLoginError(400, "PHONE_CODE_EXPIRED") == LoginError::ExpiredCode);
  g_assert_true(ClassifyLoginError(400, "PASSWORD_HASH_INVALID") == LoginError::BadPassword);
  g_assert_true(ClassifyLoginError(400, "PHONE_NUMBER_INVALID") == LoginError::BadPhone);
  g_assert_true(ClassifyLoginError(400, "PHONE_NUMBER_BANNED") == LoginError::BannedPhone);
  g_assert_true(ClassifyLoginError(429, "Too Many Requests: retry after 60") == LoginError::Flood);
  g_assert_true(ClassifyLoginError(500, "Something") == LoginError::Other);
}

// TDLib's own transport goes in bounded time: the close it sends ends the receiving thread, which the
// destructor waits for (with a deadline, td/client.cpp). A client that never closes is left behind instead
// (tests/worker-thread.cpp has that case).
void TdTransportClosesQuickly() {
  td::ClientManager::execute(api::make_object<api::setLogVerbosityLevel>(1));
  auto updates = 0;
  auto transport = Td::MakeTdTransport();
  transport->start([&](std::uint64_t, Td::ObjectPtr) { ++updates; });
  // TDLib asks for its parameters first: the client is up and idle.
  auto late = false;
  const auto guard = g_timeout_add_seconds(10, +[](gpointer data) -> gboolean {
    *static_cast<bool *>(data) = true;
    return G_SOURCE_REMOVE;
  }, &late);
  while (!updates && !late) g_main_context_iteration(nullptr, TRUE);
  g_assert_cmpint(updates, >, 0);
  g_source_remove(guard);
  const auto start = std::chrono::steady_clock::now();
  transport = nullptr;
  const auto took = std::chrono::steady_clock::now() - start;
  g_test_message("TDLib transport closed in %lld ms",
                 static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
  g_assert_cmpint(std::chrono::duration_cast<std::chrono::milliseconds>(took).count(), <, 5000);
}

void DbKeyHelpers() {
  const auto mainKey = Td::DeriveDatabaseKey("master-secret", false);
  const auto mainAgain = Td::DeriveDatabaseKey("master-secret", false);
  const auto testKey = Td::DeriveDatabaseKey("master-secret", true);
  const auto otherKey = Td::DeriveDatabaseKey("other-secret", false);
  g_assert_cmpuint(mainKey.size(), ==, 32);
  g_assert_true(mainKey == mainAgain);
  g_assert_true(mainKey != testKey);
  g_assert_true(mainKey != otherKey);
  g_assert_true(Td::DeriveDatabaseKey("", false).empty());

  const auto raw = std::string("\x00\x01\x7f\x80\xff", 5);
  const auto hex = Td::EncodeHexKey(raw);
  g_assert_cmpstr(hex.c_str(), ==, "00017f80ff");
  g_assert_true(Td::DecodeHexKey(hex) == raw);
  g_assert_true(Td::DecodeHexKey("00FF") == std::string("\x00\xff", 2));
  g_assert_true(Td::DecodeHexKey("").empty());
  g_assert_true(Td::DecodeHexKey("abc").empty());
  g_assert_true(Td::DecodeHexKey("zz").empty());

  auto sensitive = std::string("secret-bytes");
  Td::ClearSensitive(sensitive);
  g_assert_true(sensitive.empty());
}

void ResolveDatabaseKeyWithoutKeyring() {
  const auto *oldBus = g_getenv("DBUS_SESSION_BUS_ADDRESS");
  const auto savedBus = oldBus ? std::optional<std::string>(oldBus) : std::nullopt;
  g_setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent-contrail-db-key-test", TRUE);
  Td::ClearCachedDatabaseKey();

  auto done = false;
  auto resolved = Td::DatabaseKey();
  Td::ResolveDatabaseKey([&](Td::DatabaseKey key) {
    resolved = std::move(key);
    done = true;
  });
  auto timedOut = false;
  const auto guard = g_timeout_add_seconds(5, +[](gpointer data) -> gboolean {
    *static_cast<bool *>(data) = true;
    return G_SOURCE_REMOVE;
  }, &timedOut);
  while (!done && !timedOut) g_main_context_iteration(nullptr, TRUE);
  g_source_remove(guard);
  g_assert_false(timedOut);
  g_assert_true(done);
  g_assert_true(resolved.state == Td::DatabaseKey::State::None);
  g_assert_true(resolved.bytes.empty());

  Td::ClearCachedDatabaseKey();
  if (savedBus) g_setenv("DBUS_SESSION_BUS_ADDRESS", savedBus->c_str(), TRUE);
  else g_unsetenv("DBUS_SESSION_BUS_ADDRESS");
}

void ResolveDatabaseKeyViaSecretService() {
  g_autofree gchar *dbusDaemon = g_find_program_in_path("dbus-daemon");
  if (!dbusDaemon) {
    g_test_skip("no dbus-daemon");
    return;
  }

  const auto *oldBus = g_getenv("DBUS_SESSION_BUS_ADDRESS");
  const auto savedBus = oldBus ? std::optional<std::string>(oldBus) : std::nullopt;
  auto *dbus = g_test_dbus_new(G_TEST_DBUS_NONE);
  g_test_dbus_up(dbus);

  GError *error = nullptr;
  auto *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
  g_assert_no_error(error);
  g_assert_nonnull(bus);

  struct MockState {
    GDBusConnection *bus = nullptr;
    bool collectionLocked = true;
    bool dismissPrompt = true;
    bool hasItem = false;
    std::string storedSecret;
  } mock{bus};

  static constexpr char kXml[] = R"(
<node>
  <interface name='org.freedesktop.Secret.Service'>
    <method name='OpenSession'>
      <arg type='s' name='algorithm' direction='in'/>
      <arg type='v' name='input' direction='in'/>
      <arg type='v' name='output' direction='out'/>
      <arg type='o' name='result' direction='out'/>
    </method>
    <method name='SearchItems'>
      <arg type='a{ss}' name='attributes' direction='in'/>
      <arg type='ao' name='unlocked' direction='out'/>
      <arg type='ao' name='locked' direction='out'/>
    </method>
    <method name='Unlock'>
      <arg type='ao' name='objects' direction='in'/>
      <arg type='ao' name='unlocked' direction='out'/>
      <arg type='o' name='prompt' direction='out'/>
    </method>
    <method name='ReadAlias'>
      <arg type='s' name='name' direction='in'/>
      <arg type='o' name='collection' direction='out'/>
    </method>
  </interface>
  <interface name='org.freedesktop.Secret.Collection'>
    <property name='Locked' type='b' access='read'/>
    <method name='CreateItem'>
      <arg type='a{sv}' name='properties' direction='in'/>
      <arg type='(oayays)' name='secret' direction='in'/>
      <arg type='b' name='replace' direction='in'/>
      <arg type='o' name='item' direction='out'/>
      <arg type='o' name='prompt' direction='out'/>
    </method>
  </interface>
  <interface name='org.freedesktop.Secret.Item'>
    <method name='GetSecret'>
      <arg type='o' name='session' direction='in'/>
      <arg type='(oayays)' name='secret' direction='out'/>
    </method>
  </interface>
  <interface name='org.freedesktop.Secret.Prompt'>
    <method name='Prompt'>
      <arg type='s' name='window_id' direction='in'/>
    </method>
    <signal name='Completed'>
      <arg type='b' name='dismissed'/>
      <arg type='v' name='result'/>
    </signal>
  </interface>
  <interface name='org.freedesktop.Secret.Session'>
    <method name='Close'/>
  </interface>
</node>)";

  auto *node = g_dbus_node_info_new_for_xml(kXml, &error);
  g_assert_no_error(error);

  const GDBusInterfaceVTable serviceVTable = {
      +[](GDBusConnection *, const gchar *, const gchar *, const gchar *, const gchar *method, GVariant *,
          GDBusMethodInvocation *inv, gpointer userData) {
        auto &st = *static_cast<MockState *>(userData);
        if (g_strcmp0(method, "OpenSession") == 0) {
          g_dbus_method_invocation_return_value(
              inv, g_variant_new("(vo)", g_variant_new_string(""), "/org/freedesktop/secrets/session/s1"));
        } else if (g_strcmp0(method, "SearchItems") == 0) {
          GVariantBuilder unlocked, locked;
          g_variant_builder_init(&unlocked, G_VARIANT_TYPE("ao"));
          g_variant_builder_init(&locked, G_VARIANT_TYPE("ao"));
          if (st.hasItem) {
            g_variant_builder_add(st.collectionLocked ? &locked : &unlocked, "o", "/org/freedesktop/secrets/item/1");
          }
          g_dbus_method_invocation_return_value(inv, g_variant_new("(aoao)", &unlocked, &locked));
        } else if (g_strcmp0(method, "Unlock") == 0) {
          GVariantBuilder unlocked;
          g_variant_builder_init(&unlocked, G_VARIANT_TYPE("ao"));
          g_dbus_method_invocation_return_value(
              inv, g_variant_new("(aoo)", &unlocked, "/org/freedesktop/secrets/prompt/p1"));
        } else if (g_strcmp0(method, "ReadAlias") == 0) {
          g_dbus_method_invocation_return_value(inv, g_variant_new("(o)", "/org/freedesktop/secrets/collection/default"));
        }
      },
      nullptr, nullptr, {nullptr},
  };

  const GDBusInterfaceVTable collectionVTable = {
      +[](GDBusConnection *, const gchar *, const gchar *, const gchar *, const gchar *method, GVariant *params,
          GDBusMethodInvocation *inv, gpointer userData) {
        auto &st = *static_cast<MockState *>(userData);
        if (g_strcmp0(method, "CreateItem") == 0) {
          auto *secret = g_variant_get_child_value(params, 1);
          auto *valVar = g_variant_get_child_value(secret, 2);
          gsize len = 0;
          const auto *ptr = static_cast<const char *>(g_variant_get_fixed_array(valVar, &len, 1));
          st.storedSecret.assign(ptr, len);
          st.hasItem = true;
          g_variant_unref(valVar);
          g_variant_unref(secret);
          g_dbus_method_invocation_return_value(
              inv, g_variant_new("(oo)", "/org/freedesktop/secrets/item/1", "/"));
        }
      },
      +[](GDBusConnection *, const gchar *, const gchar *, const gchar *, const gchar *prop, GError **,
          gpointer userData) -> GVariant * {
        auto &st = *static_cast<MockState *>(userData);
        return g_strcmp0(prop, "Locked") == 0 ? g_variant_new_boolean(st.collectionLocked ? TRUE : FALSE) : nullptr;
      },
      nullptr, {nullptr},
  };

  const GDBusInterfaceVTable itemVTable = {
      +[](GDBusConnection *, const gchar *, const gchar *, const gchar *, const gchar *method, GVariant *,
          GDBusMethodInvocation *inv, gpointer userData) {
        auto &st = *static_cast<MockState *>(userData);
        if (g_strcmp0(method, "GetSecret") == 0) {
          auto *empty = g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, nullptr, 0, 1);
          auto *val = g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, st.storedSecret.data(), st.storedSecret.size(), 1);
          auto *tuple = g_variant_new("(o@ay@ays)", "/org/freedesktop/secrets/session/s1", empty, val, "text/plain");
          g_dbus_method_invocation_return_value(inv, g_variant_new("(@(oayays))", tuple));
        }
      },
      nullptr, nullptr, {nullptr},
  };

  const GDBusInterfaceVTable promptVTable = {
      +[](GDBusConnection *, const gchar *, const gchar *, const gchar *, const gchar *method, GVariant *,
          GDBusMethodInvocation *inv, gpointer userData) {
        auto *st = static_cast<MockState *>(userData);
        if (g_strcmp0(method, "Prompt") == 0) {
          g_dbus_method_invocation_return_value(inv, nullptr);
          g_idle_add_once(+[](gpointer data) {
            auto &s = *static_cast<MockState *>(data);
            if (!s.dismissPrompt) s.collectionLocked = false;
            g_dbus_connection_emit_signal(
                s.bus, nullptr, "/org/freedesktop/secrets/prompt/p1", "org.freedesktop.Secret.Prompt", "Completed",
                g_variant_new("(bv)", s.dismissPrompt ? TRUE : FALSE, g_variant_new_string("")), nullptr);
          }, st);
        }
      },
      nullptr, nullptr, {nullptr},
  };

  const GDBusInterfaceVTable sessionVTable = {
      +[](GDBusConnection *, const gchar *, const gchar *, const gchar *, const gchar *method, GVariant *,
          GDBusMethodInvocation *inv, gpointer) {
        if (g_strcmp0(method, "Close") == 0) g_dbus_method_invocation_return_value(inv, nullptr);
      },
      nullptr, nullptr, {nullptr},
  };

  const auto regService = g_dbus_connection_register_object(
      bus, "/org/freedesktop/secrets", g_dbus_node_info_lookup_interface(node, "org.freedesktop.Secret.Service"),
      &serviceVTable, &mock, nullptr, &error);
  g_assert_no_error(error);
  const auto regCollection = g_dbus_connection_register_object(
      bus, "/org/freedesktop/secrets/collection/default",
      g_dbus_node_info_lookup_interface(node, "org.freedesktop.Secret.Collection"), &collectionVTable, &mock, nullptr,
      &error);
  g_assert_no_error(error);
  const auto regItem = g_dbus_connection_register_object(
      bus, "/org/freedesktop/secrets/item/1", g_dbus_node_info_lookup_interface(node, "org.freedesktop.Secret.Item"),
      &itemVTable, &mock, nullptr, &error);
  g_assert_no_error(error);
  const auto regPrompt = g_dbus_connection_register_object(
      bus, "/org/freedesktop/secrets/prompt/p1",
      g_dbus_node_info_lookup_interface(node, "org.freedesktop.Secret.Prompt"), &promptVTable, &mock, nullptr, &error);
  g_assert_no_error(error);
  const auto regSession = g_dbus_connection_register_object(
      bus, "/org/freedesktop/secrets/session/s1",
      g_dbus_node_info_lookup_interface(node, "org.freedesktop.Secret.Session"), &sessionVTable, &mock, nullptr, &error);
  g_assert_no_error(error);

  auto nameOwned = false;
  const auto ownerId = g_bus_own_name_on_connection(
      bus, "org.freedesktop.secrets", G_BUS_NAME_OWNER_FLAGS_NONE,
      +[](GDBusConnection *, const gchar *, gpointer data) { *static_cast<bool *>(data) = true; }, nullptr,
      &nameOwned, nullptr);

  auto pumpUntil = [](auto &&pred) {
    auto timedOut = false;
    const auto guard = g_timeout_add_seconds(5, +[](gpointer data) -> gboolean {
      *static_cast<bool *>(data) = true;
      return G_SOURCE_REMOVE;
    }, &timedOut);
    while (!pred() && !timedOut) g_main_context_iteration(nullptr, TRUE);
    g_source_remove(guard);
    g_assert_false(timedOut);
  };
  pumpUntil([&] { return nameOwned; });

  auto resolveFresh = [&] {
    auto done = false;
    auto key = Td::DatabaseKey();
    Td::ResolveDatabaseKey([&](Td::DatabaseKey resolved) {
      key = std::move(resolved);
      done = true;
    }, true);
    pumpUntil([&] { return done; });
    return key;
  };

  // 1. Locked collection + dismissed prompt -> KeyringLocked (exercises Properties.Get (v) + Unlock + Prompt).
  mock.collectionLocked = true;
  mock.dismissPrompt = true;
  const auto lockedKey = resolveFresh();
  g_assert_true(lockedKey.state == Td::DatabaseKey::State::Locked);
  g_assert_false(mock.hasItem);

  // 2. Approved prompt -> unlocks collection, creates item, returns 32-byte key.
  mock.dismissPrompt = false;
  const auto createdKey = resolveFresh();
  g_assert_true(createdKey.state == Td::DatabaseKey::State::Ready);
  g_assert_cmpuint(createdKey.bytes.size(), ==, 32);
  g_assert_true(mock.hasItem);

  // 3. Subsequent fresh resolution -> SearchItems + GetSecret returns the exact same key.
  const auto fetchedKey = resolveFresh();
  g_assert_true(fetchedKey.state == Td::DatabaseKey::State::Ready);
  g_assert_true(fetchedKey.bytes == createdKey.bytes);

  Td::ClearCachedDatabaseKey();
  g_bus_unown_name(ownerId);
  while (g_main_context_iteration(nullptr, FALSE)) {}
  g_dbus_connection_unregister_object(bus, regSession);
  g_dbus_connection_unregister_object(bus, regPrompt);
  g_dbus_connection_unregister_object(bus, regItem);
  g_dbus_connection_unregister_object(bus, regCollection);
  g_dbus_connection_unregister_object(bus, regService);
  g_dbus_node_info_unref(node);
  g_object_unref(bus);
  g_test_dbus_down(dbus);
  g_object_unref(dbus);
  if (savedBus) g_setenv("DBUS_SESSION_BUS_ADDRESS", savedBus->c_str(), TRUE);
  else g_unsetenv("DBUS_SESSION_BUS_ADDRESS");
}

void SessionEncryptionScripted() {
  const auto key = std::string(32, 'k');
  // Legacy fallback + in-place migration once ready.
  {
    auto state = ScriptedTransport::State();
    auto dbError = std::optional<Td::DatabaseError>();
    auto session = Td::Session(std::make_unique<ScriptedTransport>(state),
                               {g_get_tmp_dir() + std::string("/contrail-scripted-enc"), "en", "test",
                                [&](bool, std::function<void(Td::DatabaseKey)> done) {
                                  done(Td::DatabaseKey{Td::DatabaseKey::State::Ready, key});
                                }});
    session.setDatabaseErrorHandler([&](Td::DatabaseError error) { dbError = error; });
    state.sink(0, api::make_object<api::updateAuthorizationState>(
                      api::make_object<api::authorizationStateWaitTdlibParameters>()));

    const auto first = std::ranges::find_if(state.functions, [](const auto &item) {
      return item.second && item.second->get_id() == api::setTdlibParameters::ID;
    });
    g_assert_true(first != state.functions.end());
    g_assert_true(static_cast<const api::setTdlibParameters &>(*first->second).database_encryption_key_ == key);
    const auto firstId = first->first;
    state.functions.clear();

    state.sink(firstId, api::make_object<api::error>(401, "Wrong database encryption key"));
    const auto fallback = std::ranges::find_if(state.functions, [](const auto &item) {
      return item.second && item.second->get_id() == api::setTdlibParameters::ID;
    });
    g_assert_true(fallback != state.functions.end());
    g_assert_true(static_cast<const api::setTdlibParameters &>(*fallback->second).database_encryption_key_.empty());
    state.sink(fallback->first, api::make_object<api::ok>());
    g_assert_false(dbError.has_value());
    state.functions.clear();

    state.sink(0, api::make_object<api::updateAuthorizationState>(api::make_object<api::authorizationStateReady>()));
    const auto migrate = std::ranges::find_if(state.functions, [](const auto &item) {
      return item.second && item.second->get_id() == api::setDatabaseEncryptionKey::ID;
    });
    g_assert_true(migrate != state.functions.end());
    g_assert_true(static_cast<const api::setDatabaseEncryptionKey &>(*migrate->second).new_encryption_key_ == key);
  }

  // Wrong key: both the keyring key and legacy empty key return 401 -> WrongKey, never closed.
  {
    auto state = ScriptedTransport::State();
    auto dbError = std::optional<Td::DatabaseError>();
    auto closed = false;
    auto session = Td::Session(std::make_unique<ScriptedTransport>(state),
                               {g_get_tmp_dir() + std::string("/contrail-scripted-wrong"), "en", "test",
                                [&](bool, std::function<void(Td::DatabaseKey)> done) {
                                  done(Td::DatabaseKey{Td::DatabaseKey::State::Ready, key});
                                }});
    session.setDatabaseErrorHandler([&](Td::DatabaseError error) { dbError = error; });
    session.setClosedHandler([&](bool) { closed = true; });
    state.sink(0, api::make_object<api::updateAuthorizationState>(
                      api::make_object<api::authorizationStateWaitTdlibParameters>()));
    const auto firstId = state.functions.back().first;
    state.sink(firstId, api::make_object<api::error>(401, "Wrong database encryption key"));
    const auto secondId = state.functions.back().first;
    g_assert_cmpuint(secondId, !=, firstId);
    state.sink(secondId, api::make_object<api::error>(401, "Wrong database encryption key"));
    g_assert_true(dbError == Td::DatabaseError::WrongKey);
    g_assert_false(closed);
  }

  // Locked keyring: reports KeyringLocked without calling setTdlibParameters, then retryOpen() opens with key.
  {
    auto state = ScriptedTransport::State();
    auto dbError = std::optional<Td::DatabaseError>();
    auto locked = true;
    auto session = Td::Session(std::make_unique<ScriptedTransport>(state),
                               {g_get_tmp_dir() + std::string("/contrail-scripted-locked"), "en", "test",
                                [&](bool, std::function<void(Td::DatabaseKey)> done) {
                                  done(locked ? Td::DatabaseKey{Td::DatabaseKey::State::Locked, {}}
                                              : Td::DatabaseKey{Td::DatabaseKey::State::Ready, key});
                                }});
    session.setDatabaseErrorHandler([&](Td::DatabaseError error) { dbError = error; });
    state.sink(0, api::make_object<api::updateAuthorizationState>(
                      api::make_object<api::authorizationStateWaitTdlibParameters>()));
    g_assert_true(dbError == Td::DatabaseError::KeyringLocked);
    const auto paramsCount = std::ranges::count_if(state.sent, [](const auto &item) {
      return item.second == api::setTdlibParameters::ID;
    });
    g_assert_cmpint(paramsCount, ==, 0);

    locked = false;
    dbError.reset();
    session.retryOpen();
    const auto afterRetry = std::ranges::find_if(state.functions, [](const auto &item) {
      return item.second && item.second->get_id() == api::setTdlibParameters::ID;
    });
    g_assert_true(afterRetry != state.functions.end());
    g_assert_true(static_cast<const api::setTdlibParameters &>(*afterRetry->second).database_encryption_key_ == key);
  }
}

void SessionEncryptionRealDb() {
  td::ClientManager::execute(api::make_object<api::setLogVerbosityLevel>(1));

  struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const char *prefix) {
      g_autofree auto *tmpl = g_build_filename(g_get_tmp_dir(), prefix, nullptr);
      auto *dir = g_mkdtemp(tmpl);
      g_assert_nonnull(dir);
      path = dir;
    }
    ~TempDir() {
      std::error_code ec;
      std::filesystem::remove_all(path, ec);
    }
  };

  auto runUntil = [](auto &&done) {
    auto timedOut = false;
    const auto guard = g_timeout_add_seconds(15, +[](gpointer data) -> gboolean {
      *static_cast<bool *>(data) = true;
      return G_SOURCE_REMOVE;
    }, &timedOut);
    while (!done() && !timedOut) g_main_context_iteration(nullptr, TRUE);
    g_source_remove(guard);
    g_assert_false(timedOut);
  };

  const auto key1 = Td::DeriveDatabaseKey("test-key-one", false);
  const auto key2 = Td::DeriveDatabaseKey("test-key-two", false);
  auto encryptedDir = TempDir("contrail-db-enc-XXXXXX");

  // 1. Start twice with the same key opens the DB.
  for (int run = 0; run < 2; ++run) {
    auto waitPhone = false;
    auto dbError = std::optional<Td::DatabaseError>();
    auto session = Td::Session(Td::MakeTdTransport(),
                               {encryptedDir.path.string(), "en", "test",
                                [&](bool, std::function<void(Td::DatabaseKey)> done) {
                                  done(Td::DatabaseKey{Td::DatabaseKey::State::Ready, key1});
                                }});
    session.setAuthorizationHandler([&](api::AuthorizationState &state) {
      if (state.get_id() == api::authorizationStateWaitPhoneNumber::ID) waitPhone = true;
    });
    session.setDatabaseErrorHandler([&](Td::DatabaseError error) { dbError = error; });
    runUntil([&] { return waitPhone || dbError.has_value(); });
    g_assert_false(dbError.has_value());
    g_assert_true(waitPhone);
    g_assert_true(std::filesystem::exists(encryptedDir.path / "td.binlog"));
  }

  // 2. Wrong key shows an error instead of re-creating the account; retrying with the right key still opens it.
  {
    auto key = key2;
    auto waitPhone = false;
    auto closed = false;
    auto dbError = std::optional<Td::DatabaseError>();
    auto session = Td::Session(Td::MakeTdTransport(),
                               {encryptedDir.path.string(), "en", "test",
                                [&](bool, std::function<void(Td::DatabaseKey)> done) {
                                  done(Td::DatabaseKey{Td::DatabaseKey::State::Ready, key});
                                }});
    session.setAuthorizationHandler([&](api::AuthorizationState &state) {
      if (state.get_id() == api::authorizationStateWaitPhoneNumber::ID) waitPhone = true;
    });
    session.setClosedHandler([&](bool) { closed = true; });
    session.setDatabaseErrorHandler([&](Td::DatabaseError error) { dbError = error; });
    runUntil([&] { return waitPhone || dbError.has_value() || closed; });
    g_assert_true(dbError == Td::DatabaseError::WrongKey);
    g_assert_false(waitPhone);
    g_assert_false(closed);

    key = key1;
    dbError.reset();
    session.retryOpen();
    runUntil([&] { return waitPhone || dbError.has_value(); });
    g_assert_false(dbError.has_value());
    g_assert_true(waitPhone);
  }

  // 3. Missing keyring on an encrypted DB shows KeyMissing instead of wiping, and retries with key1.
  {
    auto available = false;
    auto waitPhone = false;
    auto closed = false;
    auto dbError = std::optional<Td::DatabaseError>();
    auto session = Td::Session(Td::MakeTdTransport(),
                               {encryptedDir.path.string(), "en", "test",
                                [&](bool, std::function<void(Td::DatabaseKey)> done) {
                                  done(available ? Td::DatabaseKey{Td::DatabaseKey::State::Ready, key1}
                                                 : Td::DatabaseKey{Td::DatabaseKey::State::None, {}});
                                }});
    session.setAuthorizationHandler([&](api::AuthorizationState &state) {
      if (state.get_id() == api::authorizationStateWaitPhoneNumber::ID) waitPhone = true;
    });
    session.setClosedHandler([&](bool) { closed = true; });
    session.setDatabaseErrorHandler([&](Td::DatabaseError error) { dbError = error; });
    runUntil([&] { return waitPhone || dbError.has_value() || closed; });
    g_assert_true(dbError == Td::DatabaseError::KeyMissing);
    g_assert_false(waitPhone);
    g_assert_false(closed);

    available = true;
    dbError.reset();
    session.retryOpen();
    runUntil([&] { return waitPhone || dbError.has_value(); });
    g_assert_false(dbError.has_value());
    g_assert_true(waitPhone);
  }

  // 4. Locked keyring shows KeyringLocked and retries cleanly once unlocked.
  {
    auto locked = true;
    auto waitPhone = false;
    auto dbError = std::optional<Td::DatabaseError>();
    auto session = Td::Session(Td::MakeTdTransport(),
                               {encryptedDir.path.string(), "en", "test",
                                [&](bool, std::function<void(Td::DatabaseKey)> done) {
                                  done(locked ? Td::DatabaseKey{Td::DatabaseKey::State::Locked, {}}
                                              : Td::DatabaseKey{Td::DatabaseKey::State::Ready, key1});
                                }});
    session.setAuthorizationHandler([&](api::AuthorizationState &state) {
      if (state.get_id() == api::authorizationStateWaitPhoneNumber::ID) waitPhone = true;
    });
    session.setDatabaseErrorHandler([&](Td::DatabaseError error) { dbError = error; });
    runUntil([&] { return waitPhone || dbError.has_value(); });
    g_assert_true(dbError == Td::DatabaseError::KeyringLocked);
    g_assert_false(waitPhone);

    locked = false;
    dbError.reset();
    session.retryOpen();
    runUntil([&] { return waitPhone || dbError.has_value(); });
    g_assert_false(dbError.has_value());
    g_assert_true(waitPhone);
  }

  // 5. Legacy unencrypted DB still opens cleanly when a keyring key is introduced.
  auto legacyDir = TempDir("contrail-db-legacy-XXXXXX");
  {
    auto waitPhone = false;
    auto session = Td::Session(Td::MakeTdTransport(), {legacyDir.path.string(), "en", "test"});
    session.setAuthorizationHandler([&](api::AuthorizationState &state) {
      if (state.get_id() == api::authorizationStateWaitPhoneNumber::ID) waitPhone = true;
    });
    runUntil([&] { return waitPhone; });
  }
  {
    auto waitPhone = false;
    auto dbError = std::optional<Td::DatabaseError>();
    auto session = Td::Session(Td::MakeTdTransport(),
                               {legacyDir.path.string(), "en", "test",
                                [&](bool, std::function<void(Td::DatabaseKey)> done) {
                                  done(Td::DatabaseKey{Td::DatabaseKey::State::Ready, key1});
                                }});
    session.setAuthorizationHandler([&](api::AuthorizationState &state) {
      if (state.get_id() == api::authorizationStateWaitPhoneNumber::ID) waitPhone = true;
    });
    session.setDatabaseErrorHandler([&](Td::DatabaseError error) { dbError = error; });
    runUntil([&] { return waitPhone || dbError.has_value(); });
    g_assert_false(dbError.has_value());
    g_assert_true(waitPhone);
  }
}

}  // namespace
}  // namespace Contrail

int main(int argc, char **argv) {
  using namespace Contrail;
  g_test_init(&argc, &argv, nullptr);
  g_test_add_func("/db-key/helpers", DbKeyHelpers);
  g_test_add_func("/db-key/no-keyring", ResolveDatabaseKeyWithoutKeyring);
  g_test_add_func("/db-key/secret-service", ResolveDatabaseKeyViaSecretService);
  g_test_add_func("/client/answers", AnswerReachesItsRequest);
  g_test_add_func("/client/closed-view", AnswerAfterTheViewClosedIsDropped);
  g_test_add_func("/client/reset", ResetDropsWhatWasAskedBefore);
  g_test_add_func("/client/errors", ErrorsGoToTheirHandler);
  g_test_add_func("/client/actions", ActionsWithoutAnswerTellTheirErrors);
  g_test_add_func("/client/error-texts", RequestErrorTexts);
  g_test_add_func("/client/logged-error-texts", LoggedErrorTexts);
  g_test_add_func("/client/updates", UpdatesFollowTheirSubscribers);
  g_test_add_func("/session/lost", SessionAsksForTheParametersAndTellsALoss);
  g_test_add_func("/session/logout", LoggingOutOnPurposeIsNotALoss);
  g_test_add_func("/session/encryption-scripted", SessionEncryptionScripted);
  g_test_add_func("/strings/plurals", PluralRules);
  g_test_add_func("/strings/built-in", BuiltInStrings);
  g_test_add_func("/login/errors", LoginErrors);
  g_test_add_func("/transport/close", TdTransportClosesQuickly);
  g_test_add_func("/strings/pack-or-own", PackOrOwnStrings);
  g_test_add_func("/session/encryption-real-db", SessionEncryptionRealDb);
  return g_test_run();
}
