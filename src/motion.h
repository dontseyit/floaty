#pragma once
// Flap motion maths. Pure C++ (no Arduino), so test/motion_check.cpp runs it
// on the host. All angles here are WING angles: 0 = wing facing back,
// 90 = down, 180 = forward. wingToServo() turns them into servo angles.
#include <math.h>
#include <stdint.h>

namespace motion {

// Glide rates are calibration knobs: lower them if the linkage complains when
// switching motions, raise them if switching feels sluggish.
constexpr float REF_RATE_DPS = 300;    // reference glide, deg/s
constexpr float AMP_RATE_DPS = 120;    // flap amount ramp, deg/s
constexpr float SIGN_RATE_PS = 4;      // together<->opposite blend (full flip in 0.5 s)
constexpr uint32_t TICK_MS = 10, MAX_DT_MS = 100;
constexpr int CYCLE_MS_MIN = 300, CYCLE_MS_MAX = 6000, CYCLE_MS_DEFAULT = 2000;
constexpr float kPi = 3.14159265f;     // not PI: Arduino defines that as a macro

struct Motion { float refL, refR, ampL, ampR; int split; bool opp; };
struct Wings  { float l, r; };

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Position in the stroke, -1 (ref - amp) .. +1 (ref + amp). split is the share
// of the cycle spent sweeping toward forward; both halves ease into their ends,
// and split 50 is exactly the old symmetric cosine flap.
inline float strokePos(float phase, int split) {
  float s = clampf((float)split, 20, 80) / 100.0f;
  if (phase < s) return -cosf(kPi * phase / s);
  return cosf(kPi * (phase - s) / (1 - s));
}

// The phase under a new split that gives the same position in the same half
// of the stroke, so changing split mid-flap doesn't make the wing jump.
inline float remapPhase(float phase, int oldSplit, int newSplit) {
  float p  = clampf(strokePos(phase, oldSplit), -1, 1);
  float s0 = clampf((float)oldSplit, 20, 80) / 100.0f;
  float s1 = clampf((float)newSplit, 20, 80) / 100.0f;
  if (phase < s0) return s1 * acosf(-p) / kPi;
  return s1 + (1 - s1) * acosf(p) / kPi;
}

inline float wingToServo(float wing, bool reversed, int trim) {
  return clampf((reversed ? 180 - wing : wing) + trim, 0, 180);
}

inline float slew(float cur, float target, float maxStep) {
  if (fabsf(target - cur) <= maxStep) return target;
  return cur + (target > cur ? maxStep : -maxStep);
}

// Runs one shared phase for both wings and glides every value toward its
// target, so no command ever makes a wing jump.
struct Engine {
  Motion cur{90, 90, 0, 0, 50, false};
  Motion tgt = cur;
  float sgnR = 1;     // +1 together, -1 opposite; glides between
  float phase = 0;    // 0..1, shared by both wings

  void reset(const Motion& m) {
    cur = tgt = m;
    sgnR = m.opp ? -1 : 1;
    phase = 0;
  }

  void set(const Motion& m) {
    if (m.split != cur.split) {
      phase = remapPhase(phase, cur.split, m.split);
      cur.split = m.split;
    }
    tgt = m;
  }

  Wings step(uint32_t dtMs, int cycleMs) {
    if (dtMs > MAX_DT_MS) dtMs = TICK_MS;   // a stalled loop resumes, it doesn't lurch
    float dt = dtMs / 1000.0f;
    phase += dtMs / clampf((float)cycleMs, CYCLE_MS_MIN, CYCLE_MS_MAX);
    phase -= floorf(phase);
    cur.refL = slew(cur.refL, tgt.refL, REF_RATE_DPS * dt);
    cur.refR = slew(cur.refR, tgt.refR, REF_RATE_DPS * dt);
    cur.ampL = slew(cur.ampL, tgt.ampL, AMP_RATE_DPS * dt);
    cur.ampR = slew(cur.ampR, tgt.ampR, AMP_RATE_DPS * dt);
    sgnR = slew(sgnR, tgt.opp ? -1 : 1, SIGN_RATE_PS * dt);
    float p = strokePos(phase, cur.split);
    return { clampf(cur.refL + cur.ampL * p, 0, 180),
             clampf(cur.refR + cur.ampR * sgnR * p, 0, 180) };
  }

  bool settled() const {
    return cur.ampL < 0.01f && cur.ampR < 0.01f && cur.refL == tgt.refL &&
           cur.refR == tgt.refR && sgnR == (tgt.opp ? -1 : 1);
  }
};

}  // namespace motion
