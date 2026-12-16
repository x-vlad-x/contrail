#include "local_state.hpp"

#include "legacy_settings.hpp"
#include "td/session.hpp"

#include <glib.h>

#include <algorithm>
#include <string>
#include <utility>

namespace Contrail {
namespace {

constexpr char kHiddenPinned[] = "hidden-pinned";
constexpr char kSettings[] = "settings";
constexpr char kAccounts[] = "accounts";
constexpr char kUpdates[] = "updates";

[[nodiscard]] const std::string &StatePath() {
  static const auto result = Td::DataDirectory() + "/contrail-state.ini";
  return result;
}

// The first start next to Contrail 0.3's data (contrail-data/tdata beside contrail-data/td): its settings page's
// switches and its language come along. Its folder is only read, so going back to 0.3 keeps working.
void CarryOverLegacySettings(GKeyFile *file) {
  auto *parent = g_path_get_dirname(Td::DataDirectory().c_str());
  auto *tdata = g_build_filename(parent, "tdata", nullptr);
  const auto legacy = ReadLegacySettings(tdata);
  g_free(tdata);
  g_free(parent);
  if (!legacy) return;
  g_key_file_set_boolean(file, kSettings, "notify", legacy->notify);
  g_key_file_set_boolean(file, kSettings, "sound", legacy->sound);
  g_key_file_set_boolean(file, kSettings, "preview", legacy->preview);
  g_key_file_set_boolean(file, kSettings, "background", legacy->background);
  if (!legacy->language.empty()) g_key_file_set_string(file, kSettings, "language", legacy->language.c_str());
  if (legacy->account) g_key_file_set_boolean(file, kSettings, "signed-in-before-tdlib", TRUE);
  g_message("Settings of Contrail 0.3 carried over");
}

// Read once, written whole on every change: it holds a few lines.
[[nodiscard]] GKeyFile *State() {
  static auto *file = [] {
    auto *result = g_key_file_new();
    const auto loaded = g_key_file_load_from_file(result, StatePath().c_str(), G_KEY_FILE_NONE, nullptr);
    if (!loaded && !g_file_test(StatePath().c_str(), G_FILE_TEST_EXISTS)) {
      CarryOverLegacySettings(result);
      if (g_key_file_has_group(result, kSettings)) {
        g_mkdir_with_parents(Td::DataDirectory().c_str(), 0700);
        auto *data = g_key_file_to_data(result, nullptr, nullptr);
        g_file_set_contents(StatePath().c_str(), data, -1, nullptr);
        g_free(data);
      }
    }
    return result;
  }();
  return file;
}

void Save() {
  GError *error = nullptr;
  // The accounts may change before TDLib has made the folder (on the first start, with a second account added).
  g_mkdir_with_parents(Td::DataDirectory().c_str(), 0700);
  if (!g_key_file_save_to_file(State(), StatePath().c_str(), &error)) {
    g_warning("State not saved: %s", error->message);
    g_error_free(error);
  }
}

[[nodiscard]] std::string ChatKey(std::int64_t chat, std::int32_t topic) {
  return topic ? std::to_string(chat) + "-" + std::to_string(topic) : std::to_string(chat);
}

[[nodiscard]] std::string PinnedGroup(int slot) {
  return slot == 1 ? kHiddenPinned : std::string(kHiddenPinned) + "-" + std::to_string(slot);
}

bool Flag(const char *key, bool fallback) {
  GError *error = nullptr;
  const auto value = g_key_file_get_boolean(State(), kSettings, key, &error);
  if (!error) return value;
  g_error_free(error);
  return fallback;
}

// Read once; the page changes it only through SetSettings.
AppSettings &CurrentSettings() {
  static auto result = [] {
    const auto defaults = AppSettings();
    return AppSettings{
        .notify = Flag("notify", defaults.notify),
        .sound = Flag("sound", defaults.sound),
        .preview = Flag("preview", defaults.preview),
        .background = Flag("background", defaults.background),
    };
  }();
  return result;
}

}  // namespace

const AppSettings &Settings() {
  return CurrentSettings();
}

void SetSettings(const AppSettings &settings) {
  CurrentSettings() = settings;
  g_key_file_set_boolean(State(), kSettings, "notify", settings.notify);
  g_key_file_set_boolean(State(), kSettings, "sound", settings.sound);
  g_key_file_set_boolean(State(), kSettings, "preview", settings.preview);
  g_key_file_set_boolean(State(), kSettings, "background", settings.background);
  Save();
}

std::string ChosenLanguage() {
  auto *value = g_key_file_get_string(State(), kSettings, "language", nullptr);
  auto result = std::string(value ? value : "");
  g_free(value);
  return result;
}

bool SignedInBeforeTdlib() {
  return Flag("signed-in-before-tdlib", false);
}

void ForgetSignedInBeforeTdlib() {
  if (g_key_file_remove_key(State(), kSettings, "signed-in-before-tdlib", nullptr)) Save();
}

std::string DismissedUpdate() {
  auto *value = g_key_file_get_string(State(), kUpdates, "dismissed", nullptr);
  auto result = std::string(value ? value : "");
  g_free(value);
  return result;
}

void SetDismissedUpdate(const std::string &key) {
  g_key_file_set_string(State(), kUpdates, "dismissed", key.c_str());
  Save();
}

std::vector<int> AccountSlots() {
  auto result = std::vector<int>();
  gsize count = 0;
  if (auto *values = g_key_file_get_integer_list(State(), kAccounts, "slots", &count, nullptr)) {
    for (gsize i = 0; i != count; ++i) {
      const auto slot = values[i];
      // A damaged list isn't taken at its word: the directories of what it names exist or not.
      if (slot >= 1 && slot <= kAccountsMax && std::ranges::find(result, slot) == result.end()) result.push_back(slot);
    }
    g_free(values);
    std::ranges::sort(result);
  }
  if (result.empty()) result.push_back(1);
  return result;
}

namespace {

void SaveSlots(const std::vector<int> &slots) {
  g_key_file_set_integer_list(State(), kAccounts, "slots", const_cast<int *>(slots.data()), slots.size());
}

std::string DisplayKey(int slot, const char *field) {
  return std::string(field) + "-" + std::to_string(slot);
}

}  // namespace

int ActiveAccountSlot() {
  const auto slots = AccountSlots();
  const auto active = g_key_file_get_integer(State(), kAccounts, "active", nullptr);
  return std::ranges::find(slots, active) == slots.end() ? slots.front() : active;
}

void SetActiveAccountSlot(int slot) {
  // What the file says, not ActiveAccountSlot(): that one falls back to the first slot for a slot gone, and the file
  // would keep naming the gone one.
  if (g_key_file_get_integer(State(), kAccounts, "active", nullptr) == slot) return;
  g_key_file_set_integer(State(), kAccounts, "active", slot);
  Save();
}

int AddAccountSlot() {
  auto slots = AccountSlots();
  if (int(slots.size()) >= kAccountsMax) return 0;
  auto slot = 1;
  while (std::ranges::find(slots, slot) != slots.end()) ++slot;
  slots.push_back(slot);
  std::ranges::sort(slots);
  SaveSlots(slots);
  Save();
  return slot;
}

void RemoveAccountSlot(int slot) {
  auto slots = AccountSlots();
  if (slots.size() == 1) return;
  const auto it = std::ranges::find(slots, slot);
  if (it == slots.end()) return;
  const auto active = ActiveAccountSlot();
  slots.erase(it);
  SaveSlots(slots);
  if (active == slot) g_key_file_set_integer(State(), kAccounts, "active", slots.front());
  ClearAccountDisplay(slot);
}

void ClearAccountDisplay(int slot) {
  for (const auto field : {"user", "name", "phone", "username"}) {
    g_key_file_remove_key(State(), kAccounts, DisplayKey(slot, field).c_str(), nullptr);
  }
  g_key_file_remove_group(State(), PinnedGroup(slot).c_str(), nullptr);
  Save();
}

AccountDisplay AccountDisplayOf(int slot) {
  auto result = AccountDisplay{.slot = slot};
  result.user = g_key_file_get_int64(State(), kAccounts, DisplayKey(slot, "user").c_str(), nullptr);
  for (const auto &[field, value] : {std::pair{"name", &result.name}, std::pair{"phone", &result.phone},
                                    std::pair{"username", &result.username}}) {
    auto *text = g_key_file_get_string(State(), kAccounts, DisplayKey(slot, field).c_str(), nullptr);
    if (text) *value = text;
    g_free(text);
  }
  return result;
}

void SetAccountDisplay(const AccountDisplay &display) {
  g_key_file_set_int64(State(), kAccounts, DisplayKey(display.slot, "user").c_str(), display.user);
  g_key_file_set_string(State(), kAccounts, DisplayKey(display.slot, "name").c_str(), display.name.c_str());
  g_key_file_set_string(State(), kAccounts, DisplayKey(display.slot, "phone").c_str(), display.phone.c_str());
  g_key_file_set_string(State(), kAccounts, DisplayKey(display.slot, "username").c_str(), display.username.c_str());
  Save();
}

std::int64_t HiddenPinnedMessage(int slot, std::int64_t chat, std::int32_t topic) {
  return g_key_file_get_int64(State(), PinnedGroup(slot).c_str(), ChatKey(chat, topic).c_str(), nullptr);
}

void SetHiddenPinnedMessage(int slot, std::int64_t chat, std::int32_t topic, std::int64_t message) {
  const auto group = PinnedGroup(slot);
  const auto key = ChatKey(chat, topic);
  if (message) {
    g_key_file_set_int64(State(), group.c_str(), key.c_str(), message);
  } else if (!g_key_file_remove_key(State(), group.c_str(), key.c_str(), nullptr)) {
    return;
  }
  Save();
}

}  // namespace Contrail
