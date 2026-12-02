# floaty - ESP32-C3 Flap Servo Controller

<img alt="work in progress" src="https://img.shields.io/badge/work%20in%20progress-8A2BE2">

A simple dual-servo controller for prototyping a floating robot flaps. Developed for the EMBL robotics club.

Built for the ESP32-C3 Super Mini with HW-566 expansion board, driving two GH-S37D micro servos with smooth, synchronized motion.

## Hardware

| Component | Role |
|-----------|------|
| ESP32-C3 Super Mini | Main microcontroller |
| HW-566 expansion board | 3-pin servo headers, 5V power rail |
| 2x GH-S37D micro servos | 9g analog servos (500-2500 us pulse) |

### Wiring

```
HW-566 Servo Headers (S / V / G):
  Servo 1 signal -> GPIO4
  Servo 2 signal -> GPIO5
  V  -> 5V rail on HW-566 (NOT the C3's 3.3V pin)
  G  -> GND, shared with ESP32-C3
```

## Quick Start

1. **Build & Flash**: Open in PlatformIO, select the `esp32-c3-devkitm-1` environment, build and upload.

2. **Connect**: The board creates its own WiFi network `FLOATY-SERVO` (password: `servotest123`).
   It has no internet, and phones notice:
   - **Android**: when "No internet access" pops up, pick **Stay connected / Keep Wi-Fi** and tick "Don't ask again". If mobile data is on and you skip this, Android sends traffic over mobile data and `192.168.4.1` won't load. Also turn off "Switch to mobile data" (Samsung) / "Adaptive connectivity" (Pixel).
   - **iPhone**: shows "No Internet Connection" under the network. That's normal, and it stays connected.

3. **Open the console**: `http://192.168.4.1` or `http://floaty.local`. The first time, calibrate in the **Setup** tab (below).

4. **Serial**: The serial monitor at 115200 baud takes the same commands as the page. Type `h` for the list.

## Angles

Every angle on the page and in the commands is a **wing angle**:

| Angle | Wing |
|-------|------|
| 0° | facing back |
| 90° | facing down |
| 180° | facing forward |

The Setup settings convert wing angles into servo angles for each servo, so a servo mounted the other way round still means the same pose.

## The Console

The page has three tabs.

### Drive

Hold a button to move; let go to stop.

| Button | Motion (default) |
|--------|------------------|
| Forward | flaps 0–30° (facing back) |
| Back | flaps 150–180° (facing forward) |
| Up | flaps 60–120° (facing down), wings together |
| Turn L / Turn R | flaps 60–120°, wings opposite, fast push stroke one way |

- To switch motion without stopping, press the new button with a second finger.
- Switching glides the wings across instead of jumping.
- The speed slider applies to every motion.

### Manual

- Set each wing's **Reference** (the pose the flap centres on) and **Flap ±**.
- Shared settings:
  - **Speed** in flaps per second;
  - **Push**, the share of each flap spent sweeping toward forward (50 = even, below 50 = fast forward stroke);
  - **Together / Opposite**.
- **Start flapping** runs until **Stop**.
- While stopped, dragging Reference moves that wing there, so you can match the pose by eye.

### Setup

- **Left wing is**: which servo is the left wing.
- **Direction** and **Trim** for each wing's servo.
- **Back / Down / Fwd** check buttons.
- **Drive motions**: the editable presets behind the Drive buttons. Hold **Try** to test one.
- **Power**: attach or detach the servos (detached servos go limp).

### Calibration (once per build)

1. **Setup → Back, then Fwd.** Both wings should point the same way. If one points the opposite way, flip that wing's **Direction**.
2. **Setup → Down.** Adjust each **Trim** until both wings point straight down and match. Trim corrects a servo arm sitting part of a spline tooth off.
3. **Setup → Turn → Hold: Try L.** If the robot spins right instead of left, flip **Left wing is**.

All settings are saved on the board and survive a reboot.

## Safety

- **Boot:** the board starts holding both wings at their Manual reference. It never flaps at power-on.
- **Auto-stop:** the phone that started a motion must keep talking to the board. If it goes quiet for about 1 second (WiFi drop, screen locked, page closed), the robot stops by itself. The page then shows "stopped: link lost".
- **Other phones:** a second phone that's only watching can't keep someone else's motion alive. Any phone's Stop works.
- **Reconnects:** after a reconnect the page never resumes a hold; press again to move.
- **Other web pages:** the board only accepts control connections from its own page.
- **Brownouts:** if the servos sag the 5V supply, the board reboots. The serial log then shows `!! last reset was a BROWNOUT` at boot.

## Serial Commands

Connect via USB (115200 baud). Phones use these same commands over the WebSocket.

| Command | Description |
|---------|-------------|
| `x` | Stop: flapping fades out, wings rest where they are |
| `run` | Start Manual flapping |
| `drive <m>` | Run a drive motion: `fwd`, `back`, `up`, `left`, `right`. There's no auto-stop from serial, so use `x` to stop. |
| `pose <deg>` | Both wings to one wing angle, e.g. `pose 90` |
| `set <key> <v>` | Change a setting (keys below), e.g. `set refL 60` |
| `a` / `d` | Attach / detach servos |
| `p` | Print state |
| `w` | Print WiFi / access point status |
| `h` | Help |

**Setting keys:**

| Group | Keys | Range |
|-------|------|-------|
| Manual | `refL` `refR` | 0–180 |
| | `ampL` `ampR` | 0–90 |
| | `split` | 20–80 |
| | `opp` | 0/1 |
| | `cycle` | 300–6000 ms, one full flap |
| Setup | `left` | 1/2, the servo used by the left wing |
| | `rev1` `rev2` | 0/1, per servo |
| | `trim1` `trim2` | −20…20, per servo |
| Drive motions | `fwd.` `back.` `up.` `turn.` + `ref` / `amp` / `split` / `opp` | as above, e.g. `set turn.split 30` |

## Motion Details

- **The flap:** each wing sweeps `reference ± flap`. Both wings share one cycle, so they stay in step.
- **Push / return split:** sets how much of the cycle goes on the stroke toward forward. Each stroke eases into its ends, so the linkage is never slammed. At 50/50 the flap is a plain smooth back-and-forth.
- **Opposite:** the right wing sweeps the other way. Combined with an uneven split, one wing pushes air forward while the other pushes it back, and the body turns. Turn R is Turn L with the split mirrored.
- **Glide:** the reference moves at up to 300°/s, and the flap amount ramps at 120°/s. Switching between together and opposite blends over 0.5 s. These rates are constants at the top of `src/motion.h`.
- **Speed hint:** if a push stroke would need more than about 600°/s, the page warns that the flap will be shallower than set.

### Default drive motions

| Motion | Reference | Flap | Push | Wings |
|--------|-----------|------|------|-------|
| Forward | 15° | ±15° | 50 | together |
| Back | 165° | ±15° | 50 | together |
| Up | 90° | ±30° | 50 | together |
| Turn | 90° | ±30° | 30 | opposite |

## Code Layout

| File | Role |
|------|------|
| `src/motion.h` | Flap shape, glide, wing → servo mapping (pure C++, host-tested) |
| `src/control.h` | Settings, command language, stop/manual/drive states, auto-stop, state JSON (pure C++, host-tested) |
| `src/main.cpp` | Arduino glue: servos, flash storage, WiFi access point, web + WebSocket server |
| `src/index_html.h` | The phone page |

### Checks (run on your computer, from the repo root)

```sh
c++ -std=c++17 -Wall -I src test/motion_check.cpp -o .pio/motion_check && .pio/motion_check
c++ -std=c++17 -Wall -I src test/control_check.cpp -o .pio/control_check && .pio/control_check
node test/page_check.mjs
```

## Configuration

Constants in `src/main.cpp` (and the glide rates in `src/motion.h`):

| Constant | Default | Description |
|----------|---------|-------------|
| `SERVO_PINS` | 4, 5 | GPIOs for servo 1 and servo 2 |
| `LED_PIN` | 8 | Onboard LED (active low) |
| `PULSE_MIN_US` / `PULSE_MAX_US` | 500 / 2500 | Servo pulse range (us) |
| `AP_SSID` / `AP_PASS` | FLOATY-SERVO / servotest123 | Access point |
| `AP_TX_POWER` | 8.5 dBm | Lowered for the C3 Super Mini antenna |
| `HOSTNAME` | floaty | mDNS name |
| `REF_RATE_DPS` / `AMP_RATE_DPS` | 300 / 120 | Glide rates (`motion.h`) |

## Dependencies

- [PlatformIO](https://platformio.org/) with the Arduino framework (Arduino-ESP32 core 3.x)
- [ESP32Servo](https://github.com/madhephaestus/ESP32Servo): servo PWM
- [ESPAsyncWebServer](https://github.com/ESP32Async/ESPAsyncWebServer) + [AsyncTCP](https://github.com/ESP32Async/AsyncTCP): web page and WebSocket. These are LGPL-3.0; anyone distributing built firmware takes on the LGPL's relinking terms.
- [U8g2](https://github.com/olikraus/U8g2): graphics library, included for potential display support

## WiFi Settings

The board operates as a standalone access point:
- **SSID**: FLOATY-SERVO
- **Password**: servotest123
- **IP Address**: 192.168.4.1
- **Channel**: 1 (configurable)
- **Max Clients**: 4
- **Tx Power**: 8.5 dBm (reduced for stability on C3's antenna)
- **Idle phones** stay connected for up to an hour (the chip's default would drop them after 5 minutes)

These can be changed in `src/main.cpp` by modifying the `AP_*` constants.

## Tips

- **Servo buzzing**: if servos buzz or slam at the ends, narrow the pulse range to 600-2400 us.
- **Short range**: if the AP doesn't appear reliably, reduce WiFi TX power further. If it appears but the range is short, try `WIFI_POWER_11dBm`.
- **Wings jerk when switching motions**: lower `REF_RATE_DPS` in `src/motion.h`.
- **Robot drifts sideways going forward**: re-check Trim at Down. The wings probably don't match.

## License

MIT License - feel free to use and modify for your own projects.
