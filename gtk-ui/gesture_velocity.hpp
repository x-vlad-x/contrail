#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace Contrail {

// GDK event times are unsigned milliseconds and can wrap while the app runs.
class GestureVelocity {
 public:
  void clear() { _count = _next = 0; }

  void add(std::uint32_t time, double x, double y) {
    _samples[_next] = {time, x, y};
    _next = (_next + 1) % _samples.size();
    if (_count < _samples.size()) ++_count;
  }

  [[nodiscard]] std::pair<double, double> at(std::uint32_t release) const {
    if (_count < 2) return {};
    const auto &last = _samples[(_next + _samples.size() - 1) % _samples.size()];
    if (release - last.time > 40) return {};
    for (auto i = std::size_t(0); i < _count; ++i) {
      const auto &sample = _samples[(_next + _samples.size() - _count + i) % _samples.size()];
      const auto dt = last.time - sample.time;
      if (dt && release - sample.time <= 100) {
        return {1000. * (last.x - sample.x) / dt, 1000. * (last.y - sample.y) / dt};
      }
    }
    return {};
  }

 private:
  struct Sample {
    std::uint32_t time;
    double x, y;
  };
  std::array<Sample, 24> _samples{};
  std::size_t _count = 0;
  std::size_t _next = 0;
};

inline bool CommitSwipe(bool armed, double offset, double velocity, double flingMin, double flingSpeed) {
  return velocity > -300. && (armed || (offset >= flingMin && velocity >= flingSpeed));
}

}  // namespace Contrail
