#include "gesture_velocity.hpp"

#include <cassert>

int main() {
  using namespace Contrail;
  auto track = GestureVelocity();
  track.add(100, 0., 0.);
  track.add(120, -18., 0.);
  track.add(150, -45., 0.);
  assert(track.at(151).first == -900.);
  assert(CommitSwipe(false, 39., -track.at(151).first, 24., 500.));
  assert(track.at(191).first == 0.);
  assert(!CommitSwipe(false, 39., 0., 24., 500.));
  assert(CommitSwipe(true, 50., 0., 24., 500.));
  assert(!CommitSwipe(true, 50., -300., 24., 500.));
  assert(!CommitSwipe(false, 20., 900., 24., 500.));
  track.clear();
  track.add(0xfffffff0u, 0., 0.);
  track.add(4u, 0., 20.);
  assert(track.at(5u).second == 1000.);
}
