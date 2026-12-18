// Active sessions ("Devices") page: review devices, confirm unconfirmed logins, terminate sessions, inactive TTL.
#pragma once

#include "app.hpp"
#include "td/privacy.hpp"
#include "td/store.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace Contrail {

class DevicesView final {
 public:
  explicit DevicesView(Td::Store &store);
  ~DevicesView();
  DevicesView(const DevicesView &) = delete;
  DevicesView &operator=(const DevicesView &) = delete;

  [[nodiscard]] AdwNavigationPage *page() const { return _page; }
  void reload();

  // "devices: loaded=1 ttl=180 current=\"...\" incomplete=[...] others=[...]" into the log.
  void debugState() const;
  void debugDetail(int index);
  void debugConfirm(int index);
  void debugTerminate(int index);
  void debugTerminateAll();
  void debugTtl(int days);

 private:
  void rebuild();
  void rebuildTtl();
  GtkWidget *makeSessionRow(const Td::SessionInfo &session, bool removable);
  void openDetail(const Td::SessionInfo &session);
  void detailClosed();
  void confirmTerminateOne(const Td::SessionInfo &session);
  void confirmTerminateAll();

  Td::Store &_store;
  Td::SessionsModel _model;
  AdwNavigationPage *_page = nullptr;
  GtkWidget *_refresh = nullptr;
  GtkWidget *_currentGroup = nullptr;
  GtkWidget *_terminateAllRow = nullptr;
  GtkWidget *_incompleteGroup = nullptr;
  GtkWidget *_otherGroup = nullptr;
  GtkWidget *_ttlRow = nullptr;
  std::vector<GtkWidget *> _currentRows;
  std::vector<GtkWidget *> _incompleteRows;
  std::vector<GtkWidget *> _otherRows;
  std::vector<std::int32_t> _ttlOptions;
  AdwDialog *_detail = nullptr;
  guint _detailSource = 0;
  SignalConnections _connections;
  SignalConnections _rowConnections;
  SignalConnections _detailConnections;
  std::shared_ptr<char> _alive = std::make_shared<char>();
  bool _syncing = false;
};

}  // namespace Contrail
