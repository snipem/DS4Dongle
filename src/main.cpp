//
// Created by awalol on 2026/3/4.
// DS4Dongle fork: bridges a Bluetooth DualShock 4 to a wired-DS4 USB persona.
//

#include <cstdio>
#include <cstring>
#include "bsp/board_api.h"
#include "bt.h"
#include "button_functions.h"
#include "utils.h"
#include "ds4_proto.h"
#include "audio.h"
#include "usb.h"
#if ENABLE_DEBUG
#include "debug.h"
#endif
#include "wake.h"
#ifdef ENABLE_WAKE_HID
#include "ps_shortcut.h"
#endif
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#include "hardware/watchdog.h"
#include "pico/cyw43_arch.h"
#if ENABLE_SERIAL
#include "pico/stdio_usb.h"
#endif
#include "config.h"
#include "cmd.h"
#include "xinput.h"
#include "xinput_proto.h"
#if ENABLE_BATT_LED
#include "battery_led.h"
#endif

// Pico SDK speciifically for waiting on conditions
#include "pico/critical_section.h"

bool spk_active = false;

// Cached USB input report 0x01 payload (63 bytes). Starts neutral: centered
// sticks, hat released (0x08).
uint8_t interrupt_in_data[63] = {
    0x80, 0x80, 0x80, 0x80, // LX LY RX RY
    0x08, 0x00, 0x00,       // hat/face, misc, PS/TP + counter
    0x00, 0x00,             // L2 R2
};

critical_section_t report_cs;
volatile bool report_dirty = false;

// Xbox 360 persona: the same state cache, translated to an XInput report.
// Sent whenever the IN endpoint is idle and (at 1 kHz) only when a fresh BT
// report arrived, so the host always reads the newest state within one poll.
static void __not_in_flash_func(xinput_loop)() {
    if (!xinput_ready()) return;
    uint8_t state[63];
    if (get_config().polling_rate_mode != 2) {
        memcpy(state, interrupt_in_data, sizeof(state));
        xinput_send_state(state);
        return;
    }
    critical_section_enter_blocking(&report_cs);
    const bool fresh = report_dirty;
    if (fresh) {
        memcpy(state, interrupt_in_data, sizeof(state));
        report_dirty = false;
    }
    critical_section_exit(&report_cs);
    if (fresh && !xinput_send_state(state)) {
        critical_section_enter_blocking(&report_cs);
        report_dirty = true;
        critical_section_exit(&report_cs);
    }
}

void __not_in_flash_func(interrupt_loop)() {
    if (usb_xbox_mode()) {
        xinput_loop();
        return;
    }
    if (!tud_hid_ready()) return;

    // TODO: Refactor for better code reuse
    if (get_config().polling_rate_mode != 2) {
        if (!tud_hid_report(0x01, interrupt_in_data, 63)) {
            printf("[USBHID] tud_hid_report error\n");
        }
        return;
    }

    bool should_send = false;
    // Local buffer to hold the report data while we prepare it to send.
    uint8_t safe_report[63];


    critical_section_enter_blocking(&report_cs);
    if (report_dirty) {
        memcpy(safe_report, interrupt_in_data, 63);
        report_dirty = false;
        should_send = true;
    }
    critical_section_exit(&report_cs);

    // Only send to TinyUSB if we actually grabbed fresh data
    if (should_send) {
        if (!tud_hid_report(0x01, safe_report, 63)) {
            printf("[USBHID] tud_hid_report error\n");

            // If the report failed to queue, restore the dirty flag
            // so we try again on the next loop iteration.
            critical_section_enter_blocking(&report_cs);
            report_dirty = true;
            critical_section_exit(&report_cs);
        }
    }
}

// DS4 BT input report 0x11: a1 11 c0 00 | 63+ byte payload that matches the
// USB report 0x01 payload byte-for-byte (sticks, buttons, IMU, battery,
// trackpad), so bridging is a plain copy from data+4.
void __not_in_flash_func(on_bt_data)(CHANNEL_TYPE channel, uint8_t *data, uint16_t len) {
    // Log unfamiliar interrupt reports (rate-limited): 0x11 is the normal
    // input; 0x12..0x19 are state + headset-mic audio in increasing sizes
    // (the controller picks the size; handled below).
    if (channel == INTERRUPT && len >= 2 && (data[1] < 0x11 || data[1] > 0x19)) {
        static uint32_t last_log_ms = 0;
        const uint32_t now = to_ms_since_boot(get_absolute_time());
        if (now - last_log_ms >= 1000) {
            last_log_ms = now;
            printf("[BT] input report 0x%02X len=%u:", data[1], len);
            for (int i = 0; i < 16 && i < len; i++) printf(" %02x", data[i]);
            printf("\n");
        }
    }
    // Mic audio rides in reports 0x12..0x19 after a state block that is
    // layout-identical to 0x11's.
    if (channel == INTERRUPT && len >= 4 + 63 && data[1] >= 0x12 && data[1] <= 0x19) {
        audio_mic_bt_data(data, len);
    }
    // The basic 0x01 report (before the 0x05 read switches the controller to
    // 0x11) shares the state layout at offset 2: only Cross is needed from it,
    // for the persona choice at connect.
    if (channel == INTERRUPT && len >= 2 + 7 && data[1] == 0x01) {
        usb_note_controller_input(xinput::cross_held(data + 2));
    }
    if (channel == INTERRUPT && len >= 4 + 63 && data[1] >= 0x11 && data[1] <= 0x19) {
        // During duplex audio some report variants were seen with a state
        // block that is NOT 0x11-layout (hid-playstation rejected the
        // forwarded reports with num_touch_reports=213). Only forward states
        // that pass a touch-count sanity check; audio parsing above is
        // unaffected. num_touch_reports is at payload offset 32.
        if (!ds4::state_forwardable(data[1], data + 4)) {
            return;
        }
        set_headset(ds4::headset_plugged(data + 4));
        usb_note_controller_input(xinput::cross_held(data + 4));

        // Wake-on-PS must observe every BT input report regardless of polling
        // mode (see wake.cpp).
        wake_on_bt_input(data + 4, len - 4);
        #ifdef ENABLE_WAKE_HID
        // The Xbox persona's Guide button opens the Game Bar natively.
        if (!usb_xbox_mode()) ps_shortcut_tick(data + 4, len - 4);
        #endif

        if (get_config().polling_rate_mode != 2) {
            memcpy(interrupt_in_data, data + 4, 63);
#if ENABLE_BATT_LED
            battery_led_note_report();
#endif
            return;
        }

        critical_section_enter_blocking(&report_cs);
        memcpy(interrupt_in_data, data + 4, 63);
        report_dirty = true;
        critical_section_exit(&report_cs);
#if ENABLE_BATT_LED
        battery_led_note_report();
#endif
    }
}

// Invoked when received GET_REPORT control request
// Application must fill buffer report's content and return its length.
// Return zero will cause the stack to STALL request
uint16_t tud_hid_get_report_cb(uint8_t itf, uint8_t report_id, hid_report_type_t report_type, uint8_t *buffer,
                               uint16_t reqlen) {
#ifdef ENABLE_WAKE_HID
    if (itf == usb_kbd_hid_instance()) {
        if (reqlen >= 8) {
            memset(buffer, 0, 8);
            return 8;
        }
        return 0;
    }
#endif
    (void) itf;
    (void) report_type;

    if (is_pico_cmd(report_id)) {
        return pico_cmd_get(report_id, buffer, reqlen);
    }

    // Auth (0xF0-0xF3): we can't proxy PS4 license auth; stall.
    if (report_id >= 0xF0 && report_id <= 0xF3) {
        return 0;
    }

    // 0x12 / 0x81: controller MAC (+ paired host MAC for 0x12). Synthesized
    // from the BT layer instead of a controller round-trip.
    if (report_id == 0x12 && reqlen >= 15) {
        uint8_t mac[6], host[6];
        bt_get_controller_mac(mac);
        bt_get_local_mac(host);
        ds4::feature_12(mac, host, buffer);
        return 15;
    }
    if (report_id == 0x81 && reqlen >= 6) {
        uint8_t mac[6];
        bt_get_controller_mac(mac);
        ds4::feature_81(mac, buffer);
        return 6;
    }

    // Calibration: host asks for USB report 0x02; the data lives in BT report
    // 0x05 (already fetched at connect; re-request if the cache is cold).
    if (report_id == 0x02) {
        std::vector<uint8_t> calib = get_feature_data(0x05, 41);
        // Cached vector: [0x05][36 bytes calibration][CRC-32]
        if (calib.size() < 1 + ds4::CALIB_LEN || reqlen < ds4::CALIB_LEN) {
            return 0;
        }
        ds4::calib_bt_to_usb(calib.data() + 1, buffer);
        return ds4::CALIB_LEN;
    }

    // Everything else: forward to the controller under the same report id.
    // BT feature responses carry a trailing CRC-32 that USB must not see.
    // BT feature responses carry a trailing CRC-32 that USB must not see, and
    // 0xA3 needs padding to its USB length (see ds4::feature_bt_to_usb).
    const std::vector<uint8_t> feature_data = get_feature_data(report_id, reqlen);
    return ds4::feature_bt_to_usb(report_id, feature_data.data(), feature_data.size(), buffer, reqlen);
}

bool tud_audio_set_itf_cb(uint8_t rhport, tusb_control_request_t const *p_request) {
    (void) rhport;
    uint8_t const itf = tu_u16_low(p_request->wIndex); // wInterface
    uint8_t const alt = tu_u16_low(p_request->wValue); // bAlternateSetting

    if (itf == 1) {
        printf("[AUDIO] Set interface Speaker to alternate setting %d\n", alt);
        spk_active = alt;
    }
    if (itf == 2) { // ITF_NUM_AUDIO_STREAMING_IN (microphone)
        printf("[AUDIO] Set interface Microphone to alternate setting %d\n", alt);
        set_mic_active(alt);
    }

    return true;
}

// Invoked when received SET_REPORT control request or
// received data on OUT endpoint ( Report ID = 0, Type = 0 )
void tud_hid_set_report_cb(uint8_t itf, uint8_t report_id, hid_report_type_t report_type, uint8_t const *buffer,
                           uint16_t bufsize) {
#ifdef ENABLE_WAKE_HID
    if (itf == usb_kbd_hid_instance()) {
        // Drop keyboard SET_REPORT (host LED state).
        return;
    }
#endif
    (void) itf;
    (void) report_type;

    if (is_pico_cmd(report_id)) {
        // Copy before anything can printf: `buffer` is TinyUSB's shared control
        // buffer, and in ENABLE_SERIAL builds printf re-enters tud_task() while
        // the host has the serial port open. The host's next request (e.g. the
        // GET_REPORT that reads back a config write) is then processed mid-
        // callback and its reply overwrites `buffer`, corrupting the command.
        uint8_t cmd[CFG_TUD_HID_EP_BUFSIZE];
        const uint16_t len = bufsize < sizeof(cmd) ? bufsize : sizeof(cmd);
        memcpy(cmd, buffer, len);
#if ENABLE_VERBOSE
        printf("[HID] Receive 0xf6 setting config, funcid:0x%02X\n", cmd[0]);
#endif
        pico_cmd_set(report_id, cmd, len);
        return;
    }

    // INTERRUPT OUT: USB output report 0x05 (rumble/LED/flash) maps 1:1 onto
    // BT report 0x11 bytes 3.. -- forward the payload as-is.
    if (report_id == 0 && bufsize >= 2 && buffer[0] == 0x05) {
        uint8_t payload[ds4::OUT_PAYLOAD_LEN];
        ds4::usb_output_to_payload(buffer + 1, bufsize - 1, get_config().lock_volume, payload);
        ds4_output(payload, sizeof(payload));
    }
    // SET_REPORT path (report id in the request, buffer = payload only).
    if (report_id == 0x05) {
        uint8_t payload[ds4::OUT_PAYLOAD_LEN];
        ds4::usb_output_to_payload(buffer, bufsize, get_config().lock_volume, payload);
        ds4_output(payload, sizeof(payload));
    }
}

int main() {
#if SYS_CLOCK_KHZ != 150000
    vreg_set_voltage(VREG_VOLTAGE_1_20);
    sleep_ms(1000);
    set_sys_clock_khz(SYS_CLOCK_KHZ, true);
#endif

    board_init();
    tusb_rhport_init_t dev_init = {
        .role = TUSB_ROLE_DEVICE,
        .speed = TUSB_SPEED_FULL
    };
    tusb_init(BOARD_TUD_RHPORT, &dev_init);
#if !ENABLE_SERIAL
    sleep_ms(150);
    usb_bus_disconnect();
#endif
    board_init_after_tusb();
#if ENABLE_SERIAL
    stdio_usb_init();
#endif

    if (cyw43_arch_init()) {
        printf("Failed to initialize CYW43\n");
        return 1;
    }
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, false);

#if ENABLE_BATT_LED
    battery_led_init();
#endif

#if !ENABLE_SERIAL
    if (watchdog_caused_reboot()) {
        printf("Rebooted by Watchdog!\n");
        // 当崩溃重启以后，闪三下灯
        for (int i = 0; i < 6; i++) {
            if (i % 2 == 0) {
                cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, true);
            } else {
                cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, false);
            }
            sleep_ms(500);
        }
    } else {
        printf("Clean boot\n");
    }
#endif

    // Initialize the critical section for the report buffer
    critical_section_init(&report_cs);
    wake_init();

    config_load();

    bt_init();
    bt_register_data_callback(on_bt_data);

    audio_init();

#if !ENABLE_SERIAL
    watchdog_enable(1000, true);
#endif

    while (1) {
#if !ENABLE_SERIAL
        watchdog_update();
#endif
        cyw43_arch_poll();
        tud_task();
        wake_task();
        audio_loop();
        usb_audio_exposure_task();
#if ENABLE_DEBUG
        debug_log_core1_stack_usage();
#endif
        interrupt_loop();
#if ENABLE_BATT_LED
        battery_led_tick();
#endif
        button_check();
        bt_inquiring_led();
    }
}
