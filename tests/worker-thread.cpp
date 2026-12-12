// The sound threads' stop (gtk-ui/media/worker_thread.hpp): the main thread waits for a thread only so long, a
// thread stuck as in an OpenAL device's opening is left to end by itself, and it still ends when it can.
#include "media/worker_thread.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <mutex>

using namespace Contrail;
using namespace std::chrono_literals;

namespace {

using Clock = std::chrono::steady_clock;

// A device opening that doesn't return until it is let go.
struct Stuck {
  std::mutex mutex;
  std::condition_variable wake;
  bool entered = false;
  bool letGo = false;
  std::atomic<bool> ended = false;

  void hang() {
    std::unique_lock lock(mutex);
    entered = true;
    wake.notify_all();
    wake.wait(lock, [&] { return letGo; });
  }
  void waitEntered() {
    std::unique_lock lock(mutex);
    wake.wait(lock, [&] { return entered; });
  }
  void release() {
    {
      std::lock_guard lock(mutex);
      letGo = true;
    }
    wake.notify_all();
  }
  [[nodiscard]] bool waitEnded() const {
    const auto until = Clock::now() + 5s;
    while (!ended && Clock::now() < until) std::this_thread::sleep_for(1ms);
    return ended;
  }
};

[[nodiscard]] long long Milliseconds(Clock::duration duration) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
}

}  // namespace

int main() {
  // No thread: nothing to wait for.
  {
    auto thread = WorkerThread();
    assert(!thread.running());
    assert(thread.release(0ms));
  }

  // A body that ends is joined.
  {
    auto ran = std::make_shared<std::atomic<bool>>(false);
    auto thread = WorkerThread([ran] { *ran = true; });
    assert(thread.running());
    assert(thread.release(5s));
    assert(*ran);
    assert(!thread.running());
  }

  // A stuck body: release() gives up after its wait, the body keeps what it owns and ends once let go.
  {
    auto stuck = std::make_shared<Stuck>();
    auto thread = WorkerThread([stuck] {
      stuck->hang();
      stuck->ended = true;
    });
    stuck->waitEntered();
    const auto before = Clock::now();
    assert(!thread.release(50ms));
    const auto waited = Milliseconds(Clock::now() - before);
    assert(waited >= 40 && waited < 1000);
    assert(!thread.running());
    assert(!stuck->ended);
    stuck->release();
    assert(stuck->waitEnded());
  }

  // Destroyed while stuck, as when the player goes with its account: no longer than the default wait.
  {
    auto stuck = std::make_shared<Stuck>();
    const auto before = Clock::now();
    {
      auto thread = WorkerThread([stuck] {
        stuck->hang();
        stuck->ended = true;
      });
      stuck->waitEntered();
    }
    const auto waited = Milliseconds(Clock::now() - before);
    assert(waited < Milliseconds(WorkerThread::kDefaultWait) + 1000);
    stuck->release();
    assert(stuck->waitEnded());
  }

  // A new thread in place of a stuck one, as a tap on the next voice message: the old one is left, the new one runs.
  {
    auto stuck = std::make_shared<Stuck>();
    auto thread = WorkerThread([stuck] {
      stuck->hang();
      stuck->ended = true;
    });
    stuck->waitEntered();
    auto ran = std::make_shared<std::atomic<bool>>(false);
    const auto before = Clock::now();
    thread = WorkerThread([ran] { *ran = true; });
    assert(Milliseconds(Clock::now() - before) < Milliseconds(WorkerThread::kDefaultWait) + 1000);
    assert(thread.release(5s));
    assert(*ran);
    stuck->release();
    assert(stuck->waitEnded());
  }

  std::puts("worker-thread: all passed");
  return 0;
}
