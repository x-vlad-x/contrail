#include "call_tones_decode.hpp"

#include <glib.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

using Contrail::Calls::DecodeCallTone;
using Contrail::Calls::kToneSampleRate;
using Contrail::Calls::Tone;

namespace {
int PeakAmplitude(const std::vector<std::int16_t> &pcm) {
  int peak = 0;
  for (const auto sample : pcm) {
    peak = std::max(peak, std::abs(int(sample)));
  }
  return peak;
}
}  // namespace

int main() {
  g_assert_true(DecodeCallTone(Tone::None).empty());
  g_assert_true(DecodeCallTone(static_cast<Tone>(999)).empty());

  std::vector<std::vector<std::int16_t>> decoded;
  for (const auto tone : {Tone::Incoming, Tone::Outgoing, Tone::Connecting, Tone::Ended, Tone::Busy}) {
    auto pcm = DecodeCallTone(tone);
    g_assert_cmpuint(pcm.size(), >, std::size_t(kToneSampleRate / 5));
    g_assert_cmpuint(pcm.size(), <, std::size_t(kToneSampleRate * 2 * 10));
    g_assert_cmpuint(pcm.size() % 2, ==, 0);
    for (std::size_t i = 0; i < pcm.size(); i += 2) {
      g_assert_cmpint(pcm[i], ==, pcm[i + 1]);
    }
    const auto peak = PeakAmplitude(pcm);
    g_assert_cmpint(peak, >, 1000);
    g_assert_cmpint(peak, <, 30000);
    g_assert_cmpint(std::abs(int(pcm.front())), <, 200);
    g_assert_cmpint(std::abs(int(pcm.back())), <, 200);
    decoded.push_back(std::move(pcm));
  }

  for (std::size_t i = 0; i < decoded.size(); ++i) {
    for (std::size_t j = i + 1; j < decoded.size(); ++j) {
      g_assert_true(decoded[i] != decoded[j]);
    }
  }
  return 0;
}
