// Contrail's own plain and plural string tables, and language-pack plural fallbacks.
#include "td/client.hpp"
#include "td/strings.hpp"

#include <td/telegram/Client.h>

#include <glib.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Contrail {
namespace {

namespace api = Td::api;

class ScriptedTransport final : public Td::Transport {
 public:
  struct State {
    Sink sink;
    std::vector<std::pair<std::uint64_t, std::int32_t>> sent;
  };

  explicit ScriptedTransport(State &state) : _state(state) {}
  void start(Sink sink) override { _state.sink = std::move(sink); }
  void send(std::uint64_t id, Td::FunctionPtr function) override { _state.sent.emplace_back(id, function->get_id()); }

 private:
  State &_state;
};

void SwitchLanguage(const std::string &language) {
  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto lifetime = Td::Lifetime();
  auto done = false;
  LoadStrings(client, lifetime, language, [&] { done = true; });
}

void OwnPlainStrings() {
  SwitchLanguage("en");
  auto text = Tr("contrail_accounts_limit");
  g_assert_cmpstr(text.c_str(), ==, "No more accounts can be added");
  text = Tr("contrail_accounts_logged_out_now", {{"account", "Alice"}});
  g_assert_cmpstr(text.c_str(), ==, "Logged out. Now: Alice");
  text = Tr("contrail_list_and_last", {{"first", "A, B"}, {"last", "C"}});
  g_assert_cmpstr(text.c_str(), ==, "A, B and C");
  text = Tr("contrail_distance_away", {{"distance", "50 m"}});
  g_assert_cmpstr(text.c_str(), ==, "50 m away");

  SwitchLanguage("ru");
  text = Tr("contrail_accounts_limit");
  g_assert_cmpstr(text.c_str(), ==, "Больше аккаунтов добавить нельзя");
  text = Tr("contrail_accounts_logged_out_now", {{"account", "Alice"}});
  g_assert_cmpstr(text.c_str(), ==, "Вы вышли. Открыт аккаунт: Alice");
  text = Tr("contrail_list_and_last", {{"first", "A, B"}, {"last", "C"}});
  g_assert_cmpstr(text.c_str(), ==, "A, B и C");

  SwitchLanguage("uk");
  text = Tr("contrail_accounts_limit");
  g_assert_cmpstr(text.c_str(), ==, "Досягнуто межі облікових записів");
  text = Tr("contrail_accounts_logged_out_now", {{"account", "Alice"}});
  g_assert_cmpstr(text.c_str(), ==, "Ви вийшли. Відкрито: Alice");
  text = Tr("contrail_list_and_last", {{"first", "A, B"}, {"last", "C"}});
  g_assert_cmpstr(text.c_str(), ==, "A, B і C");

  SwitchLanguage("de");
  text = Tr("contrail_accounts_limit");
  g_assert_cmpstr(text.c_str(), ==, "No more accounts can be added");

  SwitchLanguage("en");
}

void OwnPluralStrings() {
  SwitchLanguage("en");
  auto text = TrCount("contrail_unread_chats", 0);
  g_assert_cmpstr(text.c_str(), ==, "0 unread chats");
  text = TrCount("contrail_unread_chats", 1);
  g_assert_cmpstr(text.c_str(), ==, "1 unread chat");
  text = TrCount("contrail_unread_chats", 2);
  g_assert_cmpstr(text.c_str(), ==, "2 unread chats");
  text = TrCount("contrail_unread_chats", 21);
  g_assert_cmpstr(text.c_str(), ==, "21 unread chats");
  text = TrCount("contrail_unread_count", 10);
  g_assert_cmpstr(text.c_str(), ==, "10 unread");

  SwitchLanguage("ru");
  const std::pair<std::int64_t, const char *> russianCases[] = {
      {0, "0 непрочитанных чатов"},
      {1, "1 непрочитанный чат"},
      {2, "2 непрочитанных чата"},
      {4, "4 непрочитанных чата"},
      {5, "5 непрочитанных чатов"},
      {11, "11 непрочитанных чатов"},
      {12, "12 непрочитанных чатов"},
      {14, "14 непрочитанных чатов"},
      {21, "21 непрочитанный чат"},
      {22, "22 непрочитанных чата"},
      {25, "25 непрочитанных чатов"},
      {101, "101 непрочитанный чат"},
      {111, "111 непрочитанных чатов"},
  };
  for (const auto &[count, expected] : russianCases) {
    text = TrCount("contrail_unread_chats", count);
    g_assert_cmpstr(text.c_str(), ==, expected);
  }
  text = TrCount("contrail_unread_count", 1);
  g_assert_cmpstr(text.c_str(), ==, "1 непрочитанный");
  text = TrCount("contrail_unread_count", 2);
  g_assert_cmpstr(text.c_str(), ==, "2 непрочитанных");
  text = TrCount("contrail_unread_count", 5);
  g_assert_cmpstr(text.c_str(), ==, "5 непрочитанных");
  text = TrCount("contrail_unread_count", 21);
  g_assert_cmpstr(text.c_str(), ==, "21 непрочитанный");

  SwitchLanguage("uk");
  const std::pair<std::int64_t, const char *> ukrainianCases[] = {
      {0, "0 непрочитаних чатів"},
      {1, "1 непрочитаний чат"},
      {2, "2 непрочитані чати"},
      {4, "4 непрочитані чати"},
      {5, "5 непрочитаних чатів"},
      {11, "11 непрочитаних чатів"},
      {21, "21 непрочитаний чат"},
      {22, "22 непрочитані чати"},
  };
  for (const auto &[count, expected] : ukrainianCases) {
    text = TrCount("contrail_unread_chats", count);
    g_assert_cmpstr(text.c_str(), ==, expected);
  }

  // Fallback languages keep English's plural rule (French treats 0 as one, Japanese has no one).
  SwitchLanguage("fr");
  text = TrCount("contrail_unread_chats", 0);
  g_assert_cmpstr(text.c_str(), ==, "0 unread chats");
  text = TrCount("contrail_unread_chats", 1);
  g_assert_cmpstr(text.c_str(), ==, "1 unread chat");

  SwitchLanguage("ja");
  text = TrCount("contrail_unread_chats", 1);
  g_assert_cmpstr(text.c_str(), ==, "1 unread chat");
  text = TrCount("contrail_unread_chats", 2);
  g_assert_cmpstr(text.c_str(), ==, "2 unread chats");

  SwitchLanguage("en");
}

void PackPluralFallback() {
  SwitchLanguage("ja");
  auto text = TrCount("lng_sr_chat_unread", 1);
  g_assert_cmpstr(text.c_str(), ==, "1 new message");
  text = TrCount("lng_sr_chat_unread", 2);
  g_assert_cmpstr(text.c_str(), ==, "2 new messages");

  auto state = ScriptedTransport::State();
  auto client = Td::Client(std::make_unique<ScriptedTransport>(state));
  auto lifetime = Td::Lifetime();
  auto done = false;
  LoadStrings(client, lifetime, "ru", [&] { done = true; });
  g_assert_cmpuint(state.sent.size(), ==, 1);

  auto strings = std::vector<api::object_ptr<api::languagePackString>>();
  strings.push_back(api::make_object<api::languagePackString>(
      "lng_sr_chat_unread",
      api::make_object<api::languagePackStringValuePluralized>(
          "", "{count} новое сообщение", "", "{count} новых сообщения", "{count} новых сообщений",
          "{count} новых сообщений")));
  state.sink(state.sent[0].first, api::make_object<api::languagePackStrings>(std::move(strings)));
  g_assert_true(done);

  text = TrCount("lng_sr_chat_unread", 1);
  g_assert_cmpstr(text.c_str(), ==, "1 новое сообщение");
  text = TrCount("lng_sr_chat_unread", 2);
  g_assert_cmpstr(text.c_str(), ==, "2 новых сообщения");
  text = TrCount("lng_sr_chat_unread", 5);
  g_assert_cmpstr(text.c_str(), ==, "5 новых сообщений");
  text = TrCount("lng_sr_chat_unread", 11);
  g_assert_cmpstr(text.c_str(), ==, "11 новых сообщений");
  text = TrCount("lng_sr_chat_unread", 21);
  g_assert_cmpstr(text.c_str(), ==, "21 новое сообщение");

  done = false;
  LoadStrings(client, lifetime, "en", [&] { done = true; });
  g_assert_true(done);
  g_assert_cmpuint(state.sent.size(), ==, 1);
  text = TrCount("lng_sr_chat_unread", 1);
  g_assert_cmpstr(text.c_str(), ==, "1 new message");
  text = TrCount("lng_sr_chat_unread", 2);
  g_assert_cmpstr(text.c_str(), ==, "2 new messages");
}

}  // namespace
}  // namespace Contrail

int main(int argc, char **argv) {
  using namespace Contrail;
  g_test_init(&argc, &argv, nullptr);
  g_test_add_func("/strings/own-plain", OwnPlainStrings);
  g_test_add_func("/strings/own-plural", OwnPluralStrings);
  g_test_add_func("/strings/pack-plural-fallback", PackPluralFallback);
  return g_test_run();
}
