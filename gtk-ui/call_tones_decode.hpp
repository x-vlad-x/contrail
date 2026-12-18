#pragma once
#include "call_tones.hpp"
#include <cstdint>
#include <vector>
namespace Contrail::Calls {
// Stereo PCM for OpenAL, synthesized on demand.
[[nodiscard]] std::vector<std::int16_t> DecodeCallTone(Tone tone);
inline constexpr int kToneSampleRate = 48000;
} // namespace Contrail::Calls
