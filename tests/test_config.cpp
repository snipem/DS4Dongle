// Config defaults and validation (src/config_rules.cpp).
//
// The defaults decide what every freshly flashed dongle does, and several are
// load-bearing for USB indistinguishability from a real DS4 v2 (vanilla build).

#include <cmath>
#include <cstddef>
#include <cstring>
#include <functional>
#include <limits>

#include "config.h"
#include "testlib.h"

namespace {

Config blank_flash() {
    Config c;
    std::memset(&c, 0xFF, sizeof(c)); // erased flash
    return c;
}

Config sanitized(Config c, bool opinionated = false) {
    config_sanitize(c, opinionated);
    return c;
}

// Every field valid and deliberately NOT the default.
Config non_default_valid() {
    Config c = sanitized(blank_flash());
    Config_body &b = c.body;
    b.haptics_gain = 1.5f;
    b.speaker_volume = 42;
    b.headset_volume = 43;
    b.speaker_gain = 5;
    b.inactive_time = 10;
    b.disable_pico_led = 1;
    b.polling_rate_mode = 1;
    b.audio_buffer_length = 100;
    b.controller_mode = 1;
    b.enable_usb_sn = 1;
    b.ps_shortcut_enabled = 1;
    b.mic_select = 3;
    b.speaker_select = 2;
    b.enable_wake = 1;
    b.trigger_reduce = 7;
    b.lock_volume = 1;
    b.audio_follow_jack = 0;
    return c;
}

} // namespace

TEST_CASE("config: layout fits the flash page and the 63-byte config report") {
    CHECK_EQ(sizeof(Config_body), 21u); // tools/config_tool.py BODY_SIZE (see test_config_layout.py)
    CHECK_LE(sizeof(Config), 256u);     // FLASH_PAGE_SIZE: config_save() programs exactly one page
    CHECK_LE(sizeof(Config_body), 63u); // 0xF7 GET_REPORT is declared with 63 data bytes
}

TEST_CASE("config: blank flash -> vanilla defaults (stock 250 Hz, no wake: byte-identical to a DS4 v2)") {
    const Config c = sanitized(blank_flash(), false);
    const Config_body &b = c.body;
    CHECK_EQ(c.magic, CONFIG_MAGIC);
    CHECK_EQ(c.size, sizeof(Config_body));
    CHECK_EQ(b.config_version, CONFIG_VERSION);
    CHECK_EQ(b.polling_rate_mode, 0);   // c9871ce: bInterval 5 like a real v2
    CHECK_EQ(b.enable_wake, 0);         // a347c35: wake interface makes the dongle distinguishable
    CHECK_EQ(b.audio_follow_jack, 1);   // 99a3da6: default on
    CHECK_EQ(b.speaker_volume, 100);
    CHECK_EQ(b.haptics_gain, 1.0f);
    CHECK_EQ(b.inactive_time, 30);
    CHECK_EQ(b.disable_pico_led, 0);
    CHECK_EQ(b.ps_shortcut_enabled, 0);
    CHECK_EQ(b.mic_select, 0);
    CHECK_EQ(b.speaker_select, 0);
    CHECK_EQ(b.lock_volume, 0);
}

TEST_CASE("config: blank flash -> opinionated defaults (1 kHz + wake-on-PS)") {
    const Config_body b = sanitized(blank_flash(), true).body;
    CHECK_EQ(b.polling_rate_mode, 2);
    CHECK_EQ(b.enable_wake, 1);
    CHECK_EQ(b.audio_follow_jack, 1);
}

TEST_CASE("config: a valid config is left untouched") {
    const Config before = non_default_valid();
    const Config after = sanitized(before);
    CHECK(std::memcmp(&before, &after, sizeof(Config)) == 0);
}

TEST_CASE("config: a different config_version resets the whole body (a76a346 bumped it to apply new defaults)") {
    Config c = non_default_valid();
    c.body.config_version = CONFIG_VERSION - 1;
    const Config_body b = sanitized(c).body;
    CHECK_EQ(b.config_version, CONFIG_VERSION);
    CHECK_EQ(b.polling_rate_mode, 0);
    CHECK_EQ(b.speaker_volume, 100);
    CHECK_EQ(b.enable_wake, 0);
    CHECK_EQ(b.audio_follow_jack, 1);
}

TEST_CASE("config: a field added later reads 0xFF from an older config and lands on its default") {
    Config c = non_default_valid();
    c.body.audio_follow_jack = 0xFF;
    CHECK_EQ(sanitized(c).body.audio_follow_jack, 1);
    c.body.lock_volume = 0xFF;
    CHECK_EQ(sanitized(c).body.lock_volume, 0);
}

TEST_CASE("config: every out-of-range field falls back to its own default only") {
    struct Rule {
        const char *name;
        size_t off, len; // the field's bytes within Config_body
        std::function<void(Config_body &)> corrupt;
        std::function<bool(const Config_body &)> is_default;
    };
#define F(field) offsetof(Config_body, field), sizeof(Config_body::field)
    const Rule rules[] = {
        {"haptics_gain NaN", F(haptics_gain), [](Config_body &b) { b.haptics_gain = std::numeric_limits<float>::quiet_NaN(); },
         [](const Config_body &b) { return b.haptics_gain == 1.0f; }},
        {"haptics_gain 2.5", F(haptics_gain), [](Config_body &b) { b.haptics_gain = 2.5f; },
         [](const Config_body &b) { return b.haptics_gain == 1.0f; }},
        {"speaker_volume", F(speaker_volume), [](Config_body &b) { b.speaker_volume = 128; },
         [](const Config_body &b) { return b.speaker_volume == 100; }},
        {"headset_volume", F(headset_volume), [](Config_body &b) { b.headset_volume = 200; },
         [](const Config_body &b) { return b.headset_volume == 100; }},
        {"speaker_gain", F(speaker_gain), [](Config_body &b) { b.speaker_gain = 8; },
         [](const Config_body &b) { return b.speaker_gain == 2; }},
        {"inactive_time", F(inactive_time), [](Config_body &b) { b.inactive_time = 61; },
         [](const Config_body &b) { return b.inactive_time == 30; }},
        {"disable_pico_led", F(disable_pico_led), [](Config_body &b) { b.disable_pico_led = 2; },
         [](const Config_body &b) { return b.disable_pico_led == 0; }},
        {"polling_rate_mode", F(polling_rate_mode), [](Config_body &b) { b.polling_rate_mode = 3; },
         [](const Config_body &b) { return b.polling_rate_mode == 0; }},
        {"audio_buffer_length low", F(audio_buffer_length), [](Config_body &b) { b.audio_buffer_length = 15; },
         [](const Config_body &b) { return b.audio_buffer_length == 64; }},
        {"audio_buffer_length high", F(audio_buffer_length), [](Config_body &b) { b.audio_buffer_length = 129; },
         [](const Config_body &b) { return b.audio_buffer_length == 64; }},
        {"controller_mode", F(controller_mode), [](Config_body &b) { b.controller_mode = 3; },
         [](const Config_body &b) { return b.controller_mode == 2; }},
        {"enable_usb_sn", F(enable_usb_sn), [](Config_body &b) { b.enable_usb_sn = 2; },
         [](const Config_body &b) { return b.enable_usb_sn == 0; }},
        {"ps_shortcut_enabled", F(ps_shortcut_enabled), [](Config_body &b) { b.ps_shortcut_enabled = 2; },
         [](const Config_body &b) { return b.ps_shortcut_enabled == 0; }},
        {"mic_select", F(mic_select), [](Config_body &b) { b.mic_select = 4; },
         [](const Config_body &b) { return b.mic_select == 0; }},
        {"speaker_select", F(speaker_select), [](Config_body &b) { b.speaker_select = 4; },
         [](const Config_body &b) { return b.speaker_select == 0; }},
        {"enable_wake", F(enable_wake), [](Config_body &b) { b.enable_wake = 2; },
         [](const Config_body &b) { return b.enable_wake == 0; }},
        {"trigger_reduce", F(trigger_reduce), [](Config_body &b) { b.trigger_reduce = 11; },
         [](const Config_body &b) { return b.trigger_reduce == 0; }},
        {"lock_volume", F(lock_volume), [](Config_body &b) { b.lock_volume = 2; },
         [](const Config_body &b) { return b.lock_volume == 0; }},
        {"audio_follow_jack", F(audio_follow_jack), [](Config_body &b) { b.audio_follow_jack = 2; },
         [](const Config_body &b) { return b.audio_follow_jack == 1; }},
    };
#undef F

    for (const Rule &r : rules) {
        Config c = non_default_valid();
        r.corrupt(c.body);
        const Config fixed = sanitized(c);
        if (!r.is_default(fixed.body)) t::fail(__FILE__, __LINE__, r.name, "not reset to its default");

        // Nothing else may change: patch the field back to its original value
        // and the result must equal the original exactly.
        const Config original = non_default_valid();
        Config patched = fixed;
        std::memcpy(reinterpret_cast<uint8_t *>(&patched.body) + r.off,
                    reinterpret_cast<const uint8_t *>(&original.body) + r.off, r.len);
        if (std::memcmp(&patched, &original, sizeof(Config)) != 0) {
            t::fail(__FILE__, __LINE__, r.name, "sanitizing it changed another field");
        }
    }
}

TEST_CASE("config: magic and size are repaired") {
    Config c = non_default_valid();
    c.magic = 0;
    c.size = 3;
    const Config f = sanitized(c);
    CHECK_EQ(f.magic, CONFIG_MAGIC);
    CHECK_EQ(f.size, sizeof(Config_body));
    CHECK_EQ(f.body.speaker_volume, 42); // body itself kept
}
