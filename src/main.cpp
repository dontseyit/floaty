/*
 * FLOATY flap console - ESP32-C3 Super Mini + HW-566 expansion board
 * 2x GH-S37D micro servos, one per wing
 *
 * Wiring (HW-566 3-pin servo headers: S / V / G)
 *   Servo 1 signal -> GPIO4
 *   Servo 2 signal -> GPIO5
 *   V  -> 5V rail on the HW-566 (NOT the C3's 3V3 pin)
 *   G  -> GND, shared with the ESP32-C3
 *
 * Control:
 *   - Phone: join the board's own WiFi "FLOATY-SERVO" (pass "servotest123"),
 *     open http://192.168.4.1 or http://floaty.local - Drive, Manual and Setup
 *     tabs, talking to the board over a WebSocket at /ws.
 *   - Serial monitor @115200 takes the same text commands; "h" lists them.
 *
 * The decisions live in two host-tested headers: motion.h (flap shape, glide,
 * wing -> servo mapping) and control.h (settings, commands, stop/manual/drive,
 * auto-stop when the phone goes quiet). This file is the Arduino glue.
 */

#include <Arduino.h>
#include <ESP32Servo.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <ESPAsyncWebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include "control.h"
#include "index_html.h"


// ---------------------------------------------------------------- config
static const int SERVO_PINS[2] = {4, 5};   // index 0 = Servo 1

// Onboard LED on the Super Mini. Active LOW. Blinks as a heartbeat so you can
// tell the firmware is running even when the serial monitor shows nothing.
static const int LED_PIN = 8;

// GH-S37D is a 9g-class analog servo: 50 Hz frame, ~500-2500 us pulse.
// If a servo buzzes or slams at an end stop, narrow this to 600/2400.
static const int PULSE_MIN_US = 500;
static const int PULSE_MAX_US = 2500;
static const int SERVO_HZ     = 50;

// Settings are written to flash this long after the last change, so dragging a
// slider costs one write instead of hundreds.
static const unsigned long SAVE_DELAY_MS = 1500;

// State goes to the page at most every 50 ms on a change, every 200 ms while
// the wings move, and every second when idle. The page treats 2.5 s of silence
// as a dead link, so the idle keepalive matters.
static const unsigned long STATE_MIN_MS = 50, STATE_MOVING_MS = 200, STATE_IDLE_MS = 1000;

// WiFi: access-point only. The board makes its own network, so there is no
// router to depend on and no credentials to keep in sync.
static const char* AP_SSID  = "FLOATY-SERVO";
static const char* AP_PASS  = "servotest123";   // >= 8 chars, or the AP stays open
static const char* HOSTNAME = "floaty";

static const int  AP_CHANNEL     = 1;   // 1, 6 or 11 - the non-overlapping ones
static const int  AP_MAX_CLIENTS = 4;

// The AP deauths a phone it hasn't heard a frame from in this long. The IDF
// default is 300 s, and a phone with its screen off can easily stay silent
// that long, so it got kicked. An hour keeps it joined like on a home router.
// Cost: a phone that vanishes without saying goodbye holds one of the 4 slots
// until this runs out (a phone coming back with the same MAC just rejoins).
static const uint16_t AP_IDLE_KICK_S = 3600;

// The C3 Super Mini's onboard antenna is poorly matched and sits on an
// undersized ground plane. At full power (19.5 dBm) the supply droop distorts
// the output enough that the beacon can be unreadable even a metre away, so
// the AP looks absent. Backing off to 8.5 dBm makes it appear reliably.
// If it shows up but the range is short, try WIFI_POWER_11dBm.
static const wifi_power_t AP_TX_POWER = WIFI_POWER_8_5dBm;
static const IPAddress AP_IP     (192, 168, 4, 1);
static const IPAddress AP_GATEWAY(192, 168, 4, 1);
static const IPAddress AP_SUBNET (255, 255, 255, 0);

// ---------------------------------------------------------------- state
Servo servos[2];
control::Controller ctl;
control::ServoMap servoMap;            // wing -> servo, gliding over Direction/Trim changes
motion::Wings lastWings{90, 90};
control::ServoAngles lastServo{{90, 90}};
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");
Preferences prefs;

// WebSocket callbacks run in the AsyncTCP task, not in loop(). They only drop
// what they received into this queue; loop() is the one place that touches
// ctl and the servos, so there is nothing to lock.
enum : uint8_t { K_MSG, K_CONNECT, K_DISCONNECT };
struct InMsg { uint32_t client; uint8_t kind; char text[control::MAX_LINE]; };
QueueHandle_t inbox;

bool settingsDirty = false;
unsigned long dirtySinceMs = 0;
bool stateDirty = false;

// ---------------------------------------------------------------- servos
static void printWifiStatus();   // defined in the wifi section below

static int pulseFor(float servoAngle) {
  float span = (PULSE_MAX_US - PULSE_MIN_US) / 180.0f;
  return PULSE_MIN_US + (int)lroundf(servoAngle * span);
}

// Writes in microseconds rather than whole degrees, so slow strokes glide
// instead of stepping one degree at a time.
static void writeServos() {
  if (!ctl.attached) return;
  for (int i = 0; i < 2; i++) servos[i].writeMicroseconds(pulseFor(lastServo.a[i]));
}

static void attachServos() {
  for (int i = 0; i < 2; i++) {
    servos[i].setPeriodHertz(SERVO_HZ);
    servos[i].attach(SERVO_PINS[i], PULSE_MIN_US, PULSE_MAX_US);
  }
  Serial.println(F("servos attached"));
}

static void detachServos() {
  for (Servo& s : servos) s.detach();
  Serial.println(F("servos detached (limp)"));
}

// Called every pass of loop(); advances the flap on a fixed tick.
static void runMotion() {
  static unsigned long lastMs = 0;
  unsigned long now = millis();
  unsigned long dt = now - lastMs;
  if (dt < motion::TICK_MS) return;
  lastMs = now;
  lastWings = ctl.eng.step(dt, ctl.s.cycleMs);   // a long stall counts as one tick
  lastServo = servoMap.step(lastWings, ctl.s, dt);
  writeServos();
}

// ---------------------------------------------------------------- settings
static control::Settings loadSettings() {
  control::Settings s;
  prefs.begin("floaty", false);   // read-write so the namespace exists on first boot
  bool ok = prefs.isKey("cfg") && prefs.getBytes("cfg", &s, sizeof s) == sizeof s &&
            s.version == control::SETTINGS_VERSION;
  prefs.end();
  if (!ok) {
    Serial.println(F("settings: none saved for this firmware, using defaults"));
    return control::defaultSettings();
  }
  control::clampSettings(s);   // flash is outside our control: never trust it
  return s;
}

static void saveSettingsIfDue() {
  if (!settingsDirty || millis() - dirtySinceMs < SAVE_DELAY_MS) return;
  settingsDirty = false;
  prefs.begin("floaty", false);
  prefs.putBytes("cfg", &ctl.s, sizeof ctl.s);
  prefs.end();
  Serial.println(F("settings saved"));
}

// ---------------------------------------------------------------- console
static void printHelp() {
  Serial.println();
  Serial.println(F("=== FLOATY flap console ==="));
  Serial.println(F("  wing angles: 0 = facing back, 90 = down, 180 = forward"));
  Serial.println(F("  x              stop (wings glide to rest)"));
  Serial.println(F("  run            start Manual flapping"));
  Serial.println(F("  drive <m>      fwd | back | up | left | right"));
  Serial.println(F("                 (no auto-stop from serial: x to stop)"));
  Serial.println(F("  pose <deg>     both wings to one angle, e.g. pose 90"));
  Serial.println(F("  set <key> <v>  Manual: refL refR ampL ampR split opp cycle"));
  Serial.println(F("                 Setup:  left rev1 rev2 trim1 trim2"));
  Serial.println(F("                 Motion: fwd|back|up|turn . ref|amp|split|opp"));
  Serial.println(F("                 e.g. set refL 60   set turn.split 30"));
  Serial.println(F("  a / d          attach / detach (servos go limp)"));
  Serial.println(F("  p              print state"));
  Serial.println(F("  w              print wifi / access point status"));
  Serial.println(F("  h              this help"));
  Serial.println();
}

static void printState() {
  Serial.printf("mode: %s %s  owner: %lu  %s\n", control::MODE_NAMES[ctl.mode],
                control::DRIVE_NAMES[ctl.drive], (unsigned long)ctl.owner,
                ctl.attached ? "attached" : "DETACHED");
  Serial.printf("wings: left %.0f deg (servo %d), right %.0f deg (servo %d)\n",
                lastWings.l, ctl.s.left, lastWings.r, 3 - ctl.s.left);
  Serial.printf("servo1: %d us  servo2: %d us  cycle: %d ms\n",
                servos[0].readMicroseconds(), servos[1].readMicroseconds(), ctl.s.cycleMs);
}

static void sendState(uint32_t client) {
  char buf[768];
  size_t n = control::stateJson(buf, sizeof buf, ctl, lastWings);
  if (!n) return;
  if (client) ws.text(client, buf, n);
  else ws.textAll(buf, n);
}

static void broadcastState() {
  static unsigned long lastMs = 0;
  unsigned long since = millis() - lastMs;
  bool due = (stateDirty && since >= STATE_MIN_MS) ||
             since >= (ctl.eng.settled() ? STATE_IDLE_MS : STATE_MOVING_MS);
  if (!due) return;
  lastMs = millis();
  stateDirty = false;
  sendState(0);
}

// Carries out what a command asked for. client 0 is the serial console.
static void apply(uint16_t fx, uint32_t client, const char* line) {
  using namespace control;
  if (fx & E_ATTACH) { attachServos(); writeServos(); }
  if (fx & E_DETACH) detachServos();
  if (fx & E_SAVE)   { settingsDirty = true; dirtySinceMs = millis(); }
  if (fx & E_CHANGED) stateDirty = true;
  if (fx & E_AUTOSTOP) Serial.println(F("[safety] auto-stop: phone link lost"));
  if (fx & E_PRINT_STATE) printState();
  if (fx & E_PRINT_WIFI)  printWifiStatus();
  if (fx & E_HELP)        printHelp();
  if (client == 0 && (fx & E_BAD)) Serial.printf("unknown command: '%s'  (h for help)\n", line);
  else if (client == 0 && (fx & E_CHANGED)) Serial.printf("ok: %s %s\n", MODE_NAMES[ctl.mode], DRIVE_NAMES[ctl.drive]);
}

static void pollSerial() {
  static char buf[control::MAX_LINE];
  static size_t len = 0;
  static bool tooLong = false;
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == '\n' || ch == '\r') {
      buf[len] = 0;
      if (tooLong) Serial.println(F("line too long, ignored"));
      else if (len) apply(ctl.command(buf, 0, millis()), 0, buf);
      len = 0;
      tooLong = false;
    } else if (len < sizeof buf - 1) {
      buf[len++] = ch;
    } else {
      tooLong = true;   // never act on a truncated line: it could parse as something else
    }
  }
}

// ---------------------------------------------------------------- web
static void onWsEvent(AsyncWebSocket*, AsyncWebSocketClient* client, AwsEventType type,
                      void* arg, uint8_t* data, size_t len) {
  InMsg m{};
  m.client = client->id();
  if (type == WS_EVT_CONNECT) {
    m.kind = K_CONNECT;
  } else if (type == WS_EVT_DISCONNECT) {
    m.kind = K_DISCONNECT;
  } else if (type == WS_EVT_DATA) {
    // Only whole, single-frame text commands. Anything else is not ours.
    AwsFrameInfo* info = (AwsFrameInfo*)arg;
    bool whole = info->final && info->index == 0 && info->len == len && info->opcode == WS_TEXT;
    if (!whole || len >= sizeof m.text) return;
    m.kind = K_MSG;
    memcpy(m.text, data, len);
    m.text[len] = 0;
  } else {
    return;
  }
  // Full queue: drop. A lost disconnect is still caught by the 1 s auto-stop.
  xQueueSend(inbox, &m, 0);
}

static void drainInbox() {
  InMsg m;
  while (xQueueReceive(inbox, &m, 0) == pdTRUE) {
    if (m.kind == K_MSG)             apply(ctl.command(m.text, m.client, millis()), m.client, m.text);
    else if (m.kind == K_DISCONNECT) apply(ctl.disconnected(m.client), m.client, "");
    else                             sendState(m.client);
  }
}

static void printWifiStatus() {
  Serial.println();
  Serial.println(F("--- wifi ---"));
  Serial.printf("mode     : %s\n", WiFi.getMode() == WIFI_AP ? "AP" : "NOT AP (!)");
  Serial.printf("ssid     : %s\n", AP_SSID);
  Serial.printf("pass     : %s\n", AP_PASS);
  Serial.printf("channel  : %d\n", AP_CHANNEL);
  Serial.printf("ap mac   : %s\n", WiFi.softAPmacAddress().c_str());
  Serial.printf("ap ip    : %s\n", WiFi.softAPIP().toString().c_str());
  Serial.printf("tx power : %d (x0.25 dBm)\n", (int)WiFi.getTxPower());
  Serial.printf("clients  : %d\n", WiFi.softAPgetStationNum());
  Serial.printf("open     : http://%s\n", WiFi.softAPIP().toString().c_str());
  Serial.println(F("------------"));
}

static void startWifi() {
  // Don't write credentials to NVS on every boot - they are compiled in, and
  // the flash writes are a needless failure point.
  WiFi.persistent(false);

  // Why a phone dropped is the one thing a client count can't tell you:
  // ASSOC/AUTH_EXPIRE = idle kick, ASSOC_LEAVE = the phone chose to leave.
  WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t info) {
    uint16_t r = info.wifi_ap_stadisconnected.reason;
    Serial.printf("[wifi] client left, reason %u (%s)\n", r,
                  WiFi.disconnectReasonName((wifi_err_reason_t)r));
  }, ARDUINO_EVENT_WIFI_AP_STADISCONNECTED);

  WiFi.mode(WIFI_AP);

  // Fix the subnet before bringing the AP up, so the URL never moves.
  WiFi.softAPConfig(AP_IP, AP_GATEWAY, AP_SUBNET);

  if (!WiFi.softAP(AP_SSID, AP_PASS, AP_CHANNEL, false, AP_MAX_CLIENTS)) {
    // Servos still work over serial, so keep running rather than rebooting.
    Serial.println(F("softAP failed - web console unavailable, serial still works"));
    return;
  }

  // Modem sleep adds up to ~100 ms of latency per request and is the usual
  // cause of an AP that feels laggy or drops mid-drag. The board is USB
  // powered, so there is nothing to gain from it.
  WiFi.setSleep(false);
  WiFi.setTxPower(AP_TX_POWER);
  esp_wifi_set_inactive_time(WIFI_IF_AP, AP_IDLE_KICK_S);

  printWifiStatus();

  if (MDNS.begin(HOSTNAME)) {
    MDNS.addService("http", "tcp", 80);
    Serial.printf("also: http://%s.local\n", HOSTNAME);
  }
}

static void startServer() {
  ws.onEvent(onWsEvent);
  ws.handleHandshake([](AsyncWebServerRequest* r) {
    const char* origin = r->hasHeader("Origin") ? r->header("Origin").c_str() : "";
    return control::originAllowed(origin, AP_IP.toString().c_str(), HOSTNAME);
  });
  server.addHandler(&ws);
  server.on("/", HTTP_GET, [](AsyncWebServerRequest* r) {
    r->send(200, "text/html", (const uint8_t*)INDEX_HTML, strlen(INDEX_HTML));
  });
  server.onNotFound([](AsyncWebServerRequest* r) { r->send(404, "text/plain", "not found"); });
  server.begin();
  Serial.println(F("http + websocket server up on port 80"));
}

// ---------------------------------------------------------------- arduino
void setup() {
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);   // active low -> off

  Serial.begin(115200);

  // Serial here is HWCDC (native USB-Serial-JTAG). It drops anything written
  // while no host is attached, and the USB device re-enumerates on reset, so
  // wait for the host to actually come back before printing the banner.
  // Bail out after 3 s so the servos still run with no monitor attached.
  unsigned long t0 = millis();
  while (!Serial && (millis() - t0) < 3000) {
    digitalWrite(LED_PIN, LOW);
    delay(50);
    digitalWrite(LED_PIN, HIGH);
    delay(50);
  }
  // Never block on a write when nothing is listening.
  Serial.setTxTimeoutMs(0);
  delay(200);

  Serial.println();
  Serial.println(F("ESP32-C3 Super Mini + HW-566 - FLOATY flap console boot"));

  // A reboot takes the AP down and drops every phone, which looks exactly like
  // flaky WiFi. Servo current sagging the 5V supply is the usual culprit.
  if (esp_reset_reason() == ESP_RST_BROWNOUT) {
    Serial.println(F("!! last reset was a BROWNOUT: servos sagged the 5V supply"));
  }

  inbox = xQueueCreate(32, sizeof(InMsg));
  ctl.begin(loadSettings());

  // ESP32Servo needs timers allocated before attach()
  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);
  ESP32PWM::allocateTimer(2);
  ESP32PWM::allocateTimer(3);

  // Boot holding each wing at its Manual reference, stopped: with a linkage
  // attached, a mechanism that starts flapping at power-on is a hazard.
  attachServos();
  lastWings = ctl.eng.step(0, ctl.s.cycleMs);
  lastServo = servoMap.step(lastWings, ctl.s, 0);
  writeServos();

  printHelp();
  printState();

  startWifi();
  startServer();
}

static void heartbeat() {
  static unsigned long lastBlinkMs = 0;
  static bool on = false;
  unsigned long now = millis();
  if (now - lastBlinkMs < 500) return;
  lastBlinkMs = now;
  on = !on;
  digitalWrite(LED_PIN, on ? LOW : HIGH);   // active low
}

static void reportClients() {
  static int lastCount = -1;
  static unsigned long lastCheckMs = 0;
  unsigned long now = millis();
  if (now - lastCheckMs < 1000) return;
  lastCheckMs = now;

  int n = WiFi.softAPgetStationNum();
  if (n != lastCount) {
    lastCount = n;
    Serial.printf("[wifi] clients connected: %d\n", n);
  }
  ws.cleanupClients();   // same 1 s cadence; frees sockets of vanished phones
}

void loop() {
  heartbeat();
  pollSerial();
  drainInbox();
  apply(ctl.tick(millis()), 0, "");
  runMotion();
  broadcastState();
  saveSettingsIfDue();
  reportClients();
}
