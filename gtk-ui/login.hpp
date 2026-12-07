#pragma once

#include "app.hpp"
#include "td/client.hpp"
#include "td/store.hpp"

#include <memory>
#include <vector>

namespace Contrail {

class ProxyView;

// Sign-in: phone number -> code -> cloud password (if set) -> name (for a new account). TDLib leads: its
// authorization state decides the page, a page only sends the answer. Every page has the proxies in its header
// and says while TDLib is still connecting: without a proxy some networks never let it through.
class LoginView final {
 public:
  LoginView(Td::Session &session, Td::Store &store);
  ~LoginView();

  [[nodiscard]] GtkWidget *widget() const { return _root; }
  // A state that needs an answer from the user.
  void show(Td::api::AuthorizationState &state);
  // Another account is being added: a Cancel under the phone number leads back to the one before.
  void setCancel(std::function<void()> cancel);
  // The proxies of this client, over the page shown; Back leads to it as it was.
  void openProxy();
  [[nodiscard]] ProxyView *proxyView() const { return _proxy.get(); }
  // A proxy's link opened while signing in: asked, then added to this client and used.
  void confirmProxy(Td::api::object_ptr<Td::api::proxy> proxy);
  // Testing: the page before, as Back or a swipe.
  void debugBack();
  // "login: page=phone phone="+1555" connection="Connecting..." proxy-button=44x44 width=360" into the log: the
  // proxy button of the page shown, and the window's width.
  void debugState() const;
  // Testing: fills a step ("phone", "code", "password", "name First Last") and submits it; "type" only fills the
  // phone number in, "state" logs debugState().
  void debugSubmit(const std::string &step, const std::string &value);

 private:
  struct Page {
    AdwNavigationPage *page = nullptr;
    GtkWidget *title = nullptr;
    GtkWidget *description = nullptr;
    GtkWidget *error = nullptr;
    GtkWidget *button = nullptr;
    GtkWidget *header = nullptr;  // AdwWindowTitle: the page's title, the connection's state under it.
  };

  Page makePage(const std::string &title, const std::string &description, GtkWidget *group,
                std::function<void()> submit);
  void setBusy(Page &page, bool busy);
  void showError(Page &page, const std::string &text);
  void showFailure(Page &page, Td::api::error &error);
  // Shows a page, leaving only the phone page under it, so that Back always leads there.
  void open(Page &page, GtkWidget *focus);
  void send(Page &page, Td::FunctionPtr request);

  void buildPhonePage();
  void buildCodePage();
  void buildEmailPage();
  void buildEmailCodePage();
  void buildPasswordPage();
  void buildSignupPage();
  void prefillCallingCode();
  void connectionChanged();
  [[nodiscard]] std::string connectionText() const;

  void submitPhone();
  void submitCode();
  void submitEmail();
  void submitEmailCode();
  void submitPassword();
  void submitSignup();

  Td::Session &_session;
  Td::Store &_store;
  Td::Lifetime _lifetime;
  std::unique_ptr<ProxyView> _proxy;  // Made with the first tap; kept, it is small.
  std::vector<GtkWidget *> _headers;
  std::vector<GtkWidget *> _proxyButtons;  // One in each page's header.

  GtkWidget *_root = nullptr;
  AdwNavigationView *_nav = nullptr;

  Page _phonePage;
  Page _codePage;
  Page _emailPage;
  Page _emailCodePage;
  Page _passwordPage;
  Page _signupPage;
  GtkWidget *_phone = nullptr;
  GtkWidget *_cancel = nullptr;
  GtkWidget *_code = nullptr;
  GtkWidget *_email = nullptr;
  GtkWidget *_emailCode = nullptr;
  GtkWidget *_password = nullptr;
  GtkWidget *_firstName = nullptr;
  GtkWidget *_lastName = nullptr;
  bool _phoneEdited = false;
  bool _busy = false;
};

}  // namespace Contrail
