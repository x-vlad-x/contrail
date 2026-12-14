#pragma once

// A thread the main thread stops without waiting for it without end (tests/worker-thread.cpp).

#include <glib.h>

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace Contrail {

// The sound threads open OpenAL devices, and an opening can hang in a driver or in OpenAL's own first setup. The
// main thread waits for such a thread only so long; a thread still busy then is left to end by itself, with
// everything it uses owned by its body (shared pointers, never the object that started it). TDLib's receiving
// thread (td/client.cpp) goes the same way if a client doesn't close.
class WorkerThread final {
 public:
  WorkerThread() = default;
  template <typename Body>
  explicit WorkerThread(Body &&body) : _done(std::make_shared<Done>()) {
    _thread = std::thread([done = _done, body = std::forward<Body>(body)]() mutable {
      body();
      {
        std::lock_guard lock(done->mutex);
        done->value = true;
      }
      done->wake.notify_all();
    });
  }
  ~WorkerThread() { release(kDefaultWait); }
  WorkerThread(const WorkerThread &) = delete;
  WorkerThread &operator=(const WorkerThread &) = delete;
  WorkerThread(WorkerThread &&other) noexcept = default;
  WorkerThread &operator=(WorkerThread &&other) noexcept {
    if (this != &other) {
      release(kDefaultWait);
      _thread = std::move(other._thread);
      _done = std::move(other._done);
    }
    return *this;
  }

  [[nodiscard]] bool running() const { return _thread.joinable(); }

  // Waits up to `wait` for the body to return and joins the thread: true. A body still running then is left to end
  // by itself: false. The body has to have been asked to stop before. `what` names the thread in the warning.
  bool release(std::chrono::milliseconds wait = kDefaultWait, const char *what = "A sound thread") {
    if (!_thread.joinable()) return true;
    auto finished = false;
    {
      std::unique_lock lock(_done->mutex);
      finished = _done->wake.wait_for(lock, wait, [&] { return _done->value; });
    }
    if (finished) {
      _thread.join();
    } else {
      g_warning("%s didn't stop in %d ms: left to end by itself", what, int(wait.count()));
      _thread.detach();
    }
    _done = nullptr;
    return finished;
  }

  static constexpr auto kDefaultWait = std::chrono::milliseconds(250);

 private:
  struct Done {
    std::mutex mutex;
    std::condition_variable wake;
    bool value = false;
  };
  std::shared_ptr<Done> _done;
  std::thread _thread;
};

}  // namespace Contrail
