#pragma once
// Settings, the command language and the stop/manual/drive state machine.
// Pure C++ (no Arduino), so test/control_check.cpp runs it on the host.
//
// One text command language serves both the serial console and the phone's
// WebSocket: "drive fwd", "set refL 90", "x". Every line is untrusted input:
// anything that doesn't parse exactly is rejected and moves nothing.
#include "motion.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace control {

using motion::Motion;

constexpr uint8_t  SETTINGS_VERSION = 2;
constexpr uint32_t AUTO_STOP_MS = 1000;   // owner silent this long -> stop
constexpr size_t   MAX_LINE = 48;         // longer lines are rejected outright

enum Mode : uint8_t    { M_STOP, M_MANUAL, M_DRIVE };
enum DriveId : uint8_t { D_NONE, D_FWD, D_BACK, D_UP, D_LEFT, D_RIGHT };
enum { P_FWD, P_BACK, P_UP, P_TURN };

struct Preset { int16_t ref, amp, split; uint8_t opp; };

// Stored in NVS as one blob; bump SETTINGS_VERSION when the layout changes.
struct Settings {
  uint8_t version, left;                // left: servo (1|2) used by the left wing
  uint8_t rev[2]; int8_t trim[2];       // per SERVO, index 0 = Servo 1
  int16_t refL, refR, ampL, ampR, split; uint8_t opp;   // Manual
  Preset  preset[4];
  int16_t cycleMs;
};

enum Effect : uint16_t { E_NONE = 0, E_SAVE = 1, E_ATTACH = 2, E_DETACH = 4, E_AUTOSTOP = 8,
                         E_PRINT_STATE = 16, E_PRINT_WIFI = 32, E_HELP = 64, E_BAD = 128,
                         E_CHANGED = 256 };

static const char* const PRESET_NAMES[4] = {"fwd", "back", "up", "turn"};
static const char* const DRIVE_NAMES[6]  = {"", "fwd", "back", "up", "left", "right"};
static const char* const MODE_NAMES[3]   = {"stop", "manual", "drive"};

inline long clampl(long v, long lo, long hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline Settings defaultSettings() {
  Settings s{};
  s.version = SETTINGS_VERSION;
  s.left = 1;
  s.rev[0] = 0; s.rev[1] = 1;           // servo 2 mirrored, as the old firmware assumed
  s.refL = s.refR = 90; s.ampL = s.ampR = 30; s.split = 50; s.opp = 0;
  s.preset[P_FWD]  = {15, 15, 50, 0};
  s.preset[P_BACK] = {165, 15, 50, 0};
  s.preset[P_UP]   = {90, 30, 50, 0};
  s.preset[P_TURN] = {90, 30, 30, 1};
  s.cycleMs = motion::CYCLE_MS_DEFAULT;
  return s;
}

inline void clampSettings(Settings& s) {
  s.version = SETTINGS_VERSION;
  if (s.left != 1 && s.left != 2) s.left = 1;
  for (int i = 0; i < 2; i++) {
    s.rev[i] = s.rev[i] ? 1 : 0;
    s.trim[i] = (int8_t)clampl(s.trim[i], -20, 20);
  }
  s.refL = clampl(s.refL, 0, 180); s.refR = clampl(s.refR, 0, 180);
  s.ampL = clampl(s.ampL, 0, 90);  s.ampR = clampl(s.ampR, 0, 90);
  s.split = clampl(s.split, 20, 80);
  s.opp = s.opp ? 1 : 0;
  for (Preset& p : s.preset) {
    p.ref = clampl(p.ref, 0, 180); p.amp = clampl(p.amp, 0, 90);
    p.split = clampl(p.split, 20, 80); p.opp = p.opp ? 1 : 0;
  }
  s.cycleMs = clampl(s.cycleMs, motion::CYCLE_MS_MIN, motion::CYCLE_MS_MAX);
}

// Turn right is turn left with the push stroke flipped: split -> 100 - split.
inline Motion presetMotion(const Preset& p, bool mirror) {
  return {(float)p.ref, (float)p.ref, (float)p.amp, (float)p.amp,
          mirror ? 100 - p.split : p.split, p.opp != 0};
}

// Whole-string integer parse: "12" ok, "12x" / "abc" / "" rejected.
inline bool parseLong(const char* str, long& out) {
  char* end;
  out = strtol(str, &end, 10);
  return end != str && *end == 0;
}

// Stores the clamped value. False for an unknown key or an invalid value,
// in which case nothing is changed.
inline bool applySet(Settings& s, const char* key, long v) {
  auto i16 = [&](int16_t& f, long lo, long hi) { f = (int16_t)clampl(v, lo, hi); return true; };
  auto flag = [&](uint8_t& f) { f = v ? 1 : 0; return true; };
  if (!strcmp(key, "refL"))  return i16(s.refL, 0, 180);
  if (!strcmp(key, "refR"))  return i16(s.refR, 0, 180);
  if (!strcmp(key, "ampL"))  return i16(s.ampL, 0, 90);
  if (!strcmp(key, "ampR"))  return i16(s.ampR, 0, 90);
  if (!strcmp(key, "split")) return i16(s.split, 20, 80);
  if (!strcmp(key, "opp"))   return flag(s.opp);
  if (!strcmp(key, "cycle")) return i16(s.cycleMs, motion::CYCLE_MS_MIN, motion::CYCLE_MS_MAX);
  if (!strcmp(key, "left")) {
    if (v != 1 && v != 2) return false;
    s.left = (uint8_t)v;
    return true;
  }
  if (!strcmp(key, "rev1"))  return flag(s.rev[0]);
  if (!strcmp(key, "rev2"))  return flag(s.rev[1]);
  if (!strcmp(key, "trim1")) { s.trim[0] = (int8_t)clampl(v, -20, 20); return true; }
  if (!strcmp(key, "trim2")) { s.trim[1] = (int8_t)clampl(v, -20, 20); return true; }
  const char* dot = strchr(key, '.');
  if (!dot) return false;
  for (int i = 0; i < 4; i++) {
    size_t n = strlen(PRESET_NAMES[i]);
    if ((size_t)(dot - key) != n || strncmp(key, PRESET_NAMES[i], n)) continue;
    Preset& p = s.preset[i];
    const char* f = dot + 1;
    if (!strcmp(f, "ref"))   return i16(p.ref, 0, 180);
    if (!strcmp(f, "amp"))   return i16(p.amp, 0, 90);
    if (!strcmp(f, "split")) return i16(p.split, 20, 80);
    if (!strcmp(f, "opp"))   return flag(p.opp);
    return false;
  }
  return false;
}

struct Controller {
  Settings s = defaultSettings();
  motion::Engine eng;
  Mode mode = M_STOP; DriveId drive = D_NONE;
  uint32_t owner = 0, ownerRxMs = 0;    // client 0 = serial = no owner, no auto-stop
  bool linkStop = false, attached = true;
  float heldL = 90, heldR = 90;         // rest pose while stopped

  void begin(const Settings& loaded) {
    s = loaded;
    clampSettings(s);
    heldL = s.refL; heldR = s.refR;
    mode = M_STOP; drive = D_NONE; owner = 0; linkStop = false;
    eng.reset(desired());
  }

  Motion desired() const {
    switch (mode) {
      case M_MANUAL:
        return {(float)s.refL, (float)s.refR, (float)s.ampL, (float)s.ampR, s.split, s.opp != 0};
      case M_DRIVE: {
        int i = drive == D_FWD ? P_FWD : drive == D_BACK ? P_BACK : drive == D_UP ? P_UP : P_TURN;
        return presetMotion(s.preset[i], drive == D_RIGHT);
      }
      case M_STOP:
      default:
        return {heldL, heldR, 0, 0, 50, false};
    }
  }

  uint16_t command(const char* line, uint32_t client, uint32_t nowMs) {
    if (client != 0 && client == owner) ownerRxMs = nowMs;   // any line from the owner is a heartbeat
    size_t len = strlen(line);
    if (len == 0 || len >= MAX_LINE) return E_BAD;
    char a[16], b[16], c[16], extra;
    int n = sscanf(line, "%15s %15s %15s %c", a, b, c, &extra);
    long v;

    if (n == 1) {
      if (!strcmp(a, "ping")) return E_NONE;
      if (!strcmp(a, "x"))    { stopNow(false); return E_CHANGED; }
      if (!strcmp(a, "run"))  return start(M_MANUAL, D_NONE, client, nowMs);
      if (!strcmp(a, "a"))    { attached = true; return E_ATTACH | E_CHANGED; }
      if (!strcmp(a, "d"))    { stopNow(false); attached = false; return E_DETACH | E_CHANGED; }
      if (!strcmp(a, "p"))    return E_PRINT_STATE;
      if (!strcmp(a, "w"))    return E_PRINT_WIFI;
      if (!strcmp(a, "h"))    return E_HELP;
      return E_BAD;
    }
    if (n == 2 && !strcmp(a, "drive")) {
      for (int i = D_FWD; i <= D_RIGHT; i++)
        if (!strcmp(b, DRIVE_NAMES[i])) return start(M_DRIVE, (DriveId)i, client, nowMs);
      return E_BAD;
    }
    if (n == 2 && !strcmp(a, "pose") && parseLong(b, v)) {
      stopNow(false);
      heldL = heldR = (float)clampl(v, 0, 180);
      eng.set(desired());
      return E_CHANGED | wake();
    }
    if (n == 3 && !strcmp(a, "set") && parseLong(c, v)) {
      if (!applySet(s, b, v)) return E_BAD;
      uint16_t fx = E_SAVE | E_CHANGED;
      if (mode == M_STOP && (!strcmp(b, "refL") || !strcmp(b, "refR"))) {
        // While stopped, the slider positions that wing (and only that one).
        if (b[3] == 'L') heldL = s.refL; else heldR = s.refR;
        fx |= wake();
      }
      if (!strcmp(b, "trim1") || !strcmp(b, "trim2")) {   // trim is set against Down
        stopNow(false);
        heldL = heldR = 90;
        fx |= wake();
      }
      eng.set(desired());
      return fx;
    }
    return E_BAD;
  }

  uint16_t disconnected(uint32_t client) {
    if (client == 0 || client != owner || mode == M_STOP) return E_NONE;
    stopNow(true);
    return E_AUTOSTOP | E_CHANGED;
  }

  uint16_t tick(uint32_t nowMs) {
    if (mode == M_STOP || owner == 0 || nowMs - ownerRxMs <= AUTO_STOP_MS) return E_NONE;
    stopNow(true);
    return E_AUTOSTOP | E_CHANGED;
  }

 private:
  uint16_t wake() {
    if (attached) return E_NONE;
    attached = true;
    return E_ATTACH;
  }

  uint16_t start(Mode m, DriveId d, uint32_t client, uint32_t nowMs) {
    mode = m; drive = d;
    owner = client; ownerRxMs = nowMs; linkStop = false;
    eng.set(desired());
    return E_CHANGED | wake();
  }

  // Wings come to rest where their reference currently is: amp glides to 0.
  void stopNow(bool link) {
    heldL = eng.cur.refL; heldR = eng.cur.refR;
    mode = M_STOP; drive = D_NONE; owner = 0; linkStop = link;
    eng.set(desired());
  }
};

struct ServoAngles { float a[2]; };   // index 0 = Servo 1

// Wing -> servo mapping that never jumps. Direction, Trim and "Left wing is"
// apply after the motion glide, so changing one would move a servo at full
// speed (flipping Direction at Back is a 180 deg swing). Instead the jump
// becomes an offset that glides away at the reference rate.
struct ServoMap {
  float off[2] = {0, 0}, last[2] = {0, 0};
  bool started = false;
  uint8_t left = 0, rev[2] = {0, 0};
  int8_t trim[2] = {0, 0};

  ServoAngles step(motion::Wings w, const Settings& s, uint32_t dtMs) {
    if (dtMs > motion::MAX_DT_MS) dtMs = motion::TICK_MS;
    float maxStep = motion::REF_RATE_DPS * dtMs / 1000.0f;
    bool changed = started && (s.left != left || s.rev[0] != rev[0] || s.rev[1] != rev[1] ||
                               s.trim[0] != trim[0] || s.trim[1] != trim[1]);
    ServoAngles out;
    for (int i = 0; i < 2; i++) {
      float m = motion::wingToServo(i == s.left - 1 ? w.l : w.r, s.rev[i], s.trim[i]);
      if (changed) off[i] = last[i] - m;
      off[i] = motion::slew(off[i], 0, maxStep);
      out.a[i] = last[i] = motion::clampf(m + off[i], 0, 180);
      rev[i] = s.rev[i];
      trim[i] = s.trim[i];
    }
    left = s.left;
    started = true;
    return out;
  }
};

// origin == "http://" + host + suffix, optionally followed by ":80".
inline bool originIs(const char* origin, const char* host, const char* suffix) {
  if (strncmp(origin, "http://", 7)) return false;
  const char* p = origin + 7;
  size_t n = strlen(host), m = strlen(suffix);
  if (strncmp(p, host, n) || strncmp(p + n, suffix, m)) return false;
  p += n + m;
  return !*p || !strcmp(p, ":80");
}

// WebSocket handshake check against cross-site hijacking: a browser always
// sends Origin, so a page loaded from anywhere but the board itself (say a tab
// left open from the internet) can't drive the robot. The board's own names
// are fixed, not taken from the Host header, so DNS rebinding can't pass
// either. No Origin at all means a non-browser client on the board's own
// network, which could reach it directly anyway.
inline bool originAllowed(const char* origin, const char* ip, const char* hostname) {
  if (!origin || !*origin) return true;
  return originIs(origin, ip, "") || originIs(origin, hostname, ".local");
}

// The page builds itself from this; see the plan's Task 2 for the shape.
inline size_t stateJson(char* out, size_t n, const Controller& c, motion::Wings w) {
  const Settings& s = c.s;
  const Preset* p = s.preset;
  int k = snprintf(out, n,
      "{\"mode\":\"%s\",\"drive\":\"%s\",\"why\":\"%s\",\"own\":%lu,\"att\":%s,"
      "\"wl\":%ld,\"wr\":%ld,\"left\":%d,\"rev\":[%d,%d],\"trim\":[%d,%d],"
      "\"m\":{\"refL\":%d,\"refR\":%d,\"ampL\":%d,\"ampR\":%d,\"split\":%d,\"opp\":%d},"
      "\"p\":{\"fwd\":{\"ref\":%d,\"amp\":%d,\"split\":%d,\"opp\":%d},"
      "\"back\":{\"ref\":%d,\"amp\":%d,\"split\":%d,\"opp\":%d},"
      "\"up\":{\"ref\":%d,\"amp\":%d,\"split\":%d,\"opp\":%d},"
      "\"turn\":{\"ref\":%d,\"amp\":%d,\"split\":%d,\"opp\":%d}},"
      "\"cycle\":%d,\"cmin\":%d,\"cmax\":%d}",
      MODE_NAMES[c.mode], DRIVE_NAMES[c.drive], (c.mode == M_STOP && c.linkStop) ? "link" : "",
      (unsigned long)c.owner, c.attached ? "true" : "false",
      lroundf(w.l), lroundf(w.r), s.left, s.rev[0], s.rev[1], s.trim[0], s.trim[1],
      s.refL, s.refR, s.ampL, s.ampR, s.split, s.opp,
      p[0].ref, p[0].amp, p[0].split, p[0].opp, p[1].ref, p[1].amp, p[1].split, p[1].opp,
      p[2].ref, p[2].amp, p[2].split, p[2].opp, p[3].ref, p[3].amp, p[3].split, p[3].opp,
      s.cycleMs, motion::CYCLE_MS_MIN, motion::CYCLE_MS_MAX);
  return (k < 0 || (size_t)k >= n) ? 0 : (size_t)k;
}

}  // namespace control
