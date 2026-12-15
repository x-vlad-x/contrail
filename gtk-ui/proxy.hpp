// The proxy servers TDLib connects through: SOCKS5, HTTP and MTProto, in the settings and on the login.
#pragma once

#include "app.hpp"
#include "td/store.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Contrail {

class MainWindow;

// The list of proxies TDLib keeps, which one is used and whether it answers; adding, editing and removing them.
// Only a page: whoever shows it pushes it into a navigation view of its own (the settings', the login's).
class ProxyView final {
 public:
  explicit ProxyView(Td::Store &store);
  ~ProxyView();
  ProxyView(const ProxyView &) = delete;
  ProxyView &operator=(const ProxyView &) = delete;

  [[nodiscard]] AdwNavigationPage *page() const { return _page; }
  // TDLib's list asked for again: proxies may have been added elsewhere (a link) while the page was away.
  void reload();

  // "proxy: use=1 [0 socks5 good.example:1080 enabled status="online"] ..." into the log.
  void debugState() const;
  // "TYPE SERVER PORT [SECRET | USER PASSWORD]" typed into the dialog of a new one (or of proxy N with edit) and saved.
  void debugAdd(const std::string &arguments, int edit = -1);
  void debugUse(bool use);
  void debugEnable(int index);
  void debugRemove(int index);

 private:
  struct Entry {
    std::int32_t id = 0;
    Td::api::object_ptr<Td::api::proxy> proxy;
    bool enabled = false;
    std::int32_t lastUsed = 0;
    std::string ping;  // Its status: checking, available or not.
  };
  class Editor;

  void loaded(Td::api::addedProxies &proxies);
  void rebuild();
  void refreshStatus();
  void ping(std::int32_t id);
  void enable(std::int32_t id);
  void remove(std::int32_t id);
  void useChanged(bool use);
  void edit(const Entry *entry);
  void editorClosed();
  [[nodiscard]] std::string status(const Entry &entry) const;

  Td::Store &_store;
  AdwNavigationPage *_page = nullptr;
  GtkWidget *_use = nullptr;
  GtkWidget *_group = nullptr;
  GtkWidget *_calls = nullptr;  // What a proxy means for calls, shown while one is on.
  std::vector<GtkWidget *> _rows;
  std::vector<Entry> _entries;
  std::unique_ptr<Editor> _editor;
  guint _editorSource = 0;
  bool _syncing = false;  // The switch set from TDLib's list, not by a tap.
  Td::Lifetime _lifetime;
};

// A tg://proxy or t.me/proxy link: a question over `parent`, then `add` adds the proxy and uses it.
void ConfirmAddProxy(GtkWidget *parent, Td::api::object_ptr<Td::api::proxy> proxy,
                     std::function<void(Td::api::object_ptr<Td::api::proxy>)> add);
// The same for the account shown in the window, once signed in.
void ConfirmAddProxy(MainWindow &window, Td::api::object_ptr<Td::api::proxy> proxy);

// "SOCKS5", "HTTP", "MTProto".
[[nodiscard]] std::string ProxyTypeName(const Td::api::ProxyType *type);

}  // namespace Contrail
