// User privacy settings page (phone number, last seen, profile photo, bio, birthday, forwards, calls, P2P, groups).
#pragma once

#include "app.hpp"
#include "td/privacy.hpp"
#include "td/store.hpp"

#include <array>
#include <string>

namespace Contrail {

class PrivacyView final {
 public:
  explicit PrivacyView(Td::Store &store);
  ~PrivacyView();
  PrivacyView(const PrivacyView &) = delete;
  PrivacyView &operator=(const PrivacyView &) = delete;

  [[nodiscard]] AdwNavigationPage *page() const { return _page; }
  void reload();

  // "privacy: phone=contacts find_phone=everyone ... p2p_calls=nobody ... find_visible=0" into the log.
  void debugState() const;
  void debugSet(const std::string &key, const std::string &level);

 private:
  void buildPhoneGroup(GtkWidget *prefs);
  void buildProfileGroup(GtkWidget *prefs);
  void buildCallsGroup(GtkWidget *prefs);
  GtkWidget *addRuleRow(GtkWidget *group, Td::PrivacySetting setting, const char *titleKey, bool p2pLabels = false);
  void sync();

  Td::Store &_store;
  Td::PrivacyModel _model;
  AdwNavigationPage *_page = nullptr;
  GtkWidget *_phoneGroup = nullptr;
  std::array<GtkWidget *, Td::kAllPrivacySettings.size()> _rows{};
  SignalConnections _connections;
  bool _syncing = false;
};

}  // namespace Contrail
