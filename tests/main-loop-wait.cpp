// The main thread's bounded waits at shutdown (gtk-ui/main_loop_wait.hpp): callbacks still run while it waits,
// a wait ends as soon as the awaited side says so, one whose side never finishes ends at its deadline, and
// nothing polls in between.
#include "main_loop_wait.hpp"

#include <glib.h>

#include <chrono>

using namespace Contrail;
using namespace std::chrono_literals;

namespace {

using Clock = std::chrono::steady_clock;

long long Ms(Clock::duration duration) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
}

struct Pending {
  bool done = false;
  int checks = 0;
};

guint FinishIn(guint ms, Pending &pending) {
  return g_timeout_add(ms, +[](gpointer data) -> gboolean {
    static_cast<Pending *>(data)->done = true;
    WakeMainLoopWaits();
    return G_SOURCE_REMOVE;
  }, &pending);
}

// Finished by a callback that needs this thread: the wait ends right after it, long before its deadline.
void EndsWhenDone() {
  auto pending = Pending();
  FinishIn(50, pending);
  const auto start = Clock::now();
  g_assert_true(WaitOnMainLoop([&] { ++pending.checks; return pending.done; }, 10s));
  const auto took = Ms(Clock::now() - start);
  g_test_message("done after %lld ms, %d checks", took, pending.checks);
  g_assert_cmpint(took, >=, 45);
  g_assert_cmpint(took, <, 1000);
  // Checked when woken, not in a loop: before and after the loop runs, and once more for the result.
  g_assert_cmpint(pending.checks, <=, 4);
}

// The side never finishes: the wait gives up at its deadline, not later, and doesn't spin meanwhile.
void NeverDoneEndsAtTheDeadline() {
  auto checks = 0;
  const auto start = Clock::now();
  g_assert_false(WaitOnMainLoop([&] { ++checks; return false; }, 300ms));
  const auto took = Ms(Clock::now() - start);
  g_test_message("gave up after %lld ms, %d checks", took, checks);
  g_assert_cmpint(took, >=, 300);
  g_assert_cmpint(took, <, 1300);
  // The old loop slept 1 ms between checks: some 300 here.
  g_assert_cmpint(checks, <=, 5);
}

// A wake for someone else (another wait, a state that isn't final yet) doesn't end the wait.
void OtherWakesDontEndIt() {
  auto pending = Pending();
  auto wakes = 0;
  const auto noise = g_timeout_add(20, +[](gpointer data) -> gboolean {
    ++*static_cast<int *>(data);
    WakeMainLoopWaits();
    return G_SOURCE_CONTINUE;
  }, &wakes);
  FinishIn(200, pending);
  const auto start = Clock::now();
  g_assert_true(WaitOnMainLoop([&] { return pending.done; }, 10s));
  g_source_remove(noise);
  g_assert_cmpint(Ms(Clock::now() - start), >=, 195);
  g_assert_cmpint(wakes, >=, 3);
}

// A wait inside a callback of another wait: both end, the inner one first.
void Nested() {
  struct State {
    Pending outer;
    Pending inner;
    bool innerResult = false;
  } state;
  g_timeout_add(20, +[](gpointer data) -> gboolean {
    auto &state = *static_cast<State *>(data);
    FinishIn(50, state.inner);
    state.innerResult = WaitOnMainLoop([&] { return state.inner.done; }, 5s);
    state.outer.done = true;
    WakeMainLoopWaits();
    return G_SOURCE_REMOVE;
  }, &state);
  const auto start = Clock::now();
  g_assert_true(WaitOnMainLoop([&] { return state.outer.done; }, 5s));
  g_assert_true(state.innerResult);
  g_assert_cmpint(Ms(Clock::now() - start), <, 1000);
  g_assert_true(details::MainLoopWaits().empty());
}

// Already done: no loop at all.
void AlreadyDone() {
  const auto start = Clock::now();
  g_assert_true(WaitOnMainLoop([] { return true; }, 10s));
  g_assert_cmpint(Ms(Clock::now() - start), <, 50);
}

}  // namespace

int main(int argc, char **argv) {
  g_test_init(&argc, &argv, nullptr);
  g_test_add_func("/main-loop-wait/done", EndsWhenDone);
  g_test_add_func("/main-loop-wait/never-done", NeverDoneEndsAtTheDeadline);
  g_test_add_func("/main-loop-wait/other-wakes", OtherWakesDontEndIt);
  g_test_add_func("/main-loop-wait/nested", Nested);
  g_test_add_func("/main-loop-wait/already-done", AlreadyDone);
  return g_test_run();
}
