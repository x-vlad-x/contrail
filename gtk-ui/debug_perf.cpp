#include "debug_perf.hpp"

#include <gtk/gtk.h>
#include <dlfcn.h>

#include <algorithm>
#include <array>
#include <map>
#include <string_view>
#include <vector>

namespace Contrail {
namespace {

constexpr auto kProbeKey = "contrail-debug-frame-probe";

template <typename Sample, std::size_t Size>
struct Samples {
  void push(Sample sample) {
    data[next] = sample;
    next = (next + 1) % Size;
    count = std::min(count + 1, Size);
  }

  void each(const auto &visit) const {
    for (auto i = std::size_t(0); i < count; ++i) visit(data[(next + Size - count + i) % Size]);
  }

  std::array<Sample, Size> data{};
  std::size_t next = 0;
  std::size_t count = 0;
};

struct Work {
  const char *name;
  gint64 start;
  gint64 duration;
  unsigned items;
};

struct Frame {
  GdkFrameTimings *timings;
  gint64 duration;
};

struct FrameProbe {
  ~FrameProbe() {
    frames.each([](Frame frame) { gdk_frame_timings_unref(frame.timings); });
  }
  Samples<Frame, 2048> frames;
  gint64 start = 0;
};

Samples<Work, 8192> &WorkSamples() {
  static auto work = Samples<Work, 8192>();
  return work;
}

const char *FrameResult(GdkFrameTimings *timings) {
  // The desktop container has older GTK headers. Resolve the 4.24 symbol at runtime.
  using GetResult = int (*)(GdkFrameTimings *);
  static const auto getResult = reinterpret_cast<GetResult>(dlsym(RTLD_DEFAULT, "gdk_frame_timings_get_result"));
  constexpr auto names = std::array{"preparing", "skipped", "empty", "submitted", "outstanding", "discarded", "presented"};
  const auto result = getResult ? getResult(timings) : -1;
  return result >= 0 && result < int(names.size()) ? names[result] : "unknown";
}

void Realized(GtkWidget *window, gpointer) {
  auto *renderer = gtk_native_get_renderer(GTK_NATIVE(window));
  g_message("Renderer: %s", renderer ? G_OBJECT_TYPE_NAME(renderer) : "unavailable");
  auto *clock = gtk_widget_get_frame_clock(window);
  if (!clock || g_object_get_data(G_OBJECT(clock), kProbeKey)) return;
  auto *probe = new FrameProbe();
  g_object_set_data_full(G_OBJECT(clock), kProbeKey, probe,
      [](gpointer data) { delete static_cast<FrameProbe *>(data); });
  g_signal_connect(clock, "before-paint", G_CALLBACK(+[](GdkFrameClock *, gpointer data) {
    static_cast<FrameProbe *>(data)->start = g_get_monotonic_time();
  }), probe);
  g_signal_connect_after(clock, "after-paint", G_CALLBACK(+[](GdkFrameClock *clock, gpointer data) {
    auto &probe = *static_cast<FrameProbe *>(data);
    auto *timings = gdk_frame_clock_get_current_timings(clock);
    if (!timings || !probe.start) return;
    const auto duration = g_get_monotonic_time() - probe.start;
    auto &frames = probe.frames;
    if (frames.count == frames.data.size()) gdk_frame_timings_unref(frames.data[frames.next].timings);
    frames.push({gdk_frame_timings_ref(timings), duration});
    probe.start = 0;
  }), probe);
}

double Percentile(std::vector<gint64> values, double ratio) {
  if (values.empty()) return 0.;
  std::ranges::sort(values);
  return values[std::size_t((values.size() - 1) * ratio)] / 1000.;
}

}  // namespace

void AttachDebugFrameProbe(GtkWidget *window) {
  if (DebugPerfEnabled()) g_signal_connect_after(window, "realize", G_CALLBACK(Realized), nullptr);
}

void RecordDebugWork(const char *name, gint64 start, unsigned items) {
  WorkSamples().push({name, start, g_get_monotonic_time() - start, items});
}

void ReportDebugPerf(GtkWidget *window, bool raw) {
  auto *clock = window ? gtk_widget_get_frame_clock(window) : nullptr;
  auto *probe = clock ? static_cast<FrameProbe *>(g_object_get_data(G_OBJECT(clock), kProbeKey)) : nullptr;
  if (probe) {
    auto intervals = std::vector<gint64>();
    auto results = std::map<std::string_view, unsigned>();
    gint64 previous = 0;
    unsigned late = 0;
    probe->frames.each([&](Frame frame) {
      auto *timings = frame.timings;
      const auto present = gdk_frame_timings_get_presentation_time(timings);
      const auto refresh = gdk_frame_timings_get_refresh_interval(timings);
      const auto *result = FrameResult(timings);
      ++results[result];
      if (present > previous) {
        const auto elapsed = present - previous;
        if (previous && elapsed < 100'000) {
          intervals.push_back(elapsed);
          if (refresh && elapsed > refresh * 1.5) ++late;
        }
        previous = present;
      }
      if (raw) g_message("Frame: counter=%" G_GINT64_FORMAT " time_us=%" G_GINT64_FORMAT
          " work_us=%" G_GINT64_FORMAT " presentation_us=%" G_GINT64_FORMAT
          " refresh_us=%" G_GINT64_FORMAT " result=%s",
          gdk_frame_timings_get_frame_counter(timings), gdk_frame_timings_get_frame_time(timings),
          frame.duration, present, refresh, result);
    });
    g_message("Frames: samples=%zu presentation_intervals=%zu p50_ms=%.2f p95_ms=%.2f late=%u",
        probe->frames.count, intervals.size(), Percentile(intervals, 0.5), Percentile(intervals, 0.95), late);
    for (const auto &[result, count] : results) g_message("Frame result: %s=%u", result.data(), count);
  }
  struct WorkStats {
    std::vector<gint64> times;
    unsigned items = 0;
  };
  auto stats = std::map<std::string_view, WorkStats>();
  WorkSamples().each([&](const Work &sample) {
    auto &entry = stats[sample.name];
    entry.times.push_back(sample.duration);
    entry.items += sample.items;
    if (raw) g_message("%s: start_us=%" G_GINT64_FORMAT " work_us=%" G_GINT64_FORMAT " items=%u",
        sample.name, sample.start, sample.duration, sample.items);
  });
  for (const auto &[name, entry] : stats) {
    g_message("%s: passes=%zu items=%u p50_ms=%.2f p95_ms=%.2f max_ms=%.2f", name.data(),
        entry.times.size(), entry.items, Percentile(entry.times, 0.5), Percentile(entry.times, 0.95),
        *std::ranges::max_element(entry.times) / 1000.);
  }
}

}  // namespace Contrail
