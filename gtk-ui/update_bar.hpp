// The update notice under the chat list, where Telegram Desktop shows its "Update Telegram" button: what
// UpdateWatch knows, with a button that updates or restarts and one that closes it. It never takes the screen.
#pragma once

#include <gtk/gtk.h>

#include <memory>

namespace Contrail {

class UpdateBar {
 public:
  UpdateBar();
  ~UpdateBar();
  UpdateBar(const UpdateBar &) = delete;
  UpdateBar &operator=(const UpdateBar &) = delete;

  [[nodiscard]] GtkWidget *widget() const { return _revealer; }

#ifdef CONTRAIL_TEST_HOOKS
  void debugState() const;
  void debugTap() const;      // As a tap on its button.
  void debugDismiss() const;  // As a tap on its close button.
#endif

 private:
  void refresh();

  GtkWidget *_revealer = nullptr;
  GtkWidget *_label = nullptr;
  GtkWidget *_button = nullptr;
  GtkWidget *_close = nullptr;
  std::shared_ptr<void> _watch;
};

}  // namespace Contrail
