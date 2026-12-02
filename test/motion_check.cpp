// Host check for src/motion.h. Run from the repo root:
//   c++ -std=c++17 -Wall -I src test/motion_check.cpp -o .pio/motion_check && .pio/motion_check
#include "motion.h"
#include <assert.h>
#include <stdio.h>
#include <initializer_list>
using namespace motion;
static bool near(float a, float b, float e = 0.01f) { return fabsf(a - b) <= e; }

static void test_stroke_shape() {
  assert(near(strokePos(0.0f, 50), -1) && near(strokePos(0.5f, 50), 1));
  for (float ph = 0; ph < 1; ph += 0.01f)            // split 50 == today's cosine, as -1..1
    assert(near(strokePos(ph, 50), -cosf(2 * 3.14159265f * ph), 1e-4f));
  assert(near(strokePos(0.3f, 30), 1));              // fast forward stroke ends at s
  assert(near(strokePos(0.2999f, 30), strokePos(0.3001f, 30)));  // continuous at s
  assert(near(strokePos(0.9999f, 30), strokePos(0.0f, 30)));     // continuous at wrap
}
static void test_remap() {
  for (float ph : {0.1f, 0.4f, 0.7f, 0.95f}) {
    float q = remapPhase(ph, 50, 30);
    assert(near(strokePos(q, 30), strokePos(ph, 50), 1e-3f));
    assert((ph < 0.5f) == (q < 0.3f));               // stays in the same half
  }
}
static void test_wing_to_servo() {
  assert(near(wingToServo(30, false, 0), 30) && near(wingToServo(30, true, 0), 150));
  assert(near(wingToServo(90, true, 0), 90));        // Direction can't move Down
  assert(near(wingToServo(90, false, 7), 97) && near(wingToServo(90, true, -5), 85));
  assert(near(wingToServo(178, false, 10), 180) && near(wingToServo(2, false, -10), 0));
}
static void test_glide_rate() {
  Engine e; e.reset({15, 15, 0, 0, 50, false});
  e.set({165, 165, 0, 0, 50, false});
  for (int i = 0; i < 25; i++) e.step(10, 2000);     // 250 ms at 300 deg/s
  assert(near(e.cur.refL, 90, 0.5f));
  for (int i = 0; i < 30; i++) e.step(10, 2000);
  assert(near(e.cur.refL, 165));
}
static void test_no_jumps() {
  Engine e; e.reset({90, 90, 0, 0, 50, false});
  e.set({15, 15, 30, 30, 50, false});
  Wings prev = e.step(10, 2000);
  auto run = [&](int ticks) {
    for (int i = 0; i < ticks; i++) {
      Wings w = e.step(10, 2000);
      assert(fabsf(w.l - prev.l) < 5 && fabsf(w.r - prev.r) < 5);
      prev = w;
    }
  };
  run(150);
  e.set({165, 165, 30, 30, 50, false}); run(150);    // Forward -> Back
  e.set({165, 165, 30, 30, 50, true});  run(150);    // together -> opposite
  e.set({165, 165, 30, 30, 30, true});  run(150);    // split change mid-stroke
  e.set({165, 165, 0, 0, 50, false});   run(150);    // stop
  assert(near(e.cur.ampL, 0) && near(e.cur.ampR, 0) && e.settled());
}
static void test_opposite() {
  Engine e; e.reset({90, 90, 30, 30, 50, true});
  Wings a = e.step(10, 2000), b = e.step(10, 2000);
  assert((b.l - a.l) * (b.r - a.r) < 0);
}
static void test_long_gap() {
  Engine e; e.reset({90, 90, 30, 30, 50, false});
  e.step(5000, 2000);                                // a 5 s stall counts as one tick
  assert(near(e.phase, 10.0f / 2000, 1e-4f));
}
int main() {
  test_stroke_shape(); test_remap(); test_wing_to_servo(); test_glide_rate();
  test_no_jumps(); test_opposite(); test_long_gap();
  puts("motion_check OK");
}
