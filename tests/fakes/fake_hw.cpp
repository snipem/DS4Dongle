// Implementations of the faked SDK / TinyUSB / sibling-module calls. Each one
// reads its answer from, or records into, the global `hw`.

#include "fake_hw.h"

#include <cstring>

#include "audio.h"
#include "bt.h"
#include "config.h"
#include "device/dcd.h"
#include "tusb.h"

FakeHw hw;

void fake_reset(bool opinionated) {
    hw = FakeHw{};
    // A blank flash reads 0xFF everywhere; let the real sanitizer pick the
    // defaults, exactly as config_load() does on the device.
    Config c;
    std::memset(&c, 0xFF, sizeof(c));
    config_sanitize(c, opinionated);
    hw.config = c.body;
}

// --- TinyUSB device API ------------------------------------------------------
bool tud_suspended(void) { return hw.suspended; }
bool tud_mounted(void) { return hw.mounted; }
bool tud_connected(void) { return hw.connected; }

bool tud_connect(void) {
    hw.connect_calls++;
    hw.connected = true;
    return true;
}

bool tud_disconnect(void) {
    hw.disconnect_calls++;
    hw.connected = false;
    return true;
}

// Like TinyUSB: only succeeds while suspended AND the host enabled remote wakeup.
bool tud_remote_wakeup(void) {
    hw.remote_wakeup_calls++;
    return hw.suspended && hw.remote_wakeup_enabled;
}

void dcd_remote_wakeup(uint8_t) { hw.dcd_remote_wakeup_calls++; }

bool tud_hid_n_ready(uint8_t) { return hw.hid_ready; }

bool tud_hid_n_report(uint8_t instance, uint8_t report_id, void const *report, uint16_t len) {
    if (!hw.hid_ready) return false;
    const auto *p = static_cast<const uint8_t *>(report);
    hw.hid_reports.push_back({instance, report_id, std::vector<uint8_t>(p, p + len)});
    return true;
}

bool tud_hid_n_keyboard_report(uint8_t instance, uint8_t, uint8_t modifier, const uint8_t keycode[6]) {
    if (!hw.hid_ready) return false;
    hw.kbd_reports.push_back({instance, modifier, keycode ? keycode[0] : static_cast<uint8_t>(0)});
    return true;
}

bool tud_audio_buffer_and_schedule_control_xfer(uint8_t, tusb_control_request_t const *, void *data,
                                                uint16_t len) {
    hw.ctrl_xfer_calls++;
    const auto *p = static_cast<const uint8_t *>(data);
    hw.ctrl_xfer.assign(p, p + len);
    return true;
}

// --- sibling firmware modules that are not under test ------------------------
Config_body &get_config() { return hw.config; }

void bt_power_off_controller() { hw.power_off_calls++; }

void ds4_set_led(uint8_t r, uint8_t g, uint8_t b) {
    hw.leds.push_back({r, g, b});
}

void ds4_set_volume(uint8_t left, uint8_t right, uint8_t speaker) {
    hw.volumes.push_back({left, right, speaker});
}

bool audio_headset_plugged() { return hw.headset; }

void audio_usb_itf_reset() { hw.itf_reset_calls++; }
