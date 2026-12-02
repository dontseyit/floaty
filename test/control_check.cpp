// Host check for src/control.h. Run from the repo root:
//   c++ -std=c++17 -Wall -I src test/control_check.cpp -o .pio/control_check && .pio/control_check
#include "control.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <initializer_list>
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
                          "drive", "drive sideways", "pose", "run now", (const char*)longLine})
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
static void test_stopped_ref_moves_only_that_wing() {   // final review #4
  Controller c = fresh();
  c.command("pose 0", 0, 0);
  c.command("set refL 40", 0, 0);
  assert(c.heldL == 40 && c.heldR == 0);
  c.command("set refR 120", 0, 0);
  assert(c.heldL == 40 && c.heldR == 120);
}
static void test_mapping_change_glides() {              // final review #1
  Controller c = fresh();
  ServoMap map;
  ServoAngles prev{};
  auto run = [&](int ticks, float bound) {   // bound 0 = just settle
    for (int i = 0; i < ticks; i++) {
      ServoAngles a = map.step(c.eng.step(10, c.s.cycleMs), c.s, 10);
      if (bound > 0) for (int k = 0; k < 2; k++) assert(fabsf(a.a[k] - prev.a[k]) < bound);
      prev = a;
    }
  };
  c.command("pose 0", 0, 0);       run(100, 0);   // settle at Back
  assert(fabsf(prev.a[0]) < 0.01f && fabsf(prev.a[1] - 180) < 0.01f);   // servo 2 reversed
  c.command("set rev2 0", 0, 0);   run(100, 5);   // the calibration flip: no 180 deg jump
  assert(fabsf(prev.a[1]) < 0.01f);
  c.command("set refL 30", 0, 0);  run(100, 5);   // wings apart: left 30, right 0
  c.command("set left 2", 0, 0);   run(100, 5);   // swap which servo plays which wing
  assert(fabsf(prev.a[1] - 30) < 0.01f && fabsf(prev.a[0]) < 0.01f);
  c.command("set trim1 20", 0, 0); run(100, 7);   // trim also glides both wings to Down
  assert(fabsf(prev.a[0] - 110) < 0.01f);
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
static void test_origin_check() {                       // cross-site WebSocket hijacking
  const char* ip = "192.168.4.1"; const char* name = "floaty";
  assert(originAllowed("http://192.168.4.1", ip, name));
  assert(originAllowed("http://floaty.local", ip, name));
  assert(originAllowed("http://192.168.4.1:80", ip, name));
  assert(originAllowed("", ip, name));                  // non-browser client: no Origin header
  assert(!originAllowed("https://evil.example", ip, name));
  assert(!originAllowed("http://evil.example", ip, name)); // DNS rebinding: its Host header would match it
  assert(!originAllowed("http://192.168.4.1.evil.example", ip, name));
  assert(!originAllowed("http://floaty.local.evil.example", ip, name));
  assert(!originAllowed("http://192.168.4.10", ip, name));
}
int main() {
  test_origin_check();
  test_defaults(); test_set_clamps(); test_bad_input_moves_nothing(); test_owner_autostop();
  test_owner_heartbeat_keeps_alive(); test_disconnect(); test_watcher_can_stop();
  test_serial_never_autostops(); test_stopped_positioning_and_trim();
  test_stopped_ref_moves_only_that_wing(); test_mapping_change_glides(); test_drive_motions();
  test_detach_and_autoattach(); test_corrupt_settings_clamped(); test_state_json();
  puts("control_check OK");
}
