#pragma once

#include <glib.h>

typedef struct _GtkWidget GtkWidget;

namespace Contrail {

inline bool DebugPerfEnabled() {
  static const auto enabled = g_getenv("CONTRAIL_DEBUG") != nullptr;
  return enabled;
}

void AttachDebugFrameProbe(GtkWidget *window);
void ReportDebugPerf(GtkWidget *window, bool raw);
void RecordDebugWork(const char *name, gint64 start, unsigned items = 1);

class DebugWork {
 public:
  explicit DebugWork(const char *name)
      : _name(name), _start(DebugPerfEnabled() ? g_get_monotonic_time() : 0) {}
  ~DebugWork() {
    if (_start) RecordDebugWork(_name, _start);
  }

 private:
  const char *_name;
  gint64 _start;
};

}  // namespace Contrail
