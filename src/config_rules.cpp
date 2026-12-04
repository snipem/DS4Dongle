//
// Config validation / defaults. Pure C++ (no flash access) so the host unit
// tests can exercise it: see tests/test_config.cpp.
//

#include "config.h"

#include <cmath>
#include <cstdio>
#include <cstring>

void config_sanitize(Config &config, bool opinionated) {
    // valid config and set default value
    if (config.magic != CONFIG_MAGIC) {
        config.magic = CONFIG_MAGIC;
        printf("[Config] Config Magic Header is invalid\n");
    }
    if (config.size != sizeof(Config_body)) {
        config.size = sizeof(Config_body);
        printf("[Config] Config Body size is invalid\n");
    }
    auto body = &config.body;
    if (body->config_version != CONFIG_VERSION) {
        memset(body, 0xFF, sizeof(Config_body));
        body->config_version = CONFIG_VERSION;
        printf("[Config] Warning: Config may breaking change. Reset to default\n");
    }
    if (std::isnan(body->haptics_gain) || body->haptics_gain < 1.0f || body->haptics_gain > 2.0f) {
        body->haptics_gain = 1.0f;
        printf("[Config] Haptics Gain value is invalid\n");
    }
    if (body->speaker_volume < 0 || body->speaker_volume > 127) {
        body->speaker_volume = 100;
        printf("[Config] Speaker Volume is invalid\n");
    }
    if (body->headset_volume < 0 || body->headset_volume > 127) {
        body->headset_volume = 100;
        printf("[Config] Headset Volume is invalid\n");
    }
    if (body->speaker_gain < 0 || body->speaker_gain > 7) {
        body->speaker_gain = 2;
        printf("[Config] speaker_gain is invalid\n");
    }
    if (body->inactive_time < 0 || body->inactive_time > 60) {
        body->inactive_time = 30;
        printf("[Config] Inactive time is invalid\n");
    }
    if (body->disable_pico_led > 1) {
        body->disable_pico_led = 0;
        printf("[Config] disable_pico_led is invalid\n");
    }
    if (body->polling_rate_mode > 2) {
        // Vanilla defaults to stock 250 Hz: a real DS4 v2's HID endpoints
        // advertise bInterval 5, so faster modes make the dongle
        // distinguishable over USB. Higher rates stay available as an explicit
        // opt-in. The opinionated build defaults to real-time (1 kHz).
        body->polling_rate_mode = opinionated ? 2 : 0;
        printf("[Config] polling_rate_mode is invalid\n");
    }
    if (body->audio_buffer_length < 16 || body->audio_buffer_length > 128) {
        body->audio_buffer_length = 64;
        printf("[Config] haptics_buffer_length is invalid\n");
    }
    if (body->controller_mode > 2) {
        body->controller_mode = 2;
        printf("[Config] controller_mode is invalid\n");
    }
    if (body->enable_usb_sn > 1) {
        body->enable_usb_sn = 0;
        printf("[Config] Warning: enable_usb_sn is invalid\n");
    }
    if (body->ps_shortcut_enabled > 1) {
        body->ps_shortcut_enabled = 0;
        printf("[Config] ps_shortcut_enabled is invalid\n");
    }
    if (body->mic_select > 3) {
        body->mic_select = 0;
        printf("[Config] mic_select is invalid\n");
    }
    if (body->speaker_select > 3) {
        body->speaker_select = 0;
        printf("[Config] speaker_select is invalid\n");
    }
    if (body->enable_wake > 1) {
        // Default for a fresh/invalid config. enable_wake lets the controller
        // wake a suspended host (wake.cpp): the controller reconnecting (PS
        // press after the dongle powered it off) or any button change triggers
        // a USB remote wakeup followed by F15 keystrokes on the extra boot
        // keyboard interface. It also keeps the dongle on the bus when the
        // controller disconnects (bt.cpp). Off in vanilla because the keyboard
        // interface, the REMOTE_WAKEUP bit and the USB 2.1 BOS descriptor make
        // the dongle distinguishable from a real DS4 v2; on in opinionated.
        body->enable_wake = opinionated ? 1 : 0;
        printf("[Config] enable_wake is invalid\n");
    }
    if (body->trigger_reduce > 10) {
        body->trigger_reduce = 0;
        printf("[Config] trigger_reduce is invalid\n");
    }
    if (body->lock_volume > 1) {
        body->lock_volume = 0;
        printf("[Config] lock_volume is invalid\n");
    }
    // Default on (a config written by an older firmware reads 0xFF here and so
    // lands on the default): hide the USB audio device until a headset is in the
    // controller's jack, so the host auto-switches to it on plug like a real
    // headset. Costs a USB re-enumeration on every jack change (the host briefly
    // re-detects the controller); set to 0 to keep the audio device always on.
    if (body->audio_follow_jack > 1) {
        body->audio_follow_jack = 1;
        printf("[Config] audio_follow_jack is invalid\n");
    }
}
