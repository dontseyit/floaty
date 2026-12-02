# FLOATY flap console redesign: design

Date: 2026-12-02
Status: approved 2026-12-02

## Why

The FLOATY body is now built. It's a floating robot with two flapping wings, each driven by its own servo. The current web console is organised around the servos: each servo gets a from → to sweep range, and one Sweep button drives both. That fits bench calibration, but it doesn't match how the robot is actually flown:

- You think in **wing poses**: wing facing back, facing down, facing forward.
- A flap is a sweep of **±N degrees around a reference pose**.
- The **reference pose** decides what the robot does: forward, back, up, or turn.

The phone is the only controller, so the phone-to-board link has to behave like a normal WiFi connection. Letting go of a control must stop the robot every time, quickly.

## Goals

- Each wing has three settings: a reference angle, a flap amount (±N°), and a direction (for a servo mounted the other way round).
- Each servo also has a **trim**, a small offset that corrects a servo arm sitting part of a spline tooth off. The user asked for this after review.
- **Manual mode**: set each wing's reference and flap, plus the shared speed and stroke shape, then start and stop flapping.
- **Drive (navigation) mode**: hold-to-move buttons for Forward, Back, Up, Turn left and Turn right. Each runs a saved, editable motion preset.
- Turning works by drag asymmetry: the two wings sweep toward opposite sides at the same time, each with a fast push stroke and a slow return. One wing pushes air forward, the other pushes it back, and the body spins.
- A stable phone link over a WebSocket. The robot stops on its own when the link is lost.
- Smooth motion: switching motions, starting and stopping all glide instead of jumping.

## Non-goals

- WiFi station (join-a-router) mode. The board stays an access point only. This was decided earlier and must not come back.
- A captive portal. On iOS, cancelling the portal sheet disconnects the phone.
- A separate speed for each drive motion. One shared speed slider covers all of them.
- Endpoints mode and the "both servos 0/90/180" buttons. Both are dropped. The Setup tab's Back / Down / Forward check buttons replace the latter.
- Coordinating several phones driving at once. The last command wins.
- Over-the-air firmware updates.
- Wings flapping at different rates. Both wings always share one cycle.

## Anti-goals

These would make this a failure even if everything technically works:

- The wings jump or slam: on a motion switch, at start, at stop, or at boot. The linkage is plastic.
- The robot keeps flapping after the phone link drops, the page is closed, or the screen locks mid-hold.
- The robot stops at random while driving on a good link. This is the reason for the WebSocket. The old server could freeze for up to 5 s.
- Any servo command outside 0–180°.

## Constraints

- **Hardware:** ESP32-C3 Super Mini (single core, 4 MB flash), HW-566 expansion board, two GH-S37D 9 g analog servos. Servo signals are on GPIO4 and GPIO5, at 50 Hz with 500–2500 µs pulses. A GH-S37D moves about 60° in 0.1 s at 4.8 V, so very fast push strokes will run out of travel (see Speed limits).
- **Power:** 5 V via USB. Servo current can brown out the board. The firmware already logs a brownout at boot. Keep that.
- **WiFi (keep exactly as is):**
  - Access point only, SSID `FLOATY-SERVO`, channel 1, address `192.168.4.1`, `floaty.local` via mDNS.
  - TX power 8.5 dBm (the Super Mini antenna needs it).
  - The access point waits 3600 s before dropping an idle phone.
  - The reason is logged when a phone leaves.
- **Page:** fully self-contained and served from flash, since the board has no internet. It must work in mobile Safari on iOS 15 and later and in current Chrome on Android. Avoid JS APIs newer than that. Example: use `AbortController` + `setTimeout`, not `AbortSignal.timeout()`.
- **Toolchain:** PlatformIO, Arduino-ESP32 core 3.3.11, environment `esp32-c3-devkitm-1`.
- **Flash:** the app currently uses 87.6% of its 1.25 MB partition. If the new libraries don't fit, switch to `board_build.partitions = huge_app.csv`. OTA isn't used, so nothing is lost.
- **Licence:** the project is MIT. ESPAsyncWebServer and AsyncTCP are LGPL-3.0. That's fine for this use. Anyone distributing built firmware takes on the LGPL's relinking obligations.
- **Serial console:** stays available over USB for bench work.

## Approaches

| # | Approach | Trade-off | Outcome |
|---|----------|-----------|---------|
| 1 | Keep the built-in `WebServer`, with polling every 0.4 s and one HTTP request per tap | Smallest change. But that server serves one connection at a time and waits up to 5 s on an idle socket, which Chrome opens as a spare. With a 2 s auto-stop, the robot would stop at random mid-drive. Stretching auto-stop past 5 s means a 6 s runaway after link loss. | Rejected |
| 2 | **WebSocket via ESPAsyncWebServer + AsyncTCP** | One new library, and the server code is rewritten (the page is rewritten anyway). Handles several connections at once, so there's no 5 s freeze. Commands and state flow both ways instantly. Auto-stop can be tight (~1 s) without misfiring. | **Chosen** by the user ("make it more stable") |
| 3 | The phone computes the flap and streams servo angles | Every WiFi hiccup shows up as jerky wings. The board must own the motion. | Rejected |

Library versions at time of writing: `esp32async/ESPAsyncWebServer` 3.12.1 and `esp32async/AsyncTCP` 3.6.1, both in the PlatformIO registry.

## Design (decided)

Items marked *(our call)* were proposed in the conversation and accepted without changes by the user, or were settled while writing this up. Everything else came from the user directly.

### 1. Wing angles

- Every angle in the UI and in presets is a **wing angle**: 0° = wing facing back, 90° = facing down, 180° = facing forward.
- **Direction**, Normal or Reversed, is stored **per servo**, because it describes how that servo is mounted. *(our call)*
- **Trim** is also stored **per servo**, for the same reason. It's an offset of −20° to +20° in servo degrees, whole degrees (1° ≈ 11 µs).
- The full mapping is: servo angle = (`wing` if Normal, `180 − wing` if Reversed) + `trim`.
- The trim exists because a 9 g servo arm can only be refitted in steps of one spline tooth, about 15°. Without it, a wing that sits a few degrees off would make every together motion push unevenly, and the robot would drift into a turn.
- Wings are named **Left** and **Right**. A setting, **"Left wing is Servo 1 / Servo 2"**, decides which servo each wing uses. *(our call)*
- Flipping "Left wing is" swaps which servo plays which wing, and each servo keeps its own Direction. Together motions look the same after a flip, and opposite motions (turns) reverse. That makes the flip the fix for turns that go the wrong way.
- If Direction were tied to the Left/Right label instead, flipping would mirror the whole frame: Forward would drive backward and turns would not change. Don't do that.
- In the UI, the Direction rows sit under the wing currently using each servo, so their values swap places when the flip changes.
- Defaults: left = Servo 1 (GPIO4), Normal; right = Servo 2 (GPIO5), Reversed. This matches today's default of servo 2 mirrored.
- The final servo angle (after trim) is always clamped to 0–180°. With a non-zero trim, one end of the wing's travel can therefore be a few degrees short. That's acceptable.

### 2. Motion model

A **motion** is:

| Field | Meaning | Range |
|-------|---------|-------|
| `ref` (per wing) | Reference wing angle the flap centres on | 0–180° |
| `amp` (per wing) | Flap amount; the wing sweeps `ref ± amp` | 0–90° |
| `split` | Share of each cycle spent sweeping **toward forward** (increasing wing angle). The rest of the cycle sweeps back. 50 = even. Below 50 = fast stroke toward forward. Above 50 = fast stroke toward back. | 20–80 |
| `opposite` | false = wings sweep **together**; true = wings sweep **opposite** ways at the same time | bool |

Plus one shared **speed** in flaps per second (one flap = one full cycle there and back). Keep today's limits: one cycle takes 0.3–6 s, roughly 0.17–3.3 flaps/s.

**Stroke shape** *(our call)*. Phase φ runs from 0 to 1 over one cycle, shared by both wings. With s = split / 100, the position p runs from −1 to +1:

- for φ < s: p = −cos(π · φ / s), sweeping toward forward
- for φ ≥ s: p = cos(π · (φ − s) / (1 − s)), sweeping back

The motion eases into each end (zero speed at both ends), so the linkage is never slammed. At split 50 this is exactly today's cosine sweep. Position is continuous across the boundary.

**Wing angles from p:**

- Left wing = `refL + ampL · p`
- Right wing = `refR + ampR · p` when together, or `refR − ampR · p` when opposite

When opposite, the right wing sweeps back during the left wing's forward stroke. Its fast stroke therefore points the other way, which is the turn.

**Turn left vs turn right.** Turn right is Turn left with `split` mirrored (100 − split). With the default split of 30:

- Turn left: left wing fast toward forward, right wing fast toward back.
- Turn right: the reverse.

Which physical way the robot spins gets confirmed on the real body. The Left/Right servo assignment fixes it if it's wrong.

**Speed limits.** The fast stroke can be shorter than the servo can physically travel. Example: 3 flaps/s at split 20 leaves about 67 ms for the stroke. The wing then turns back early and the flap gets shallower. That's acceptable, but it isn't obvious from the sliders. The page should show a quiet hint when `2·amp` degrees in the fast stroke's time exceeds about 600°/s. *(our call; threshold is a firmware/page constant)*

### 3. Glide (smooth transitions)

*(our call)* The values the motion engine actually uses never jump; they slew toward their targets:

- `ref` slews at a maximum rate, starting at about 300°/s (about 0.5 s for a 150° swing from Forward to Back).
- `amp` ramps at a maximum rate. It ramps up from 0 when flapping starts and down to 0 when flapping stops.
- **Stopping** means `amp` ramps to 0 and the wings come to rest at the current `ref`, held there. Servos stay powered.
- Glide rates are firmware constants (calibration knobs), not UI settings.
- The phase φ keeps running through a glide, so switching motion mid-flap doesn't restart the stroke.

### 4. Firmware states

| State | What runs | Entered by | Left by |
|-------|-----------|------------|---------|
| Stopped | Holding pose, amp gliding to 0 | Boot, Stop, release, auto-stop | Manual Start, Drive press, Try press |
| Manual | The Manual settings | Manual tab Start | Stop, auto-stop, any drive press |
| Drive | One drive motion (Forward, Back, Up, Turn L, Turn R) | Press-and-hold on the Drive tab or a Try button in Setup | Release, Stop, auto-stop |

Servos can also be **detached** (limp, no PWM) from the Power card. Detaching forces Stopped.

- **Boot:** attach the servos, put each wing at its Manual `ref` with amp 0, and enter Stopped. Never flap at power-on.
- **Live edits:** changing Manual sliders while Manual is running takes effect live, through the glide. Editing a preset while it's held in Try also applies live.
- **Positioning while stopped:** in Stopped, dragging a Manual Reference slider moves that wing there (amp stays 0), so the user can match the pose by eye. Today's page does the same with its range sliders.
- **Check buttons:** the Setup Back / Down / Forward buttons set both wings to 0 / 90 / 180 (gliding), in Stopped.

### 5. Auto-stop (link-loss safety)

*(our call)*

- The client that starts a motion (Manual Start, a Drive press, or a Try press) becomes the **owner** of that motion.
- The board stops (enters Stopped) if the owner:
  - disconnects, or
  - sends nothing for more than about 1 s.
- The page sends a heartbeat every ~250 ms while connected.
- Other connected phones do **not** keep someone else's motion alive. This prevents the case where a watching phone keeps a robot running after the driver's phone drops.
- A motion started from the serial console has no owner and no auto-stop (bench use).
- On the page: releasing a held button sends a stop. So do `pointercancel`, `pointerleave`, the page becoming hidden (`visibilitychange`), and `pagehide`.
- After a reconnect, the page never resumes a hold. The user has to press again.

### 6. Phone ↔ board protocol

- **Page:** `GET /` serves the page from flash. Keep mDNS (`floaty.local`).
- **WebSocket:** `ws://<host>/ws`, JSON text messages.
- **Board → page:**
  - full state on connect and on every change;
  - while moving, also about 5 times a second, so the live "now 104°" readouts update.
  - State includes: the mode, the active drive motion, the live wing angles, attached, all settings and presets, speed limits, and whether this client is the owner.
- **Page → board** message kinds:
  - drive start (motion) / drive stop
  - manual start / stop
  - set a setting (wing assignment, direction, trim, Manual fields, a preset's fields, speed)
  - position a wing while stopped
  - check pose (0/90/180)
  - attach / detach
  - heartbeat
- **Unknown or out-of-range values** are clamped or ignored at the board. This is the trust boundary: never move a servo on a malformed message.
- **Reconnects:**
  - The page reconnects automatically with a short backoff (0.5 s rising to 2 s).
  - The header shows a link dot plus "connected" / "reconnecting".
  - After an auto-stop it briefly shows "stopped: link lost".
  - On reconnect the page rebuilds itself from the board's state.
- **Sliders:** a slider being dragged must not be pulled back by an incoming state update. Today's page already handles this ("touched" / drag tracking). Keep that behaviour.

### 7. Settings storage

Stored in flash (Preferences / NVS) and written 1.5 s after the last change. This is today's debounced save, so a slider drag costs one write.

- Wing assignment (which servo is the left wing), and Direction and Trim per servo (section 1).
- Manual settings: `ref` and `amp` per wing, `split`, `opposite`.
- The four drive presets: Forward, Back, Up and Turn. Each has one `ref` and one `amp` used for both wings (the wing-angle frame handles mirroring), plus `split` and `opposite`. Turn R is derived from Turn as described in section 2.
- Speed. Manual and Drive share one speed value. *(our call: the Manual and Drive tabs show the same slider value)*

Starting values for the presets:

| Motion | ref | amp | split | wings |
|--------|-----|-----|-------|-------|
| Forward | 15° | ±15° | 50 | together |
| Back | 165° | ±15° | 50 | together |
| Up | 90° | ±30° | 50 | together |
| Turn | 90° | ±30° | 30 | opposite |

Old keys (`r1f`, `r1t`, `r2f`, `r2t`, `stroke`) are ignored. The first boot after the update uses the defaults above.

### 8. The page: three tabs

The mockups are in `.superpowers/brainstorm/21471-1796237085/content/`, in `layout.html` (option A) and `manual-setup.html`. They're git-ignored and kept locally for reference.

**Header (all tabs):** title, link dot, and the link text described in section 6.

**Drive tab**
- A pad with Forward at the top, Turn L / Up / Turn R in the middle row, and Back at the bottom.
- A speed slider in flaps/s.
- A large Stop button.
- Pad buttons are hold-to-move: press starts the motion and release stops it (section 5). Only one motion runs at a time. Pressing a second button switches to it, and releasing the active button stops. *(our call)*
- No slide-to-switch *(our call)*:
  - On touch screens a finger stays bound to the button it first pressed. Sliding off that button does nothing until the finger lifts, and lifting stops.
  - Supporting a slide would also briefly run Up on the way from Forward to Back.
  - To switch without stopping, press the new button with a second finger.
- Buttons must not trigger text selection, the long-press callout or page scrolling on iOS and Android. Use `touch-action: none`, `user-select: none`, `-webkit-touch-callout: none`, and prevent `contextmenu`.

**Manual tab**
- A card for each wing (Left, Right) showing:
  - its live angle;
  - a Reference slider (0–180, ticks labelled back / down / fwd);
  - a Flap ± slider (0–90).
- A shared card with Speed, the Push/return split (label it by direction, e.g. "fwd 30 / back 70"), and a Together / Opposite segmented switch.
- Start flapping / Stop buttons, tap-to-toggle.

**Setup tab**
- **Wings card:**
  - "Left wing is" Servo 1 · GPIO4 / Servo 2 · GPIO5;
  - Direction (Normal / Reversed), shown under the wing each servo currently plays (section 1);
  - a Trim slider (−20 to +20°) under each Direction row. Touching a Trim slider stops any motion and puts both wings at Down 90°, so the user can line them up by eye. *(our call)*
  - Back 0° / Down 90° / Fwd 180° check buttons, with the hint "both wings should point the same way".
  - Only Back and Fwd reveal a wrong Direction, as wings pointing opposite ways. Down can't, because Direction leaves 90° unchanged.
- **Drive motions card:**
  - Forward, Back, Up and Turn, each showing a one-line summary (e.g. "15° ±15 · 50/50 · together").
  - Tap a row to open its sliders: Reference, Flap ±, Push/return, Together/Opposite.
  - Each open row has hold-to-try buttons: "Try" for Forward, Back and Up; "Try L" / "Try R" for Turn.
- **Power card:** Attach / Detach (limp).

**Look:** keep today's visual style (system font, CSS variables, light/dark via `prefers-color-scheme`, cards, 2.75 rem minimum touch targets, honours `prefers-reduced-motion`).

### 9. Kept as is from the current firmware

- The whole WiFi access-point setup listed under Constraints.
- Writing servos in microseconds from a float angle (smooth slow strokes).
- ESP32Servo, timer allocation, 50 Hz, 500–2500 µs.
- The heartbeat LED, and the serial `w` wifi status and `p` state commands.
- The debounced settings save.

## Testing

- **One host-runnable check** (a plain C++ or small script test, no framework) covering:
  - the stroke shape: continuous at φ = s and at the wrap, p = −1 at φ = 0, p = +1 at φ = s, split 50 matches today's cosine;
  - wing → servo mapping: Direction, Trim, Left/Right assignment (Direction and Trim follow the servo), clamping after trim;
  - opposite mode: the wings move in opposite directions.
- **Build:** `pio run` succeeds and the image fits the partition.
- **Bench checklist on the real robot:**
  1. Boot: wings come to rest at their Manual reference with no flapping.
  2. Setup → Back, then Fwd: both wings point the same way each time. If one points the opposite way, flip that servo's Direction. Then Setup → Down: adjust each Trim until both wings point straight down and match.
  3. Manual: start/stop. Change the reference while running and it glides.
  4. Drive: hold Forward, then press Back with a second finger. The wings glide across with no jump.
  5. Drive: release stops within ~0.5 s.
  6. Hold Forward, then turn off the phone's WiFi. The robot stops within ~1 s, and the serial log shows the auto-stop.
  7. Hold, then lock the phone screen. The robot stops.
  8. A second phone connected and idle doesn't keep the first phone's hold alive.
  9. Try L / Try R spin opposite ways. If they're swapped, flip "Left wing is".
  10. Flap hard at top speed for a few minutes with serial attached. No reboot, and no BROWNOUT line at boot.

## Left to the builder

- The exact JSON message format and field names.
- The exact values of the glide rates, heartbeat interval, auto-stop timeout and fast-stroke hint threshold, within the ranges above.
- The serial command set, updated to the new model. Keep `h`, `p`, `w`, `x` (stop), `d`/`a` (detach/attach). Replace `1` / `2` / `b` / `r` / `e` with equivalents for wing angle, ref/amp and drive motions.
- Whether to gzip the page in flash.
- Whether to switch to `huge_app.csv`, if the build doesn't fit.
- Code structure. Today's single `main.cpp` plus `index_html.h` is fine; don't split it into more files than needed.
- The exact library versions to pin in `platformio.ini`.
