// USB audio control + jack-follow exposure (src/usb.cpp) against fake TinyUSB.
//
// usb.cpp is included directly so its file-static state can be reset between
// cases. If you add a static to usb.cpp, reset it in usb_test_reset() below.

#include "../src/usb.cpp"

#include <vector>

#include "testlib.h"

extern "C" void tud_mount_cb(void); // wake.cpp

namespace {

constexpr uint8_t SPK = UAC1_ENTITY_SPK_FEATURE_UNIT;
constexpr uint8_t MIC = UAC1_ENTITY_MIC_FEATURE_UNIT;

void usb_test_reset() {
    fake_reset();
    mute[0] = mute[1] = 0;
    volume[0] = volume[1] = 0.0f;
    spk_volume_synced = false;
    audio_exposed = true;
    jack_change_ms = 0;
    reconnect_at_ms = 0;
}

tusb_control_request_t req(uint8_t bRequest, uint8_t ctrl, uint8_t entity, uint16_t wLength) {
    return tusb_control_request_t{
        static_cast<uint8_t>(bRequest & 0x80 ? 0xA1 : 0x21), bRequest,
        static_cast<uint16_t>(ctrl << 8), static_cast<uint16_t>(entity << 8), wLength};
}

bool set_volume(uint8_t entity, int16_t v_256th_db) {
    uint8_t buf[2] = {static_cast<uint8_t>(v_256th_db & 0xFF), static_cast<uint8_t>((v_256th_db >> 8) & 0xFF)};
    const auto r = req(AUDIO10_CS_REQ_SET_CUR, AUDIO10_FU_CTRL_VOLUME, entity, 2);
    return tud_audio_set_req_entity_cb(0, &r, buf);
}

bool set_mute(uint8_t entity, bool on) {
    uint8_t buf[1] = {static_cast<uint8_t>(on)};
    const auto r = req(AUDIO10_CS_REQ_SET_CUR, AUDIO10_FU_CTRL_MUTE, entity, 1);
    return tud_audio_set_req_entity_cb(0, &r, buf);
}

// GET_xxx on the volume control; returns the 2-byte response as 1/256 dB.
int16_t get_volume(uint8_t entity, uint8_t bRequest = AUDIO10_CS_REQ_GET_CUR) {
    const auto r = req(bRequest, AUDIO10_FU_CTRL_VOLUME, entity, 2);
    hw.ctrl_xfer.clear();
    if (!tud_audio_get_req_entity_cb(0, &r)) {
        t::fail(__FILE__, __LINE__, "GET request accepted", "");
        throw t::Abort{};
    }
    if (hw.ctrl_xfer.size() != 2) {
        t::fail(__FILE__, __LINE__, "2-byte volume response", t::show(hw.ctrl_xfer.size()));
        throw t::Abort{};
    }
    return static_cast<int16_t>(hw.ctrl_xfer[0] | (hw.ctrl_xfer[1] << 8));
}

constexpr int16_t dB(double db) { return static_cast<int16_t>(db * 256); }

uint8_t last_level() {
    if (hw.volumes.empty()) {
        t::fail(__FILE__, __LINE__, "a volume was pushed to the controller", "");
        throw t::Abort{};
    }
    const FakeVolume v = hw.volumes.back();
    CHECK_EQ(v.left, v.speaker);
    CHECK_EQ(v.right, v.speaker);
    return v.speaker;
}

void run_ms(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i++) {
        advance_ms(1);
        usb_audio_exposure_task();
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Volume control: what the host's mixer sees
// ---------------------------------------------------------------------------

TEST_CASE("usb volume: GET_CUR returns exactly the last SET_CUR (32fa88b, Linux 'sticky mixer')") {
    // sound/usb/mixer.c check_sticky_volume_control writes and reads back; on a
    // mismatch the kernel drops the hardware volume control for good.
    usb_test_reset();
    for (int16_t v : {dB(-73), dB(-40), static_cast<int16_t>(-5000), dB(-1), dB(-20.5)}) {
        REQUIRE(set_volume(SPK, v));
        CHECK_EQ(get_volume(SPK), v);
    }
    hw.config.speaker_volume = 0; // a config change must not alter the readback
    CHECK_EQ(get_volume(SPK), dB(-20.5));
}

TEST_CASE("usb volume: before the first SET, GET_CUR seeds from config inside the advertised range") {
    usb_test_reset();
    hw.config.speaker_volume = 100;
    CHECK_EQ(get_volume(SPK), dB(-1));

    usb_test_reset();
    hw.config.speaker_volume = 0;
    CHECK_EQ(get_volume(SPK), dB(-73));

    usb_test_reset();
    hw.config.speaker_volume = 127; // > 100 clamps to full
    CHECK_EQ(get_volume(SPK), dB(-1));
}

TEST_CASE("usb volume: a fresh enumeration re-seeds from config (tud_mount_cb)") {
    usb_test_reset();
    set_volume(SPK, dB(-60));
    tud_mount_cb();
    CHECK_EQ(get_volume(SPK), dB(-1));
}

TEST_CASE("usb volume: advertised ranges are byte-identical to a real DS4 v2 (c1cea4f)") {
    usb_test_reset();
    CHECK_EQ(get_volume(SPK, AUDIO10_CS_REQ_GET_MIN), dB(-73));
    CHECK_EQ(get_volume(SPK, AUDIO10_CS_REQ_GET_MAX), dB(-1));
    CHECK_EQ(get_volume(SPK, AUDIO10_CS_REQ_GET_RES), dB(1));
    CHECK_EQ(get_volume(MIC, AUDIO10_CS_REQ_GET_MIN), dB(-23.25));
    CHECK_EQ(get_volume(MIC, AUDIO10_CS_REQ_GET_MAX), dB(24));
    CHECK_EQ(get_volume(MIC, AUDIO10_CS_REQ_GET_RES), dB(0.75));
}

TEST_CASE("usb volume: mic GET_CUR is inside the advertised mic range before any SET (c9871ce)") {
    usb_test_reset();
    const int16_t v = get_volume(MIC);
    CHECK_GE(v, dB(-23.25));
    CHECK_LE(v, dB(24));
}

TEST_CASE("usb volume: advertised -73..-1 dB maps linearly onto DS4 bytes 20..80 (2b6f5ea measured sweep)") {
    usb_test_reset();
    set_volume(SPK, dB(-1));
    CHECK_EQ(last_level(), 80);  // amp saturates at 80: never above
    set_volume(SPK, dB(-73));
    CHECK_EQ(last_level(), 20);  // -60 dB on the amp
    set_volume(SPK, dB(-37));
    CHECK_EQ(last_level(), 50);
}

TEST_CASE("usb volume: the slider is monotonic and clamped over its whole travel") {
    usb_test_reset();
    int prev = -1;
    for (int v = dB(-100); v <= dB(10); v += 64) {
        set_volume(SPK, static_cast<int16_t>(v));
        const int level = last_level();
        CHECK_GE(level, prev);
        CHECK_GE(level, 20);
        CHECK_LE(level, 80);
        prev = level;
    }
}

TEST_CASE("usb volume: mute pushes 0, unmute restores the level") {
    usb_test_reset();
    set_volume(SPK, dB(-37));
    REQUIRE(set_mute(SPK, true));
    CHECK_EQ(last_level(), 0);
    REQUIRE(set_mute(SPK, false));
    CHECK_EQ(last_level(), 50);
}

TEST_CASE("usb volume: lock_volume -> host volume never reaches the controller") {
    usb_test_reset();
    hw.config.lock_volume = 1;
    set_volume(SPK, dB(-50));
    set_mute(SPK, true);
    CHECK_EQ(hw.volumes.size(), 0u);
    CHECK_EQ(get_volume(SPK), dB(-50)); // but the readback still echoes it
}

TEST_CASE("usb volume: mic volume changes do not push a speaker volume") {
    usb_test_reset();
    set_volume(MIC, dB(10));
    CHECK_EQ(hw.volumes.size(), 0u);
    CHECK_EQ(get_volume(MIC), dB(10));
}

TEST_CASE("usb volume: unknown entity / control is refused") {
    usb_test_reset();
    auto r = req(AUDIO10_CS_REQ_GET_CUR, AUDIO10_FU_CTRL_VOLUME, 0x09, 2);
    CHECK(!tud_audio_get_req_entity_cb(0, &r));
    r = req(AUDIO10_CS_REQ_GET_CUR, 0x07, SPK, 2);
    CHECK(!tud_audio_get_req_entity_cb(0, &r));
    uint8_t buf[2]{};
    r = req(AUDIO10_CS_REQ_SET_CUR, AUDIO10_FU_CTRL_VOLUME, SPK, 1); // wrong wLength
    CHECK(!tud_audio_set_req_entity_cb(0, &r, buf));
}

// ---------------------------------------------------------------------------
// Jack-follow: the USB audio function only exists while a headset is plugged
// ---------------------------------------------------------------------------

TEST_CASE("jack follow: plug -> 300 ms debounce -> bus down 150 ms -> re-enumerate with audio (99a3da6)") {
    usb_test_reset();
    hw.headset = false;
    usb_audio_latch_exposure();
    CHECK(!usb_audio_exposed());

    set_volume(SPK, dB(-60));
    hw.headset = true;
    usb_audio_exposure_task();
    run_ms(299);
    CHECK_EQ(hw.disconnect_calls, 0);
    run_ms(1);
    CHECK_EQ(hw.disconnect_calls, 1);
    CHECK_EQ(hw.itf_reset_calls, 1); // forget the old alt settings (mic would keep streaming)
    CHECK(!usb_audio_exposed());     // the latch only changes at reconnect

    run_ms(149);
    CHECK_EQ(hw.connect_calls, 0);
    run_ms(1);
    CHECK_EQ(hw.connect_calls, 1);
    CHECK(usb_audio_exposed());
    CHECK_EQ(get_volume(SPK), dB(-1)); // fresh enumeration: volume re-seeded
}

TEST_CASE("jack follow: unplug hides the audio function again") {
    usb_test_reset();
    hw.headset = true;
    usb_audio_latch_exposure();
    CHECK(usb_audio_exposed());
    hw.headset = false;
    run_ms(500);
    CHECK_EQ(hw.disconnect_calls, 1);
    CHECK_EQ(hw.connect_calls, 1);
    CHECK(!usb_audio_exposed());
}

TEST_CASE("jack follow: contact chatter shorter than the debounce does not re-enumerate") {
    usb_test_reset();
    hw.headset = false;
    usb_audio_latch_exposure();
    for (int i = 0; i < 10; i++) {
        hw.headset = true;
        run_ms(200);
        hw.headset = false;
        run_ms(50);
    }
    CHECK_EQ(hw.disconnect_calls, 0);
}

TEST_CASE("jack follow: never re-enumerates a suspended bus (it would wake the host)") {
    usb_test_reset();
    hw.headset = false;
    usb_audio_latch_exposure();
    hw.suspended = true;
    hw.headset = true;
    run_ms(2000);
    CHECK_EQ(hw.disconnect_calls, 0);
}

TEST_CASE("jack follow: off -> audio always exposed, jack ignored") {
    usb_test_reset();
    hw.config.audio_follow_jack = 0;
    hw.headset = false;
    usb_audio_latch_exposure();
    CHECK(usb_audio_exposed());
    hw.headset = true;
    run_ms(1000);
    hw.headset = false;
    run_ms(1000);
    CHECK_EQ(hw.disconnect_calls, 0);
}

TEST_CASE("jack follow: speaker pinned to built-in -> audio exposed without a headset") {
    usb_test_reset();
    hw.config.speaker_select = 1;
    hw.headset = false;
    usb_audio_latch_exposure();
    CHECK(usb_audio_exposed());
}
