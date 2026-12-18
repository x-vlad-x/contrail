#include "call_tones_decode.hpp"
#include "media/openal_devices.hpp"
#include "media/worker_thread.hpp"

#include <AL/al.h>
#include <AL/alc.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <numbers>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace Contrail::Calls {
namespace {
constexpr double kTwoPi = 2.0 * std::numbers::pi;

void AddBurst(std::vector<std::int16_t> &pcm, double startSec, double durationSec,
              std::span<const std::pair<double, double>> partials, double attackSec, double releaseSec,
              double decayRate = 0.0) {
  if (!std::isfinite(startSec) || !std::isfinite(durationSec) || durationSec <= 0.0) return;
  const auto totalFrames = pcm.size() / 2;
  const auto startFrame =
      std::min<std::size_t>(totalFrames, std::size_t(std::llround(std::max(0.0, startSec) * kToneSampleRate)));
  const auto lengthFrames = std::size_t(std::llround(durationSec * kToneSampleRate));
  const auto endFrame = startFrame + std::min(totalFrames - startFrame, lengthFrames);
  const auto attackFrames = std::max<double>(1.0, attackSec * kToneSampleRate);
  const auto releaseFrames = std::max<double>(1.0, releaseSec * kToneSampleRate);

  for (auto frame = startFrame; frame < endFrame; ++frame) {
    const auto local = double(frame - startFrame);
    const auto remaining = double(endFrame - 1 - frame);
    auto envelope = 1.0;
    if (local < attackFrames) {
      envelope *= 0.5 * (1.0 - std::cos(std::numbers::pi * local / attackFrames));
    }
    if (remaining < releaseFrames) {
      envelope *= 0.5 * (1.0 - std::cos(std::numbers::pi * remaining / releaseFrames));
    }
    if (decayRate > 0.0) {
      envelope *= std::exp(-decayRate * (local / kToneSampleRate));
    }
    auto value = 0.0;
    const auto timeSec = local / kToneSampleRate;
    for (const auto &[freq, amp] : partials) {
      value += amp * std::sin(kTwoPi * freq * timeSec);
    }
    const auto raw = pcm[frame * 2] + value * envelope * 32767.0;
    const auto sample = std::isfinite(raw) ? std::clamp<double>(raw, -32767.0, 32767.0) : 0.0;
    const auto quantized = static_cast<std::int16_t>(std::llround(sample));
    pcm[frame * 2] = quantized;
    pcm[frame * 2 + 1] = quantized;
  }
}

std::vector<std::int16_t> AllocateStereoSeconds(double seconds) {
  if (!std::isfinite(seconds) || seconds <= 0.0) return {};
  return std::vector<std::int16_t>(std::size_t(std::llround(seconds * kToneSampleRate)) * 2, 0);
}

// OpenAL's thread-local context keeps call tones apart from the voice module's own context.
class Output final {
 public:
  ~Output() {
    if (_context) {
      _setContext(_context);
      if (_source) { alSourceStop(_source); alDeleteSources(1, &_source); }
      if (_buffer) alDeleteBuffers(1, &_buffer);
      _setContext(nullptr);
      alcDestroyContext(_context);
    }
    if (_device) alcCloseDevice(_device);
  }
  bool play(const std::string &device, const std::vector<std::int16_t> &pcm, bool loop) {
    _setContext = reinterpret_cast<SetContext>(alcGetProcAddress(nullptr, "alcSetThreadContext"));
    if (!_setContext || pcm.empty()) return false;
    const auto id = media::OpenAlOutputId(device);
    _device = alcOpenDevice(id.empty() ? nullptr : id.c_str());
    if (!_device && !id.empty()) _device = alcOpenDevice(nullptr);
    if (!_device) return false;
    _context = alcCreateContext(_device, nullptr);
    if (!_context || !_setContext(_context)) return false;
    alGenBuffers(1, &_buffer);
    alBufferData(_buffer, AL_FORMAT_STEREO16, pcm.data(), ALsizei(pcm.size() * sizeof(std::int16_t)), kToneSampleRate);
    alGenSources(1, &_source);
    alSourcei(_source, AL_BUFFER, _buffer);
    alSourcei(_source, AL_LOOPING, loop ? AL_TRUE : AL_FALSE);
    alSourcePlay(_source);
    return alGetError() == AL_NO_ERROR;
  }
 private:
  using SetContext = ALCboolean (*)(ALCcontext *);
  SetContext _setContext = nullptr;
  ALCdevice *_device = nullptr;
  ALCcontext *_context = nullptr;
  ALuint _source = 0;
  ALuint _buffer = 0;
};

// The tone thread opens an OpenAL device, which can hang: it owns its state, so a stuck one is left behind
// (media/worker_thread.hpp) and the call goes on.
class Player final : public TonePlayer {
 public:
  ~Player() override {
    { const auto lock = std::lock_guard(_state->mutex); _state->quit = true; }
    _state->wake.notify_one();
    _thread.release();
  }
  void play(Tone tone, bool loop) override {
    {
      const auto lock = std::lock_guard(_state->mutex);
      if (_state->tone == tone && _state->loop == loop) return;
      _state->tone = tone; _state->loop = loop; ++_state->generation;
      if (!_thread.running() && tone != Tone::None) _thread = WorkerThread([state = _state] { Run(*state); });
    }
    _state->wake.notify_one();
  }
  void stop() override { play(Tone::None, false); }
  Tone current() const override { return _state->playing; }
  void setOutputDevice(const std::string &device) override {
    {
      const auto lock = std::lock_guard(_state->mutex);
      if (_state->device == device) return;
      _state->device = device;
      if (_state->tone != Tone::None) ++_state->generation;
    }
    _state->wake.notify_one();
  }
 private:
  struct State {
    std::mutex mutex;
    std::condition_variable wake;
    std::string device;
    Tone tone = Tone::None;
    std::atomic<Tone> playing = Tone::None;
    std::uint64_t generation = 0;
    bool loop = false;
    bool quit = false;
  };
  static void Run(State &state) {
    auto lock = std::unique_lock(state.mutex);
    auto handled = std::uint64_t(0);
    while (!state.quit) {
      state.wake.wait(lock, [&] { return state.quit || handled != state.generation; });
      if (state.quit) break;
      const auto generation = state.generation;
      const auto tone = state.tone;
      const auto loop = state.loop;
      const auto device = state.device;
      handled = generation;
      if (tone == Tone::None) continue;
      lock.unlock();
      {
        const auto pcm = DecodeCallTone(tone);
        auto output = Output();
        if (output.play(device, pcm, loop)) {
          state.playing = tone;
          lock.lock();
          const auto changed = [&] { return state.quit || state.generation != generation; };
          if (loop) state.wake.wait(lock, changed);
          else state.wake.wait_for(lock, std::chrono::milliseconds(pcm.size() * 1000 / (kToneSampleRate * 2) + 100), changed);
          if (state.generation == generation) state.tone = Tone::None;
          lock.unlock();
        }
      }
      state.playing = Tone::None;
      lock.lock();
      if (state.generation == generation) state.tone = Tone::None;
    }
  }
  const std::shared_ptr<State> _state = std::make_shared<State>();
  WorkerThread _thread;
};
} // namespace

std::vector<std::int16_t> DecodeCallTone(Tone tone) {
  switch (tone) {
    case Tone::Outgoing: {
      auto pcm = AllocateStereoSeconds(3.0);
      constexpr std::pair<double, double> notes[] = {{440.0, 0.11}, {480.0, 0.11}};
      AddBurst(pcm, 0.0, 1.0, notes, 0.02, 0.02);
      return pcm;
    }
    case Tone::Incoming: {
      auto pcm = AllocateStereoSeconds(2.2);
      constexpr std::pair<double, double> first[] = {{587.33, 0.14}, {880.00, 0.08}, {1174.66, 0.04}};
      constexpr std::pair<double, double> second[] = {{659.25, 0.14}, {987.77, 0.08}, {1318.51, 0.04}};
      AddBurst(pcm, 0.0, 0.38, first, 0.015, 0.06, 2.5);
      AddBurst(pcm, 0.50, 0.42, second, 0.015, 0.07, 2.5);
      return pcm;
    }
    case Tone::Connecting: {
      auto pcm = AllocateStereoSeconds(0.40);
      constexpr std::pair<double, double> first[] = {{523.25, 0.15}, {1046.50, 0.04}};
      constexpr std::pair<double, double> second[] = {{659.25, 0.16}, {1318.51, 0.04}};
      AddBurst(pcm, 0.0, 0.14, first, 0.01, 0.04, 5.0);
      AddBurst(pcm, 0.12, 0.26, second, 0.01, 0.06, 5.0);
      return pcm;
    }
    case Tone::Ended: {
      auto pcm = AllocateStereoSeconds(0.46);
      constexpr std::pair<double, double> first[] = {{587.33, 0.15}, {1174.66, 0.04}};
      constexpr std::pair<double, double> second[] = {{440.00, 0.16}, {880.00, 0.04}};
      AddBurst(pcm, 0.0, 0.15, first, 0.01, 0.04, 4.5);
      AddBurst(pcm, 0.14, 0.30, second, 0.01, 0.08, 4.5);
      return pcm;
    }
    case Tone::Busy: {
      auto pcm = AllocateStereoSeconds(1.44);
      constexpr std::pair<double, double> notes[] = {{480.0, 0.11}, {620.0, 0.11}};
      for (int i = 0; i < 3; ++i) {
        AddBurst(pcm, i * 0.48, 0.24, notes, 0.01, 0.01);
      }
      return pcm;
    }
    default:
      return {};
  }
}

std::unique_ptr<TonePlayer> MakeTonePlayer() { return std::make_unique<Player>(); }
} // namespace Contrail::Calls
