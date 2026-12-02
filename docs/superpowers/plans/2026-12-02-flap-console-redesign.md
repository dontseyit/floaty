# FLOATY Flap Console Redesign Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the servo-centric web console with a wing-centric one: reference ± flap per wing, Manual and hold-to-move Drive modes from editable presets, and a WebSocket link that stops the robot when the phone goes away.

**Architecture:** All decision logic moves into two pure C++ headers that compile on the host:
- `src/motion.h` holds the stroke maths, glide and wing → servo mapping.
- `src/control.h` holds settings, the command language, the stop/manual/drive state machine with owner auto-stop, and the state JSON.

`src/main.cpp` shrinks to Arduino glue: servos, NVS, WiFi, and an ESPAsyncWebServer with a WebSocket. Phone messages are queued and processed only in `loop()`. The serial console and the WebSocket share one text command language. The board sends state to the page as JSON.

**Tech Stack:**
- PlatformIO, Arduino-ESP32 core 3.3.11 (ESP32-C3)
- ESP32Servo, Preferences, ESPAsyncWebServer + AsyncTCP
- Plain HTML/CSS/JS page in flash
- Host checks: `c++` (clang) and `node`, no test framework

**Spec:** `docs/superpowers/specs/2026-12-02-flap-console-redesign-design.md`

## Global Constraints

- **WiFi stays exactly as in the current `main.cpp`. Do not touch:**
  - access point only, SSID `FLOATY-SERVO`, pass `servotest123`, channel 1, `192.168.4.1`, `floaty.local`;
  - TX power 8.5 dBm, `AP_IDLE_KICK_S = 3600`;
  - the disconnect-reason log and the brownout log.
  - Never add station mode.
- **Toolchain:** Arduino-ESP32 core 3.3.11, PlatformIO env `esp32-c3-devkitm-1`.
- **Dependencies:**
  - new: `esp32async/ESPAsyncWebServer` 3.12.1 and `esp32async/AsyncTCP` 3.6.1. No other new dependencies.
  - ESP32Servo and U8g2 stay as they are.
- **Servos:** GPIO4 (Servo 1) and GPIO5 (Servo 2), 50 Hz, 500–2500 µs, written in microseconds from a float angle.
- **Ranges:** every servo command is clamped to 0–180°.
  - ref 0–180, amp 0–90, split 20–80, trim −20…+20 (whole degrees);
  - cycle 300–6000 ms (default 2000).
- **Timing:**
  - settings are written to flash 1500 ms after the last change;
  - auto-stop after more than 1000 ms without a message from the owner;
  - the page sends a heartbeat every 250 ms;
  - the reference glides at 300°/s.
- **Never flap at power-on.** Boot holds both wings at their Manual reference, stopped.
- **Page:**
  - self-contained;
  - must run on iOS 15+ Safari and current Chrome for Android;
  - no `AbortSignal.timeout()` or other post-2021 APIs.
- **Avoid Arduino macro names** in the new headers: don't name anything `PI`, `TWO_PI`, `min`, `max`, `abs`, `constrain`, `round` or `radians`.
- **Flash:** if `pio run` reports the app above 100% of its partition, add `board_build.partitions = huge_app.csv` to `platformio.ini`.
- **Commits:** on branch `flap-console-redesign`, never on `main`. Each commit message ends with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Review Focus

1. **The phone screen locks or the user switches apps mid-hold.**
   - Expected: the page cancels the hold, and the board stops anyway after 1 s without the owner's heartbeat.
   - Pinned by Task 2 `test_owner_autostop` and Task 4 `hold: cancel`.
2. **WiFi drops or the board reboots mid-hold, then reconnects.**
   - Expected: the robot is stopped and the page never resumes the hold.
   - Pinned by Task 2 `test_disconnect` and Task 4 `hold: cancel` (no active hold after cancel).
3. **A second phone has the page open while the first one drives.**
   - Expected: its heartbeats don't keep the motion alive, but its Stop still works.
   - Pinned by Task 2 `test_owner_autostop` and `test_watcher_can_stop`.
4. **Settings in flash come from older firmware or are corrupted.**
   - Expected: defaults or clamped values, never an out-of-range servo command.
   - Pinned by Task 2 `test_corrupt_settings_clamped`, plus the version/size check in Task 3.
5. **Malformed, unknown or overlong commands arrive from a phone or the serial console.**
   - Expected: ignored, nothing moves.
   - Pinned by Task 2 `test_bad_input_moves_nothing`, plus Task 3's frame filter.

---

### Task 1: Motion core (`src/motion.h`)

**Files:**
- Create: `src/motion.h`
- Test: `test/motion_check.cpp`

**Interfaces:**
- Consumes: nothing.
- Produces (namespace `motion`):
  ```cpp
  constexpr float REF_RATE_DPS = 300;    // reference glide
  constexpr float AMP_RATE_DPS = 120;    // flap amount ramp
  constexpr float SIGN_RATE_PS = 4;      // together<->opposite blend (full flip in 0.5 s)
  constexpr uint32_t TICK_MS = 10, MAX_DT_MS = 100;
  constexpr int CYCLE_MS_MIN = 300, CYCLE_MS_MAX = 6000, CYCLE_MS_DEFAULT = 2000;

  struct Motion { float refL, refR, ampL, ampR; int split; bool opp; };
  struct Wings  { float l, r; };        // wing angles, 0 back / 90 down / 180 fwd

  float clampf(float v, float lo, float hi);
  float strokePos(float phase, int split);                     // -> p in [-1, 1]
  float remapPhase(float phase, int oldSplit, int newSplit);   // same p, same half
  float wingToServo(float wing, bool reversed, int trim);      // -> 0..180
  float slew(float cur, float target, float maxStep);

  struct Engine {
    Motion cur{90, 90, 0, 0, 50, false};
    Motion tgt = cur;
    float sgnR = 1;     // +1 together, -1 opposite; glides between
    float phase = 0;    // 0..1, shared by both wings
    void  reset(const Motion& m);           // jump: cur = tgt = m, sgnR matches m.opp, phase 0
    void  set(const Motion& m);             // new target; remaps phase if split changes
    Wings step(uint32_t dtMs, int cycleMs); // advance phase, glide, return clamped wing angles
    bool  settled() const;                  // both amps < 0.01, refs at target, sgnR at target
  };
  ```

- [ ] **Step 1: Create the branch and commit the baseline**

The working tree holds uncommitted WiFi fixes plus the spec, the plan and `.gitignore`. Commit them first, so later diffs only show this feature.

```bash
git checkout -b flap-console-redesign
git add src/main.cpp src/index_html.h README.md .gitignore docs/superpowers
git commit -m "WiFi stability fixes, flap console redesign spec and plan

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

- [ ] **Step 2: Write the failing check `test/motion_check.cpp`**

```cpp
#include "motion.h"
#include <assert.h>
#include <stdio.h>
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
```

- [ ] **Step 3: Run it and confirm it fails**

Run: `mkdir -p .pio && c++ -std=c++17 -Wall -I src test/motion_check.cpp -o .pio/motion_check && .pio/motion_check`
Expected: compile error, `'motion.h' file not found`.

- [ ] **Step 4: Implement `src/motion.h`**

Header-only, includes only `<math.h>` and `<stdint.h>`, everything `inline`. The formulas the signatures don't determine:

- `strokePos`: with s = split/100,
  - for φ < s: p = −cos(π·φ/s);
  - otherwise: p = cos(π·(φ−s)/(1−s)).
- `remapPhase`:
  ```
  p = clamp(strokePos(phase, old), -1, 1); s0 = old/100; s1 = new/100
  phase < s0  ->  s1 * acos(-p) / π
  otherwise   ->  s1 + (1 - s1) * acos(p) / π
  ```
- `wingToServo`: clampf((reversed ? 180 − wing : wing) + trim, 0, 180).
- `Engine::set`: if `m.split != cur.split`, set `phase = remapPhase(phase, cur.split, m.split)` and `cur.split = m.split`. Then `tgt = m`.
- `Engine::step`:
  1. If dt > `MAX_DT_MS`, use `TICK_MS` instead.
  2. Advance and wrap the phase.
  3. Slew the refs (`REF_RATE_DPS`), amps (`AMP_RATE_DPS`) and `sgnR` toward `tgt.opp ? −1 : +1` (`SIGN_RATE_PS`), each scaled by dt/1000.
  4. Return:
     - l = clampf(refL + ampL·p, 0, 180)
     - r = clampf(refR + ampR·sgnR·p, 0, 180)

- [ ] **Step 5: Run it and confirm it passes**

Run: `c++ -std=c++17 -Wall -I src test/motion_check.cpp -o .pio/motion_check && .pio/motion_check`
Expected: `motion_check OK`, no warnings.

- [ ] **Step 6: Commit**

```bash
git add src/motion.h test/motion_check.cpp
git commit -m "Add motion core: stroke shape with push/return split, glide, wing to servo mapping

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 2: Control core (`src/control.h`)

**Files:**
- Create: `src/control.h`
- Test: `test/control_check.cpp`

**Interfaces:**
- Consumes: everything in `motion.h` (Task 1).
- Produces (namespace `control`):
  ```cpp
  constexpr uint8_t  SETTINGS_VERSION = 2;
  constexpr uint32_t AUTO_STOP_MS = 1000;
  enum Mode : uint8_t    { M_STOP, M_MANUAL, M_DRIVE };
  enum DriveId : uint8_t { D_NONE, D_FWD, D_BACK, D_UP, D_LEFT, D_RIGHT };
  enum { P_FWD, P_BACK, P_UP, P_TURN };                  // preset index
  struct Preset { int16_t ref, amp, split; uint8_t opp; };
  struct Settings {                                     // stored in NVS as one blob
    uint8_t version, left;                              // left: servo (1|2) used by the left wing
    uint8_t rev[2]; int8_t trim[2];                     // per SERVO, index 0 = Servo 1
    int16_t refL, refR, ampL, ampR, split; uint8_t opp; // Manual
    Preset  preset[4];
    int16_t cycleMs;
  };
  enum Effect : uint16_t { E_NONE = 0, E_SAVE = 1, E_ATTACH = 2, E_DETACH = 4, E_AUTOSTOP = 8,
                           E_PRINT_STATE = 16, E_PRINT_WIFI = 32, E_HELP = 64, E_BAD = 128,
                           E_CHANGED = 256 };
  Settings defaultSettings();
  void clampSettings(Settings& s);
  motion::Motion presetMotion(const Preset& p, bool mirror);  // mirror: split -> 100 - split

  struct Controller {
    Settings s = defaultSettings();
    motion::Engine eng;
    Mode mode = M_STOP; DriveId drive = D_NONE;
    uint32_t owner = 0, ownerRxMs = 0;                  // client 0 = serial = no owner
    bool linkStop = false, attached = true;
    float heldL = 90, heldR = 90;                       // rest pose while stopped
    void     begin(const Settings& loaded);             // s = loaded; held = Manual refs; eng.reset(desired())
    uint16_t command(const char* line, uint32_t client, uint32_t nowMs);
    uint16_t disconnected(uint32_t client);
    uint16_t tick(uint32_t nowMs);
    motion::Motion desired() const;
  };
  size_t stateJson(char* out, size_t n, const Controller& c, motion::Wings w);
  ```
- **Defaults:**
  - left = 1, rev = {0, 1}, trim = {0, 0}, cycle 2000;
  - Manual: refL/refR 90, ampL/ampR 30, split 50, opp 0;
  - presets: fwd {15, 15, 50, 0}, back {165, 15, 50, 0}, up {90, 30, 50, 0}, turn {90, 30, 30, 1}.
- **Command language** (shared by serial and WebSocket). Tokens must match exactly; anything else returns `E_BAD` and changes nothing.

  | Line | Effect |
  |------|--------|
  | `ping` | heartbeat only |
  | `x` | STOP |
  | `run` | MANUAL, owner = client |
  | `drive fwd\|back\|up\|left\|right` | DRIVE, owner = client |
  | `pose <deg>` | STOP; both held poses = deg (clamped 0–180) |
  | `set <key> <int>` | store the clamped value, `E_SAVE` |
  | `a` / `d` | attach / STOP + detach |
  | `p` / `w` / `h` | print state / wifi / help |

  Keys for `set`:
  - Manual: `refL refR ampL ampR split opp cycle`
  - Setup: `left rev1 rev2 trim1 trim2`
  - Presets: `<fwd|back|up|turn>.<ref|amp|split|opp>`

  Rules:
  - `left` accepts only 1 or 2; any other value is `E_BAD`.
  - `set refL` / `set refR` while stopped also moves that held pose.
  - `set trim1` / `set trim2` forces STOP with both held poses = 90.
  - Every state change calls `eng.set(desired())` and returns `E_CHANGED`.
  - Anything that moves the wings while `!attached` sets `attached = true` and returns `E_ATTACH`. That covers `run`, `drive`, `pose`, `set refL/refR` while stopped, and `set trim`.
- **STOP:** held = current `eng.cur.refL/refR`, owner = 0, linkStop = false. An auto-stop (from `tick` or `disconnected`) does the same but sets linkStop = true and returns `E_AUTOSTOP | E_CHANGED`.
- **Owner:** any line from `client == owner` (owner ≠ 0) refreshes `ownerRxMs`. `tick` auto-stops when `mode != M_STOP && owner != 0 && now - ownerRxMs > AUTO_STOP_MS`.
- **`desired()`:**
  - STOP → {heldL, heldR, 0, 0, 50, false}
  - MANUAL → the Manual settings
  - DRIVE → `presetMotion(preset[...], drive == D_RIGHT)`, where left/right use `P_TURN`.
- **State JSON** (the page relies on this shape; wl/wr are wing angles rounded to integers):
  ```
  {"mode":"stop|manual|drive","drive":"fwd|back|up|left|right|","why":"link|","own":3,"att":true,
   "wl":90,"wr":90,"left":1,"rev":[0,1],"trim":[0,0],
   "m":{"refL":90,"refR":90,"ampL":30,"ampR":30,"split":50,"opp":0},
   "p":{"fwd":{"ref":15,"amp":15,"split":50,"opp":0},"back":{...},"up":{...},"turn":{...}},
   "cycle":2000,"cmin":300,"cmax":6000}
  ```
  `why` is `"link"` only while stopped by an auto-stop. `drive` is `""` when not driving.

- [ ] **Step 1: Write the failing check `test/control_check.cpp`**

```cpp
#include "control.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
using namespace control;
static Controller fresh() { Controller c; c.begin(defaultSettings()); return c; }

static void test_defaults() {
  Settings s = defaultSettings();
  assert(s.version == SETTINGS_VERSION && s.left == 1 && s.rev[0] == 0 && s.rev[1] == 1);
  assert(s.trim[0] == 0 && s.trim[1] == 0 && s.cycleMs == 2000);
  const int want[4][4] = {{15, 15, 50, 0}, {165, 15, 50, 0}, {90, 30, 50, 0}, {90, 30, 30, 1}};
  for (int i = 0; i < 4; i++) {
    const Preset& p = s.preset[i];
    assert(p.ref == want[i][0] && p.amp == want[i][1] && p.split == want[i][2] && p.opp == want[i][3]);
  }
}
static void test_set_clamps() {
  Controller c = fresh();
  c.command("set split 95", 0, 0);       assert(c.s.split == 80);
  c.command("set trim1 -50", 0, 0);      assert(c.s.trim[0] == -20);
  c.command("set refL 999", 0, 0);       assert(c.s.refL == 180);
  c.command("set ampR -5", 0, 0);        assert(c.s.ampR == 0);
  c.command("set cycle 10", 0, 0);       assert(c.s.cycleMs == 300);
  c.command("set turn.split 10", 0, 0);  assert(c.s.preset[P_TURN].split == 20);
  assert(c.command("set left 3", 0, 0) & E_BAD);  assert(c.s.left == 1);
  assert(c.command("set rev2 0", 0, 0) & E_SAVE); assert(c.s.rev[1] == 0);
}
static void test_bad_input_moves_nothing() {            // Review Focus 5
  Controller c = fresh();
  Settings before = c.s;
  char longLine[120]; memset(longLine, 'x', sizeof longLine - 1); longLine[119] = 0;
  for (const char* bad : {"", "nope", "set", "set refL", "set refL abc", "set bogus 3",
                          "drive", "drive sideways", "pose", "run now", longLine})
    assert(c.command(bad, 5, 0) & E_BAD);
  assert(memcmp(&before, &c.s, sizeof before) == 0 && c.mode == M_STOP);
}
static void test_owner_autostop() {                     // Review Focus 1, 3
  Controller c = fresh();
  c.command("drive fwd", 7, 0);
  assert(c.mode == M_DRIVE && c.drive == D_FWD && c.owner == 7);
  c.command("ping", 9, 500); c.command("ping", 9, 900); // a watching phone
  assert(!(c.tick(1000) & E_AUTOSTOP) && c.mode == M_DRIVE);
  assert(c.tick(1001) & E_AUTOSTOP);
  assert(c.mode == M_STOP && c.linkStop);
}
static void test_owner_heartbeat_keeps_alive() {
  Controller c = fresh();
  c.command("run", 7, 0);
  for (uint32_t t = 250; t <= 2000; t += 250) { c.command("ping", 7, t); assert(!(c.tick(t) & E_AUTOSTOP)); }
  assert(c.mode == M_MANUAL && (c.tick(3001) & E_AUTOSTOP));
}
static void test_disconnect() {                         // Review Focus 2
  Controller c = fresh();
  c.command("drive left", 7, 0);
  assert(c.disconnected(9) == 0 && c.mode == M_DRIVE);
  assert(c.disconnected(7) & E_AUTOSTOP);
  assert(c.mode == M_STOP && c.linkStop);
  c.command("drive fwd", 7, 10); assert(!c.linkStop);
}
static void test_watcher_can_stop() {                   // Review Focus 3
  Controller c = fresh();
  c.command("drive up", 7, 0); c.command("x", 9, 10);
  assert(c.mode == M_STOP && !c.linkStop);
}
static void test_serial_never_autostops() {
  Controller c = fresh();
  c.command("run", 0, 0);
  assert(c.tick(100000) == 0 && c.mode == M_MANUAL);
}
static void test_stopped_positioning_and_trim() {
  Controller c = fresh();
  c.command("set refL 40", 0, 0);
  assert(c.mode == M_STOP && c.heldL == 40 && c.desired().refL == 40 && c.desired().ampL == 0);
  c.command("run", 0, 0);
  c.command("set trim2 4", 0, 0);
  assert(c.mode == M_STOP && c.heldL == 90 && c.heldR == 90 && c.s.trim[1] == 4);
  c.command("pose 0", 0, 0); assert(c.heldL == 0 && c.heldR == 0);
}
static void test_drive_motions() {
  Controller c = fresh();
  c.command("drive left", 7, 0);
  motion::Motion m = c.desired();
  assert(m.refL == 90 && m.refR == 90 && m.ampL == 30 && m.ampR == 30 && m.split == 30 && m.opp);
  c.command("drive right", 7, 0);     assert(c.desired().split == 70 && c.desired().opp);
  c.command("set turn.amp 20", 7, 0); assert(c.desired().ampL == 20);   // live preset edit
  c.command("drive back", 7, 0);      assert(c.desired().refL == 165 && !c.desired().opp);
}
static void test_detach_and_autoattach() {
  Controller c = fresh();
  assert(c.command("d", 0, 0) & E_DETACH);         assert(!c.attached && c.mode == M_STOP);
  assert(c.command("drive fwd", 7, 0) & E_ATTACH); assert(c.attached);
}
static void test_corrupt_settings_clamped() {           // Review Focus 4
  Settings s; memset(&s, 0xFF, sizeof s);
  clampSettings(s);
  assert((s.left == 1 || s.left == 2) && s.rev[0] <= 1 && s.rev[1] <= 1);
  for (int8_t t : s.trim) assert(t >= -20 && t <= 20);
  assert(s.refL >= 0 && s.refL <= 180 && s.ampL >= 0 && s.ampL <= 90 && s.split >= 20 && s.split <= 80);
  for (const Preset& p : s.preset)
    assert(p.ref >= 0 && p.ref <= 180 && p.amp >= 0 && p.amp <= 90 && p.split >= 20 && p.split <= 80 && p.opp <= 1);
  assert(s.cycleMs >= 300 && s.cycleMs <= 6000);
}
static void test_state_json() {
  Controller c = fresh();
  c.command("drive fwd", 3, 0);
  char buf[768];
  size_t n = stateJson(buf, sizeof buf, c, {15.4f, 164.6f});
  assert(n > 0 && n < sizeof buf);
  assert(strstr(buf, "\"mode\":\"drive\"") && strstr(buf, "\"drive\":\"fwd\"") && strstr(buf, "\"own\":3"));
  assert(strstr(buf, "\"wl\":15") && strstr(buf, "\"wr\":165"));
  FILE* f = fopen(".pio/state.json", "w"); fputs(buf, f); fclose(f);   // JSON-validated by the run step
}
int main() {
  test_defaults(); test_set_clamps(); test_bad_input_moves_nothing(); test_owner_autostop();
  test_owner_heartbeat_keeps_alive(); test_disconnect(); test_watcher_can_stop();
  test_serial_never_autostops(); test_stopped_positioning_and_trim(); test_drive_motions();
  test_detach_and_autoattach(); test_corrupt_settings_clamped(); test_state_json();
  puts("control_check OK");
}
```

- [ ] **Step 2: Run it and confirm it fails**

Run: `mkdir -p .pio && c++ -std=c++17 -Wall -I src test/control_check.cpp -o .pio/control_check && .pio/control_check`
Expected: compile error, `'control.h' file not found`.

- [ ] **Step 3: Implement `src/control.h`**

Header-only. Include `motion.h`, `<stdio.h>`, `<string.h>`, `<stdlib.h>` and `<math.h>`, and nothing from Arduino.
- Parse with `sscanf` / `strcmp`.
- Reject lines of 48 characters or more up front, with `E_BAD`.
- Integer values must parse fully. `"abc"` is `E_BAD`; use `strtol` and check the end pointer.
- `clampSettings` forces `version = SETTINGS_VERSION`, maps an invalid `left` to 1, maps any non-zero `rev`/`opp` to 1, and clamps every numeric field to its Global Constraints range.
- `stateJson` writes with `snprintf` and returns the length, or 0 if the output was truncated.

- [ ] **Step 4: Run it and confirm it passes, with valid JSON**

Run: `c++ -std=c++17 -Wall -I src test/control_check.cpp -o .pio/control_check && .pio/control_check && node -e "JSON.parse(require('fs').readFileSync('.pio/state.json','utf8'))" && echo JSON_OK`
Expected: `control_check OK` then `JSON_OK`.

- [ ] **Step 5: Re-run the motion check (control.h must not break it)**

Run: `c++ -std=c++17 -Wall -I src test/motion_check.cpp -o .pio/motion_check && .pio/motion_check`
Expected: `motion_check OK`.

- [ ] **Step 6: Commit**

```bash
git add src/control.h test/control_check.cpp
git commit -m "Add control core: settings, shared command language, owner auto-stop, state JSON

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 3: Firmware glue: WebSocket server, servos, NVS (`src/main.cpp`)

**Files:**
- Modify: `platformio.ini` (lib_deps)
- Modify: `src/main.cpp`. Replace everything except the WiFi section (`startWifi`, `printWifiStatus`, the AP constants), the brownout log, the HWCDC wait in `setup()`, `heartbeat()` and `setServo()`'s microsecond maths.

**Interfaces:**
- Consumes:
  - `control::Controller` and its `command` / `disconnected` / `tick` / `begin`;
  - `control::stateJson`, `control::Effect`, `control::Settings`;
  - `motion::wingToServo`, `motion::TICK_MS`, `Controller::eng.step()` and `.settled()` (Tasks 1–2).
- Produces: the running firmware.
  - `GET /` serves `INDEX_HTML`.
  - The WebSocket at `/ws` takes command lines from the Task 2 table and sends state JSON in the Task 2 shape.

- [ ] **Step 1: Add the libraries**

In `platformio.ini` `lib_deps`, add:
```
    esp32async/ESPAsyncWebServer@^3.12.1
    esp32async/AsyncTCP@^3.6.1
```

- [ ] **Step 2: Rewrite `main.cpp` around `Controller`**

The decisions:

- **Globals:**
  - `control::Controller ctl;`
  - `AsyncWebServer server(80);`
  - `AsyncWebSocket ws("/ws");`
  - `QueueHandle_t inbox;`
  - Remove `WebServer`, all `handle*` HTTP handlers and the old mode/range code.
- **Concurrency rule:** WebSocket callbacks run in the AsyncTCP task. They only enqueue; they never touch `ctl` or the servos.
  - Queue item: `struct InMsg { uint32_t client; uint8_t kind; char text[48]; };`, with kinds `K_MSG`, `K_CONNECT`, `K_DISCONNECT`.
  - Create it with `xQueueCreate(32, sizeof(InMsg))`; enqueue with `xQueueSend(..., 0)`, which drops the item if the queue is full.
  - Enqueue `K_MSG` only for complete single-frame text messages (`info->final && info->index == 0 && info->len == len && info->opcode == WS_TEXT`) with `len < 48`. Drop everything else (Review Focus 5).
- **`loop()` order:**
  1. `heartbeat()`
  2. Serial lines → `ctl.command(line, 0, millis())`, skipping empty lines.
  3. Drain `inbox`:
     - `K_MSG` → `ctl.command(text, client, now)`
     - `K_DISCONNECT` → `ctl.disconnected(client)`
     - `K_CONNECT` → `ws.text(client, stateJson)`
  4. `ctl.tick(millis())`
  5. Every `TICK_MS`: `Wings w = ctl.eng.step(dt, ctl.s.cycleMs)`, then write the servos (below).
  6. Broadcast state.
  7. Save settings if due.
  8. Every 1 s: `ws.cleanupClients()`.
- **Effects:**

  | Effect | Action |
  |--------|--------|
  | `E_SAVE` | mark dirty (1500 ms debounce) |
  | `E_ATTACH` | `attachServos()` |
  | `E_DETACH` | `detachServos()` |
  | `E_AUTOSTOP` | `Serial.println("[safety] auto-stop: phone link lost")` |
  | `E_PRINT_STATE` / `E_PRINT_WIFI` / `E_HELP` | print to Serial |
  | `E_BAD` from serial (client 0) | `unknown command: '...' (h for help)` |
  | `E_CHANGED` | mark state dirty |

- **Servo write:**
  - The left wing drives servo `ctl.s.left`; the right wing drives the other one.
  - Servo angle = `wingToServo(w.l, ctl.s.rev[left-1], ctl.s.trim[left-1])`, and the same for the right wing with its servo's index.
  - Write in µs with the existing float maths.
  - Skip writing while detached.
- **Broadcast:** `ws.textAll(stateJson)` when:
  - the state is dirty and at least 50 ms have passed since the last send; or
  - 200 ms have passed while `!ctl.eng.settled()`; or
  - 1000 ms have passed otherwise.

  The page treats 2.5 s of silence as a dead link, so the idle 1000 ms keepalive matters.
- **NVS:** `prefs.getBytes("cfg", &s, sizeof s)`.
  - Use the blob only if the returned length equals `sizeof(Settings)` and `s.version == SETTINGS_VERSION`; then `clampSettings(s)`.
  - Otherwise use `defaultSettings()`.
  - Save with `putBytes("cfg", ...)`.
  - Old keys (`r1f`…`stroke`) are left alone and never read.
- **Boot:**
  1. `loadSettings`
  2. `ctl.begin(s)`
  3. Allocate the timers and attach the servos.
  4. Write one servo frame from `ctl.eng.step(0, ...)`, so the servos start at the Manual reference with no flapping.
  5. Then `startWifi()` (unchanged), and set up the server: `server.addHandler(&ws)`, `GET /` sends `INDEX_HTML` as `text/html`, 404 for anything else, then `server.begin()`.
- **`printHelp()`:** list the Task 2 command table.
- **`printState()`:** print mode, drive, wing angles, both servo µs and owner.

- [ ] **Step 3: Build**

Run: `pio run`
Expected: `[SUCCESS]`, with `Flash:` under 100%. If it's over, apply the `huge_app.csv` rule from Global Constraints and build again.

- [ ] **Step 4: Re-run both host checks**

Run: `c++ -std=c++17 -Wall -I src test/motion_check.cpp -o .pio/motion_check && .pio/motion_check && c++ -std=c++17 -Wall -I src test/control_check.cpp -o .pio/control_check && .pio/control_check`
Expected: `motion_check OK` and `control_check OK`.

- [ ] **Step 5: Commit**

```bash
git add platformio.ini src/main.cpp
git commit -m "Switch to ESPAsyncWebServer + WebSocket; drive servos from the control core

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 4: Three-tab web page and README (`src/index_html.h`)

**Files:**
- Modify: `src/index_html.h` (full rewrite of the page; keep the `#pragma once` / `INDEX_HTML` raw-literal wrapper)
- Modify: `README.md`
- Test: `test/page_check.mjs`

**Interfaces:**
- Consumes: the WebSocket at `ws://<location.host>/ws`, the command lines and the state JSON shape from Task 2.
- Produces: the page.
  - Every script tag is a bare `<script>` with no attributes, because the check finds them by exact match.
  - The **first** `<script>` block holds only pure helpers (no DOM access), so the check can evaluate it in node:
  ```js
  function makeHold(send)              // -> { press(id), release(id), cancel(), get active() }
  function speedToCycle(v)             // slider value = flaps/s * 100 -> cycle ms, round(100000 / v), clamped 300..6000
  function cycleToSpeed(ms)            // inverse, rounded
  function tooFast(amp, split, cycleMs) // fast stroke t = cycleMs * min(split, 100 - split) / 100 ms; true if 2*amp / (t/1000) > 600
  ```

- [ ] **Step 1: Write the failing check `test/page_check.mjs`**

```js
import fs from 'node:fs';
import assert from 'node:assert/strict';
const page = fs.readFileSync(new URL('../src/index_html.h', import.meta.url), 'utf8');
const pure = page.match(/<script>([\s\S]*?)<\/script>/)[1];
const { makeHold, speedToCycle, cycleToSpeed, tooFast } =
  new Function(pure + '; return { makeHold, speedToCycle, cycleToSpeed, tooFast };')();

const sent = []; const h = makeHold(c => sent.push(c));
h.press('fwd'); h.press('back'); h.release('fwd'); h.release('back');   // second finger switches
assert.deepEqual(sent, ['drive fwd', 'drive back', 'x']);
sent.length = 0;
h.press('up'); h.cancel(); h.release('up'); h.cancel();                // hold: cancel (hide, close)
assert.deepEqual(sent, ['drive up', 'x']);
assert.equal(h.active, null);                                           // nothing left to resume

assert.equal(speedToCycle(50), 2000); assert.equal(speedToCycle(333), 300);
assert.equal(speedToCycle(1), 6000);  assert.equal(cycleToSpeed(2000), 50);
assert.equal(tooFast(30, 30, 2000), false); assert.equal(tooFast(30, 20, 300), true);
assert.equal(tooFast(15, 50, 300), false);

const all = [...page.matchAll(/<script>([\s\S]*?)<\/script>/g)].map(m => m[1]).join('\n');
new Function(all);                                                      // whole page parses
console.log('page_check OK');
```

- [ ] **Step 2: Run it and confirm it fails**

Run: `node test/page_check.mjs`
Expected: it throws. Today's page has no `makeHold` (TypeError on destructuring, or a ReferenceError).

- [ ] **Step 3: Rewrite the page**

Follow spec section 8, plus the mockups in `.superpowers/brainstorm/21471-1796237085/content/` (`layout.html` option A, `manual-setup.html`). Keep today's CSS variables, light/dark support, card style, 2.75 rem touch targets and `prefers-reduced-motion`.

- **Link:**
  - Open the WebSocket; send `ping` every 250 ms while open.
  - If no message arrives for 2.5 s, call `ws.close()`.
  - `onclose`: call `hold.cancel()` and reconnect with backoff 500 → 1000 → 2000 ms (cap), reset to 500 on open.
  - `send()` does nothing unless the socket is open.
  - Header text:
    - "connected" / "reconnecting";
    - "stopped: link lost" while `st.mode === 'stop' && st.why === 'link'`.
- **Hold-to-move:** one `makeHold(send)` instance for the Drive pad and the Setup Try buttons.
  - `pointerdown` → `press(id)`
  - `pointerup`, `pointercancel` and `pointerleave` → `release(id)`
  - `visibilitychange` (hidden) and `pagehide` → `cancel()`
  - Pad CSS: `touch-action: none; user-select: none; -webkit-touch-callout: none`; prevent `contextmenu`.
  - Pad ids are `fwd back up left right`. Try buttons send `fwd`, `back` or `up`; for Turn, Try L sends `left` and Try R sends `right`.
- **Drive tab:**
  - The pad: Forward on top; Turn L / Up / Turn R in the middle; Back at the bottom.
  - A speed slider (min `cycleToSpeed(st.cmax)`, max `cycleToSpeed(st.cmin)`, label "x.xx/s"), which sends `set cycle <speedToCycle(v)>`.
  - A Stop button, which sends `x` and calls `hold.cancel()`.
  - The pressed state comes from `st.drive`.
- **Manual tab:**
  - Left / Right cards: live angle (`wl` / `wr`), Reference 0–180 (ticks back / down / fwd) → `set refL|refR`, Flap ± 0–90 → `set ampL|ampR`.
  - A shared card: Speed (same slider behaviour), the split slider 20–80 labelled `fwd N / back 100−N` → `set split`, and a Together/Opposite switch → `set opp 0|1`.
  - Start flapping → `run`; Stop → `x`.
  - Show the `tooFast(...)` hint under the shared card when it's true.
- **Setup tab:**
  - "Left wing is" Servo 1 · GPIO4 / Servo 2 · GPIO5 → `set left 1|2`.
  - A Direction row and a Trim slider (−20…20) under each wing. The values come from `rev[n-1]` / `trim[n-1]`, where n is the servo that wing currently uses. They send `set rev<n>` / `set trim<n>`.
  - Check buttons Back 0° / Down 90° / Fwd 180° → `pose 0|90|180`, with the hint that Back/Fwd reveal Direction and Down is for Trim.
  - Drive motions use one `<details>` per preset. The summary line looks like "15° ±15 · 50/50 · together". Inside: Reference / Flap ± / split / Together-Opposite → `set <preset>.<field>`, the Try buttons, and the `tooFast` hint.
  - Power: `a` / `d`.
- **Sliders:** keep today's "a slider being touched isn't overwritten by incoming state" rule. Copy the `touched` / `busy()` / `setIdle()` helpers.

- [ ] **Step 4: Run the page check, then build**

Run: `node test/page_check.mjs && pio run`
Expected: `page_check OK`, then `[SUCCESS]` with `Flash:` under 100%.

- [ ] **Step 5: Update `README.md`**

- Quick Start: the three tabs.
- Calibration order:
  1. Setup → Back/Fwd: fix Direction.
  2. Down: Trim.
  3. Try L/R: if a turn goes the wrong way, flip "Left wing is".
- Serial commands: replace the table with the Task 2 command table.
- Motion details: reference ± flap, push/return split, together/opposite, preset defaults, auto-stop.
- Delete the Endpoints, "Both servos" and "preview parameter" text.
- Keep the WiFi/phone notes as they are.

- [ ] **Step 6: Run all three checks**

Run: `c++ -std=c++17 -Wall -I src test/motion_check.cpp -o .pio/motion_check && .pio/motion_check && c++ -std=c++17 -Wall -I src test/control_check.cpp -o .pio/control_check && .pio/control_check && node test/page_check.mjs`
Expected: `motion_check OK`, `control_check OK`, `page_check OK`.

- [ ] **Step 7: Commit**

```bash
git add src/index_html.h test/page_check.mjs README.md
git commit -m "Three-tab console: hold-to-move Drive, Manual, Setup with trim and presets

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

## After the tasks: bench check (needs the robot, done by the user)

Flash with `pio run -t upload`, then run the spec's bench checklist (spec, Testing, steps 1–10) with the serial monitor open. The host checks can't cover these:
- the pad's real touch behaviour on iOS and Android;
- auto-stop when the phone's WiFi is switched off;
- glides on the real linkage;
- brownout under hard flapping.
