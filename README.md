# DS4Dongle — Pico 2 W DualShock 4 Bridge

Firmware for the Raspberry Pi Pico 2 W that hosts a DualShock 4 over
Bluetooth Classic and presents it to the PC as a **wired DualShock 4 v2**
(054C:09CC) — including audio to the controller's speaker and headphone jack.

ai;dr: Wireless DS4 dongle for PCs. Acts as a USB connected DS4. Vanilla version: sane defaults that just work. Opinionated version: configurable on Windows, higher refresh rate, wakes the PC with the PS button.

-----

Adapted from [awalol/DS5Dongle](https://github.com/awalol/DS5Dongle), which
does the same for the DualSense. If you have a DualSense, use DS5Dongle
directly.

See [Releases](https://github.com/snipem/DS4Dongle/releases) for the images.

> **Status: pre-release.** Works on the author's hardware (DS4 v1 + Pico 2 W,
> Linux host). Microphone input is not implemented yet. Expect rough edges.

## Features

- All Buttons work
- Touchpad works (one or two touch points and clicks)
- Gyroscope and Accelerometer works
- LED
- Charging detection

- Wired DS4 v2 USB persona with the real HID report descriptor: gamepad,
  motion sensors, touchpad, rumble, lightbar
- Calibration passthrough (BT report 0x05 translated to USB report 0x02)
- Audio out to the controller speaker and headphone jack: USB audio at the
  DS4's native 32 kHz stereo, SBC-encoded on-device (no resampling); routing
  auto-switches when a headset is plugged into the jack
- Headset-style audio device (`audio_follow_jack`, on by default): like a PS4,
  the dongle only presents a USB audio device while something is plugged into
  the controller's 3.5 mm jack, so Windows and friends switch their default
  output to it on plug and back off on unplug. Two consequences: while the jack
  is empty there is no audio device at all (the built-in speaker is unreachable
  too, unless `speaker_select=1`), and showing/hiding it requires a USB
  re-enumeration, so the host briefly re-detects the controller on each jack
  transition (Steam shows a reconnect; input is not interrupted). Set
  `audio_follow_jack=0` for a permanently visible audio device
- Volume/mute from the host mapped to the controller
- Pairing and controller management via the BOOTSEL button, persistent
  pairings in flash
- Configurable over HID feature reports (`tools/config_tool.py`, or
  `tools/config_web.html` in Chrome/Edge): polling rate, audio routing,
  jack-following audio device, inactivity timeout, wake-on-PS, and more
- Opinionated variant: configurable on Windows, 1 kHz and wake-on-PS by default (see
  [Firmware variants](#firmware-variants))

## Configuring

Two front-ends for the same HID config reports:

- `tools/config_tool.py` -- CLI (`get`, `set name=value ...`, `fields`).
- `tools/config_web.html` -- a WebHID page for Chrome/Edge. WebHID needs a
  secure context, so serve it rather than opening the file directly:

  ```sh
  make serve          # or: make serve PORT=9000
  # then open http://localhost:8000/tools/config_web.html
  ```

With the **vanilla** firmware both are blocked on **Windows**: the config report
IDs 0xF6-0xF9 are handled by the firmware but are not declared in the HID report
descriptor (which is kept byte-identical to a real DS4 v2), and Windows drops
GET/SET_FEATURE for any undeclared report id. They work on Linux, macOS and
ChromeOS as-is. The **opinionated** firmware declares the reports, so both tools
work on Windows too (see [Firmware variants](#firmware-variants)).

## Firmware variants

| | `ds4-bridge.uf2` (vanilla) | `ds4-bridge-opinionated.uf2` |
|---|---|---|
| Description | DS4 USB-BT Bridge that tries to act as a regular DS4 | DS4 USB-BT Bridge that introduces comfort features like higher polling rates and web configuration on Windows |
| USB persona | byte-identical to a real DS4 v2 | DS4 v2 + declared config reports 0xF6-0xF9 (distinguishable) |
| Features | Might be safe for anti-cheat protection (no guarantees) | Has a much higher polling rate (4x) than the default controller. Browser Config Tool even on Windows |
| Disadvantages | Windows will not allow to access the Browser Config Tool | Might be detected by Anti Cheat |
| Config tools on Windows | no | yes |
| Default polling rate | 250 Hz (stock) | real-time / 1 kHz |
| Wake PC from sleep with PS button (`enable_wake`) | off (opt-in) | on |

Waveshare RP2350B-Plus-W builds: `ds4-bridge-waveshare.uf2` (vanilla) and
`ds4-bridge-waveshare-opinionated.uf2`.

The defaults only apply to a fresh config; a dongle that already has a saved
config keeps its `polling_rate_mode` and `enable_wake` when you switch variants.

With wake enabled the dongle adds a small HID keyboard interface, sets the
USB remote-wakeup bit and stays on USB while no controller is connected. When
the PC sleeps, the dongle switches the controller off after ~3 s (in both
variants). Pressing PS turns it back on; as soon as it reconnects the dongle
signals a USB resume and sends F15 keystrokes so Windows stays awake (any
button does the same if the controller is still connected). The PC's BIOS/OS
must allow USB wake (on Windows: Device Manager → the dongle's HID keyboard →
Power Management → "Allow this device to wake the computer").

## Flashing

1. Hold BOOTSEL while plugging the Pico 2 W in; it mounts as a USB drive.
2. Copy `ds4-bridge.uf2` onto it.

Grab pre-built firmware from the Releases page (`ds4-bridge.uf2`; the
`-debug` variant adds a USB serial console for troubleshooting and changes
the USB persona — don't use it for play).

## Pairing

1. With the controller off, hold **Share**, then **PS**, until the lightbar
   double-flashes rapidly.
2. Short-press the Pico's **BOOTSEL button**. The LED blinks while searching
   and turns solid when connected; the lightbar flashes gold once.
3. Afterwards a plain PS press reconnects. The dongle only appears on USB
   while a controller is connected.

BOOTSEL while running: **click** = pair/switch controller, **double-click** =
reboot, **triple-click** = reboot into the bootloader for flashing,
**hold ~1.5 s** = forget all controllers.

## Building

Requires `arm-none-eabi-gcc`, CMake, Ninja, and pico-sdk 2.3.0 with TinyUSB
pinned to 0.21.0:

```sh
git clone --depth 1 --branch 2.3.0 https://github.com/raspberrypi/pico-sdk
git -C pico-sdk submodule update --init --recursive
git -C pico-sdk/lib/tinyusb fetch --depth 1 origin refs/tags/0.21.0:refs/tags/0.21.0
git -C pico-sdk/lib/tinyusb checkout 0.21.0

cmake -S . -B build -G Ninja -DPICO_SDK_PATH=$PWD/pico-sdk
cmake --build build
# → build/ds4-bridge.uf2
```

`-DENABLE_SERIAL=ON -DENABLE_VERBOSE=ON` builds the debug variant;
`-DOPINIONATED=ON` (or `make opinionated`) builds the opinionated variant.

## Testing

```sh
make test          # or: cmake -S tests -B build/tests -G Ninja && cmake --build build/tests && ctest --test-dir build/tests
build/tests/ds4_tests wake     # only the cases whose name contains "wake"; -v shows firmware printf output
```

Host unit tests build the firmware logic with the **native** compiler (gcc/clang,
MinGW on Windows). They don't need the Pico SDK, the ARM toolchain or a
controller. The firmware sources compile unchanged: headers in `tests/fakes/`
stand in for `tusb.h`, `pico/time.h`, `pico/sync.h` and the rest, and route
every hardware call into one fake (`tests/fakes/fake_hw.h`). The tests drive
that fake: a manual clock, USB bus state (suspended, mounted, endpoint ready),
and the config. They then check what the firmware did: keyboard reports sent,
controller power-offs, volume bytes pushed, re-enumerations. CI runs the suite
under ASan and UBSan on every push and PR (`test` job in
`.github/workflows/build.yml`).

Pure protocol logic lives in `src/ds4_proto.h` (report layouts, BT↔USB
translations, output-report builders, mic SBC framing) and `src/crc32.h`. Config
defaults and validation live in `src/config_rules.cpp`. These are written so the
firmware and the tests share the same code.

### What is covered

COVERAGE_TABLE

Each historical bug below has a test that fails if the bug comes back. This was
checked by putting each bug back into the source and confirming the suite goes
red:

| Commit | Mistake / protocol misunderstanding | Test |
|---|---|---|
| `55e5548` | Touch guard read offset 33 (touch timestamp) instead of 32 (`num_touch_reports`), so ~100% of input was dropped during mic sessions | `input: touch guard reads num_touch_reports at offset 32…` |
| `a191a54` | Duplex variants of 0x12–0x19 carry a non-0x11 state block (`num_touch_reports=213`) | `input: malformed duplex state blocks are dropped…` |
| `b4e8f18` | Gyro calibration words: BT is all-plus-then-all-minus, USB is interleaved per axis. The mapping had them backwards, so gyro read ~300x too high and yaw was inverted | `calibration: …` (2 cases) |
| `043c450` | 0xA3 firmware info is 45 bytes over BT and 48 over USB. Without padding, tools flagged the dongle as a "clone" | `feature: 0xA3 firmware info is zero-padded…` |
| `5dd7f90` | The host volume update also set mic volume = 0, which silently muted the headset mic | `output: host volume changes never touch the mic gain` |
| `4f4887f`, `98af665` | Mic enable is header bit 2 (0x24) plus a mic-volume update at max gain. Speaker reports must carry the mic bits too | `output: mic enable…`, `audio: speaker reports keep the mic-enable bits` |
| `a191a54` | A bare 0x9C syncword also appears inside SBC payloads, and one misaligned frame wedged the decoder | `mic: only a full 9c 31 1d header starts a frame…` + 3 framing cases |
| `fba2c0c` | bluedroid returns mono PCM with stride 2, so the mic played at half speed | `mic: decoded PCM is read with stride 2` |
| `32fa88b` | GET_CUR recomputed the volume instead of echoing the last SET. Linux flagged the mixer as "sticky" and pinned it at max | `usb volume: GET_CUR returns exactly the last SET_CUR…` |
| `2b6f5ea`, `d6c7245` | The DS4 amp is linear at 1 dB/byte and saturates at byte 80 (not 87, not 100) | `usb volume: advertised -73..-1 dB maps linearly onto DS4 bytes 20..80…` |
| `c1cea4f`, `c9871ce` | USB volume ranges must match a real DS4 v2 byte for byte. Mic CUR was seeded out of range | `usb volume: advertised ranges…`, `usb volume: mic GET_CUR is inside…` |
| `c9871ce`, `a347c35`, `a76a346` | Vanilla defaults must stay stock: 250 Hz, no wake. A version bump resets old configs | `config: blank flash -> vanilla defaults…`, `config: a different config_version…` |
| `284a25a` | A host in S3 may reset the port instead of suspending it, so the controller was never powered off. `wake_on_bt_disconnect()` was never called | `power-off: unconfigured device…`, `power-off: never without a controller link` |
| — | Bits 2–7 of byte 6 are a report counter, not buttons (wake, PS shortcut, idle detection) | `wake: the report counter in byte 6…`, `ps shortcut: the report counter…`, `input: byte 6 counter bits…` |
| — | Deliberate USB reconnects (FUNC_RECONNECT, jack follow) look like a suspend and must not power the controller off | `power-off: deliberate USB reconnect…` |
| — | Linux sometimes leaves REMOTE_WAKEUP unset, so a forced DCD wake is needed. Windows re-sleeps without a second F15 | `wake: Linux quirk…`, `wake: button press while suspended…` |
| `99a3da6` | Jack-follow re-enumeration: 300 ms debounce, 150 ms bus-down gap, never while suspended | `jack follow: …` (5 cases) |
| `cef7a0c`, `241e5c6` | `Config_body` is described three times (firmware, `config_tool.py`, `config_web.html`). Drift silently shifts every later field | `tests/test_config_layout.py` (ctest `config_layout_contract`) |

### What is not covered (still needs a controller)

- BTstack/HCI/L2CAP handling, pairing and reconnects (`bt.cpp` outside the
  helpers it calls). The tests would only exercise their own mocks.
- The audio pipeline's timing: SBC encode/decode, the inter-core queues, the
  ISO IN jitter buffer, and the mic keepalive. The open mic under-clock during
  duplex audio (TODO.md) is in this group. Pulling the keepalive decision out
  into a pure function would make it testable.
- USB descriptors. Their lengths are checked by `static_assert`s at compile
  time, but byte-identity to a real DS4 v2 is only verified against a capture.
- Real host behaviour: Windows wake-and-resleep, PipeWire, Steam. The tests
  encode the behaviour observed so far; they can't discover new quirks.

### Adding a test

- **A protocol fact or report layout:** add a helper to `src/ds4_proto.h`, call
  it from the firmware, and pin the bytes down in `tests/test_ds4_proto.cpp`.
- **A state machine in a module that touches hardware:** add the missing calls
  to `tests/fakes/`, then `#include "../src/<module>.cpp"` in the test file
  (see `test_wake.cpp`). That gives access to the module's file-static state.
  If you add a static to that module, reset it in the test's `*_test_reset()`.
- **A bug fixed on hardware:** add a test that fails without the fix and name
  the commit in the test name, so the next regression leads straight to the
  history.

## Debugging

The debug firmware (`ds4-bridge-debug.uf2`, or a `-DENABLE_SERIAL=ON` build)
differs from the production build in three ways: it adds a USB CDC serial
console, it stays on the USB bus from boot (the production build hides USB
until a controller is connected), and the watchdog is disabled so a fault
prints instead of silently rebooting.

To use it:

1. Flash the debug UF2 (see [Flashing](#flashing)).
2. Open the serial console — the port appears as soon as the Pico boots:

   ```sh
   # Linux (any of these)
   tio /dev/ttyACM0
   picocom -b 115200 /dev/ttyACM0
   # Windows: PuTTY on the new COM port, 115200 baud
   ```

3. Reproduce the problem (pair, connect, play audio). Log lines are prefixed
   by subsystem: `[HCI]` Bluetooth link events (inquiry, connect, auth,
   encryption, disconnect reasons), `[L2CAP]` HID channel setup and traffic,
   `[BT]` button actions and pairing state,
   `[AUDIO]`/`[Audio]` USB audio and SBC pipeline, `[CMD]`/`[Config]` config
   reports, `[USBHID]` report forwarding.

What healthy output looks like: pairing runs `Gamepad found` →
`ACL connected` → `Authentication complete` → `Encryption change ... enabled=1`
→ `HID Control opened` → `HID Interrupt opened` → `Connected DS4 Controller`.
A `Disconnected reason=0x13` right after `HID Control opened` means the
controller aborted the handshake; `reason=0x08` is a supervision timeout
(range/battery). If the controller connects and immediately drops with the
production build but works in debug, suspect the watchdog (a stall >1 s
reboots the dongle).

Notes: the debug build's USB persona differs (extra CDC interface, audio
visible before a controller connects), so drivers and games may treat it
differently — use it for diagnosis only. While USB audio is streaming, the
console fills with send-FIFO warnings during (re)connects; pause or suspend
the dongle's audio sink to get a clean pairing trace.

## Resources

Built on the work of others:

- [awalol/DS5Dongle](https://github.com/awalol/DS5Dongle) — the codebase
  this is forked from (BT host, USB bridge, config system, RAM relocation)
- [psdevwiki DS4-BT](https://www.psdevwiki.com/ps4/DS4-BT) — report layouts,
  audio report 0x17, CRC scheme
- [sensepost dual-pod-shock](https://github.com/sensepost/dual-pod-shock) —
  DS4 Bluetooth audio research
- [GP2040-CE](https://github.com/OpenStickCommunity/GP2040-CE) — the DS4 v2
  HID report descriptor
- [usedbytes/picow_ds4](https://github.com/usedbytes/picow_ds4) — prior art
  for DS4-on-Pico
- Raspberry Pi pico-sdk, BlueKitchen BTstack, TinyUSB

Developed with the assistance of Claude (Fable 5), verified on real hardware.

## License

MIT, same as DS5Dongle. See [LICENSE](LICENSE).
