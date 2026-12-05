// Fake hardware layer for host tests.
//
// The headers next to this one (tusb.h, pico/time.h, pico/sync.h, ...) shadow
// the real Pico SDK / TinyUSB headers on the test include path, so firmware
// sources compile unchanged on the host. Every call they declare lands in the
// single global `hw` below: tests set inputs (clock, bus state) and inspect
// outputs (reports sent, power-offs, volume pushes).

#pragma once

#include <cstdint>
#include <vector>

#include "config.h"

struct FakeHidReport {
    uint8_t instance;
    uint8_t report_id;
    std::vector<uint8_t> data;
};

struct FakeKbdReport {
    uint8_t instance;
    uint8_t modifier;
    uint8_t key; // first keycode, 0 = release
};

struct FakeVolume {
    uint8_t left, right, speaker;
};

struct FakeHw {
    // --- inputs ------------------------------------------------------------
    uint64_t now_us = 10'000'000;    // never 0: firmware uses 0 as "unset"
    bool suspended = false;          // tud_suspended()
    bool mounted = true;             // tud_mounted()
    bool connected = true;           // tud_connected()
    bool hid_ready = true;           // tud_hid_n_ready()
    bool host_reading = true;        // a present host reads gamepad reports (test_wake run_ms)
    bool remote_wakeup_enabled = true; // host set DEVICE_REMOTE_WAKEUP
    bool headset = false;            // audio_headset_plugged()
    Config_body config{};            // get_config()

    // --- outputs -----------------------------------------------------------
    int remote_wakeup_calls = 0;
    int dcd_remote_wakeup_calls = 0;
    int power_off_calls = 0;
    int connect_calls = 0;
    int disconnect_calls = 0;
    int itf_reset_calls = 0;
    int breakpoints = 0;
    std::vector<FakeHidReport> hid_reports;
    std::vector<FakeKbdReport> kbd_reports;
    std::vector<FakeVolume> volumes;
    std::vector<FakeVolume> leds; // ds4_set_led(r, g, b) as {left=r, right=g, speaker=b}
    std::vector<uint8_t> ctrl_xfer; // last control-transfer response payload
    int ctrl_xfer_calls = 0;
};

extern FakeHw hw;

// Fresh hardware + config defaults (as a vanilla build would choose them for a
// blank flash).
void fake_reset(bool opinionated = false);

inline void advance_us(uint64_t us) { hw.now_us += us; }
inline void advance_ms(uint64_t ms) { hw.now_us += ms * 1000; }
