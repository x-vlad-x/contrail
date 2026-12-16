// What the interface remembers on this device between runs, beside TDLib's database: a small key file there.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Contrail {

// The accounts on this device, in the state file of the first one's directory ([accounts]). A slot is a number from
// 1 to kAccountsMax: its TDLib data lives in Td::AccountDirectory(slot). Without the group there is one account in
// slot 1, as before accounts could be added. Slot 1's directory stays whatever the list says: the state file and
// TDLib's log live there.
inline constexpr auto kAccountsMax = 5;

// What the lists show of an account before its TDLib client has told about it (and of an inactive one cheaply).
struct AccountDisplay {
  int slot = 0;
  std::int64_t user = 0;
  std::string name;
  std::string phone;  // Digits only, without the "+".
  std::string username;
};

[[nodiscard]] std::vector<int> AccountSlots();  // In order, never empty.
[[nodiscard]] int ActiveAccountSlot();  // One of AccountSlots().
void SetActiveAccountSlot(int slot);
// The lowest free slot, added to the list; 0 when kAccountsMax accounts are there already.
[[nodiscard]] int AddAccountSlot();
// Takes the slot out of the list (its display data too). The list never ends up empty: the last one stays.
void RemoveAccountSlot(int slot);
[[nodiscard]] AccountDisplay AccountDisplayOf(int slot);
void SetAccountDisplay(const AccountDisplay &display);
void ClearAccountDisplay(int slot);

// The pinned message that was the newest when the bar was hidden in a chat (or its topic), 0 if it never was. The
// bar stays hidden until another message is pinned there, as in Telegram Desktop.
[[nodiscard]] std::int64_t HiddenPinnedMessage(int slot, std::int64_t chat, std::int32_t topic);
void SetHiddenPinnedMessage(int slot, std::int64_t chat, std::int32_t topic, std::int64_t message);

// The settings page's switches. The defaults are Telegram Desktop's, as 0.3.1 had them.
struct AppSettings {
  bool notify = true;       // Notifications at all.
  bool sound = true;        // With the system's message sound.
  bool preview = true;      // The text of the message in them, or only who wrote.
  bool background = false;  // Closing the window keeps the app running: messages, notifications and calls come.
};
[[nodiscard]] const AppSettings &Settings();
void SetSettings(const AppSettings &settings);

// Contrail 0.3 (on Telegram Desktop) left its data beside this one: its switches and language were carried over at
// the first start (from contrail-data/tdata into [settings]); the language pack it used, empty for the system's.
[[nodiscard]] std::string ChosenLanguage();
// It had a signed-in account, which can't come along: the login page says why the user signs in again. Forgotten
// once signed in.
[[nodiscard]] bool SignedInBeforeTdlib();
void ForgetSignedInBeforeTdlib();

// The update notice the user closed last (updates.cpp, UpdateCheck::Decision::key), empty if none: it stays closed
// for that version.
[[nodiscard]] std::string DismissedUpdate();
void SetDismissedUpdate(const std::string &key);

}  // namespace Contrail
