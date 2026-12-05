// DS4 wire-protocol rules (src/ds4_proto.h, src/crc32.h).
//
// Each case pins down a byte-level rule that was reverse-engineered or broke on
// real hardware; the commit that found it is named so a failing test leads
// straight to the story.

#include <array>
#include <cstring>
#include <vector>

#include "crc32.h"
#include "ds4_proto.h"
#include "testlib.h"

namespace {

// Independent bitwise CRC-32 (zlib), to check the table/seed implementation.
uint32_t ref_crc32(const std::vector<uint8_t> &d) {
    uint32_t c = 0xFFFFFFFF;
    for (uint8_t b : d) {
        c ^= b;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320 & -(c & 1));
    }
    return ~c;
}

uint32_t le32(const uint8_t *p) {
    return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

int16_t le16(const uint8_t *p) {
    return static_cast<int16_t>(p[0] | (p[1] << 8));
}

void put16(uint8_t *p, int16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}

// A neutral 63-byte state payload: centred sticks, hat released.
std::array<uint8_t, 63> neutral_state() {
    std::array<uint8_t, 63> s{};
    s[0] = s[1] = s[2] = s[3] = 0x80;
    s[ds4::OFF_HAT_FACE] = 0x08;
    return s;
}

} // namespace

// ---------------------------------------------------------------------------
// CRC
// ---------------------------------------------------------------------------

TEST_CASE("crc: reference implementation sanity (zlib check value)") {
    const char *s = "123456789";
    CHECK_EQ(ref_crc32(std::vector<uint8_t>(s, s + 9)), 0xCBF43926u);
}

TEST_CASE("crc: seeds are the CRC of the HIDP header byte (0xA2 output, 0x53 set-feature)") {
    CHECK_EQ(DS4_CRC_SEED_OUTPUT, ref_crc32({0xA2}));
    CHECK_EQ(DS4_CRC_SEED_SET_FEATURE, ref_crc32({0x53}));
}

TEST_CASE("crc: output report checksum covers 0xA2 + the whole report, little-endian") {
    uint8_t payload[ds4::OUT_PAYLOAD_LEN];
    ds4::led_payload(0x12, 0x34, 0x56, payload);
    uint8_t pkt[ds4::BT_OUTPUT_LEN];
    ds4::bt_output_report(0x20, payload, sizeof(payload), pkt);
    fill_output_report_checksum(pkt, sizeof(pkt));

    std::vector<uint8_t> framed{0xA2};
    framed.insert(framed.end(), pkt, pkt + sizeof(pkt) - 4);
    CHECK_EQ(le32(pkt + sizeof(pkt) - 4), ref_crc32(framed));
}

TEST_CASE("crc: set-feature checksum covers 0x53 + report id + data") {
    uint8_t rep[1 + 8 + 4] = {0x08, 1, 2, 3, 4, 5, 6, 7, 8};
    fill_feature_report_checksum(rep, sizeof(rep));
    std::vector<uint8_t> framed{0x53};
    framed.insert(framed.end(), rep, rep + sizeof(rep) - 4);
    CHECK_EQ(le32(rep + sizeof(rep) - 4), ref_crc32(framed));
}

// ---------------------------------------------------------------------------
// Input reports
// ---------------------------------------------------------------------------

TEST_CASE("input: touch guard reads num_touch_reports at offset 32, not the timestamp at 33 (55e5548)") {
    auto s = neutral_state();
    // A perfectly valid mic-session report: 2 touch reports, timestamp 200.
    // The old guard read offset 33 and dropped ~100% of these -> frozen input.
    s[32] = 2;
    s[33] = 200;
    CHECK(ds4::state_forwardable(0x13, s.data()));
    CHECK(ds4::state_forwardable(0x16, s.data()));
}

TEST_CASE("input: malformed duplex state blocks are dropped (a191a54, hid-playstation 'num_touch_reports=213')") {
    auto s = neutral_state();
    s[32] = 213;
    CHECK(!ds4::state_forwardable(0x13, s.data()));
    s[32] = ds4::MAX_TOUCH_REPORTS;
    CHECK(ds4::state_forwardable(0x13, s.data()));
    s[32] = ds4::MAX_TOUCH_REPORTS + 1;
    CHECK(!ds4::state_forwardable(0x19, s.data()));
}

TEST_CASE("input: plain 0x11 state is always forwarded") {
    auto s = neutral_state();
    s[32] = 255;
    CHECK(ds4::state_forwardable(0x11, s.data()));
}

TEST_CASE("input: headphone bit is bit 5 of the battery/ext byte (offset 29)") {
    auto s = neutral_state();
    s[29] = 0x1B; // cable + level 11, no headphones
    CHECK(!ds4::headset_plugged(s.data()));
    s[29] = 0x2B; // headphones + level 11
    CHECK(ds4::headset_plugged(s.data()));
    s[29] = 0x60; // headphones + mic
    CHECK(ds4::headset_plugged(s.data()));
}

TEST_CASE("input: byte 6 counter bits are not buttons (activity + PS detection)") {
    auto s = neutral_state();
    ds4::ActivityRef ref;
    CHECK(ds4::input_activity(s.data(), ref)); // first report only captures the reference
    for (int counter = 0; counter < 64; counter++) {
        s[ds4::OFF_PS_TP_COUNTER] = static_cast<uint8_t>(counter << 2);
        CHECK(!ds4::input_activity(s.data(), ref));
        CHECK(!ds4::ps_pressed(s.data()));
    }
    s[ds4::OFF_PS_TP_COUNTER] = 0xFC | 0x01;
    CHECK(ds4::ps_pressed(s.data()));
    CHECK(ds4::input_activity(s.data(), ref));
}

TEST_CASE("input: any real input is activity") {
    const auto base = neutral_state();
    auto check = [&](size_t off, uint8_t v, bool expect) {
        ds4::ActivityRef ref;
        ds4::input_activity(base.data(), ref);
        auto s = base; s[off] = v;
        CHECK_EQ(ds4::input_activity(s.data(), ref), expect);
    };
    check(0, 0x80 + 13, true);                 // stick moved past the delta
    check(3, 0x80 - 13, true);
    check(0, 0x80 + 12, false);                // within resting noise
    check(ds4::OFF_HAT_FACE, 0x18, true);      // square
    check(ds4::OFF_HAT_FACE, 0x00, true);      // d-pad up
    check(ds4::OFF_BUTTONS, 0x02, true);       // R1
    check(ds4::OFF_PS_TP_COUNTER, 0x02, true); // touchpad click
    check(ds4::OFF_L2, 40, true);
    check(ds4::OFF_R2, 5, false);              // trigger noise
}

TEST_CASE("input: a drifting stick at rest is idle (the old 120..140 dead zone kept it awake)") {
    auto s = neutral_state();
    s[0] = 100; s[1] = 160; s[2] = 150; s[3] = 110; // worn sticks, well off centre
    ds4::ActivityRef ref;
    CHECK(ds4::input_activity(s.data(), ref));
    for (int i = 0; i < 1000; i++) {
        s[0] = static_cast<uint8_t>(100 + (i % 5) - 2); // +-2 jitter
        s[3] = static_cast<uint8_t>(110 + (i % 3) - 1);
        CHECK(!ds4::input_activity(s.data(), ref));
    }
}

TEST_CASE("input: a controller resting on a held button is idle once nothing changes") {
    auto s = neutral_state();
    ds4::ActivityRef ref;
    ds4::input_activity(s.data(), ref);
    s[ds4::OFF_BUTTONS] = 0x01;                // L1 pressed by whatever it lies on
    CHECK(ds4::input_activity(s.data(), ref)); // the press itself is activity
    for (int i = 0; i < 100; i++) CHECK(!ds4::input_activity(s.data(), ref));
    s[ds4::OFF_BUTTONS] = 0x00;                // released: activity again
    CHECK(ds4::input_activity(s.data(), ref));
}

TEST_CASE("input: slow creep does not add up (reference only moves on activity)") {
    auto s = neutral_state();
    ds4::ActivityRef ref;
    ds4::input_activity(s.data(), ref);
    for (int v = 0x80; v <= 0x80 + 12; v++) { s[0] = static_cast<uint8_t>(v); CHECK(!ds4::input_activity(s.data(), ref)); }
    s[0] = 0x80 + 13;
    CHECK(ds4::input_activity(s.data(), ref)); // measured from the reference, not the last report
}

// ---------------------------------------------------------------------------
// Feature reports
// ---------------------------------------------------------------------------

TEST_CASE("calibration: BT 0x05 -> USB 0x02 gyro word reorder, byte map (b4e8f18)") {
    uint8_t bt[36], usb[36];
    for (int i = 0; i < 36; i++) bt[i] = static_cast<uint8_t>(i);
    ds4::calib_bt_to_usb(bt, usb);

    const uint8_t expected[36] = {
        0, 1, 2, 3, 4, 5,           // gyro bias: same layout
        6, 7, 12, 13,               // pitch+ pitch-
        8, 9, 14, 15,               // yaw+   yaw-
        10, 11, 16, 17,             // roll+  roll-
        18, 19, 20, 21, 22, 23, 24, 25, 26, 27, // speed + accel: same layout
        28, 29, 30, 31, 32, 33, 34, 35,
    };
    for (int i = 0; i < 36; i++) CHECK_EQ(usb[i], expected[i]);
}

TEST_CASE("calibration: every USB gyro axis gets a positive plus and a negative minus word") {
    // The swap bug put positive words into minus slots: hid-playstation then
    // divides by (plus - minus) ~ 0 -> pitch/roll over-read ~300x, yaw inverts.
    uint8_t bt[36]{}, usb[36];
    put16(bt + 6, 8800);   put16(bt + 8, 8810);   put16(bt + 10, 8820);   // BT: pitch+ yaw+ roll+
    put16(bt + 12, -8850); put16(bt + 14, -8860); put16(bt + 16, -8870);  // BT: pitch- yaw- roll-
    ds4::calib_bt_to_usb(bt, usb);

    CHECK_EQ(le16(usb + 6), 8800);   CHECK_EQ(le16(usb + 8), -8850);  // pitch
    CHECK_EQ(le16(usb + 10), 8810);  CHECK_EQ(le16(usb + 12), -8860); // yaw
    CHECK_EQ(le16(usb + 14), 8820);  CHECK_EQ(le16(usb + 16), -8870); // roll
    for (int axis = 0; axis < 3; axis++) {
        const int range = le16(usb + 6 + axis * 4) - le16(usb + 8 + axis * 4);
        CHECK_GT(range, 17000);
    }
}

TEST_CASE("feature: 0xA3 firmware info is zero-padded to 48 bytes (043c450, 'clone' detection)") {
    // BT response: [A3][45-byte payload][CRC32]
    std::vector<uint8_t> bt{0xA3};
    for (int i = 1; i <= 45; i++) bt.push_back(static_cast<uint8_t>(i));
    bt.insert(bt.end(), {0xCC, 0xCC, 0xCC, 0xCC});

    uint8_t buf[64];
    std::memset(buf, 0xEE, sizeof(buf));
    const uint16_t n = ds4::feature_bt_to_usb(0xA3, bt.data(), bt.size(), buf, 48);
    REQUIRE_EQ(n, 48); // hid-playstation: "expected 49 got 45" otherwise
    for (int i = 0; i < 45; i++) CHECK_EQ(buf[i], i + 1);
    for (int i = 45; i < 48; i++) CHECK_EQ(buf[i], 0);
    CHECK_EQ(buf[48], 0xEE);

    std::memset(buf, 0xEE, sizeof(buf));
    CHECK_EQ(ds4::feature_bt_to_usb(0xA3, bt.data(), bt.size(), buf, 63), 48);
}

TEST_CASE("feature: the BT CRC never reaches the host, other reports are not padded") {
    std::vector<uint8_t> bt{0x06};
    for (int i = 0; i < 52; i++) bt.push_back(0x11);
    bt.insert(bt.end(), {0xCC, 0xCC, 0xCC, 0xCC});

    uint8_t buf[64];
    std::memset(buf, 0xEE, sizeof(buf));
    CHECK_EQ(ds4::feature_bt_to_usb(0x06, bt.data(), bt.size(), buf, 63), 52);
    CHECK_EQ(buf[51], 0x11);
    CHECK_EQ(buf[52], 0xEE);
}

TEST_CASE("feature: response is truncated to the host's request length") {
    std::vector<uint8_t> bt(1 + 45 + 4, 0x22);
    bt[0] = 0xA3;
    uint8_t buf[64];
    std::memset(buf, 0xEE, sizeof(buf));
    CHECK_EQ(ds4::feature_bt_to_usb(0xA3, bt.data(), bt.size(), buf, 10), 10);
    CHECK_EQ(buf[10], 0xEE);
}

TEST_CASE("feature: an empty / CRC-only cache entry STALLs (returns 0)") {
    uint8_t buf[64];
    CHECK_EQ(ds4::feature_bt_to_usb(0x81, nullptr, 0, buf, 63), 0);
    const uint8_t crc_only[5] = {0x81, 1, 2, 3, 4};
    CHECK_EQ(ds4::feature_bt_to_usb(0x81, crc_only, sizeof(crc_only), buf, 63), 0);
}

TEST_CASE("feature: MAC reports are LSB-first (0x81, 0x12)") {
    const uint8_t ctrl[6] = {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5};
    const uint8_t host[6] = {0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5};
    uint8_t buf[15];
    ds4::feature_81(ctrl, buf);
    for (int i = 0; i < 6; i++) CHECK_EQ(buf[i], ctrl[5 - i]);

    ds4::feature_12(ctrl, host, buf);
    for (int i = 0; i < 6; i++) CHECK_EQ(buf[i], ctrl[5 - i]);
    CHECK_EQ(buf[6], 0x08);
    CHECK_EQ(buf[7], 0x25);
    CHECK_EQ(buf[8], 0x00);
    for (int i = 0; i < 6; i++) CHECK_EQ(buf[9 + i], host[5 - i]);
}

// ---------------------------------------------------------------------------
// Output reports
// ---------------------------------------------------------------------------

TEST_CASE("output: host 0x05 payload passes through 1:1") {
    uint8_t usb[31];
    for (int i = 0; i < 31; i++) usb[i] = static_cast<uint8_t>(0x40 + i);
    usb[0] = 0xF7;
    uint8_t payload[ds4::OUT_PAYLOAD_LEN];
    ds4::usb_output_to_payload(usb, sizeof(usb), false, payload);
    CHECK(std::memcmp(payload, usb, sizeof(usb)) == 0);
}

TEST_CASE("output: lock_volume strips only the volume flags, keeps rumble/LED/flash") {
    uint8_t usb[31]{};
    usb[0] = 0xF7;
    usb[ds4::OUT_OFF_VOL_SPEAKER] = 0x50;
    uint8_t payload[ds4::OUT_PAYLOAD_LEN];
    ds4::usb_output_to_payload(usb, sizeof(usb), true, payload);
    CHECK_EQ(payload[0], 0x07);
}

TEST_CASE("output: oversized and short host payloads are clamped / zero-filled") {
    uint8_t usb[40];
    std::memset(usb, 0x33, sizeof(usb));
    struct { uint8_t payload[ds4::OUT_PAYLOAD_LEN]; uint8_t guard[8]; } out;
    std::memset(out.guard, 0xEE, sizeof(out.guard));
    ds4::usb_output_to_payload(usb, sizeof(usb), false, out.payload);
    CHECK_EQ(out.payload[30], 0x33);
    CHECK_EQ(out.guard[0], 0xEE);

    ds4::usb_output_to_payload(usb, 2, false, out.payload);
    CHECK_EQ(out.payload[1], 0x33);
    CHECK_EQ(out.payload[2], 0x00);
}

TEST_CASE("output: host volume changes never touch the mic gain (5dd7f90, silent mic)") {
    uint8_t p[ds4::OUT_PAYLOAD_LEN];
    ds4::volume_payload(50, 51, 52, p);
    CHECK_EQ(p[0], 0xB0); // headset L + R + speaker
    CHECK_EQ(p[0] & ds4::OUT_FLAG_VOL_MIC, 0);
    CHECK_EQ(p[ds4::OUT_OFF_VOL_LEFT], 50);
    CHECK_EQ(p[ds4::OUT_OFF_VOL_RIGHT], 51);
    CHECK_EQ(p[ds4::OUT_OFF_VOL_SPEAKER], 52);
    CHECK_EQ(p[ds4::OUT_OFF_VOL_MIC], 0);
}

TEST_CASE("output: mic enable = header bit 2 + mic volume update at max gain (4f4887f, 98af665)") {
    CHECK_EQ(ds4::output_hdr2(true), 0x24);
    CHECK_EQ(ds4::output_hdr2(false), 0x20);

    uint8_t p[ds4::OUT_PAYLOAD_LEN];
    ds4::mic_enable_payload(true, p);
    CHECK_EQ(p[0], ds4::OUT_FLAG_VOL_MIC); // only the mic volume, nothing else
    CHECK_EQ(p[ds4::OUT_OFF_VOL_MIC], 0x40);
    CHECK_EQ(p[ds4::OUT_OFF_VOL_SPEAKER], 0);
    ds4::mic_enable_payload(false, p);
    CHECK_EQ(p[ds4::OUT_OFF_VOL_MIC], 0x00);
}

TEST_CASE("output: BT 0x11 framing (11 C0 hdr2 | payload), 78 bytes, payload clamped to 71") {
    uint8_t payload[80];
    std::memset(payload, 0x5A, sizeof(payload));
    uint8_t pkt[ds4::BT_OUTPUT_LEN];
    ds4::bt_output_report(0x24, payload, sizeof(payload), pkt);
    CHECK_EQ(pkt[0], 0x11);
    CHECK_EQ(pkt[1], 0xC0);
    CHECK_EQ(pkt[2], 0x24);
    CHECK_EQ(pkt[3], 0x5A);
    CHECK_EQ(pkt[73], 0x5A);
    for (int i = 74; i < 78; i++) CHECK_EQ(pkt[i], 0); // CRC slot left for bt_write
}

// ---------------------------------------------------------------------------
// Audio
// ---------------------------------------------------------------------------

TEST_CASE("audio: speaker reports keep the mic-enable bits (mic stops otherwise)") {
    CHECK_EQ(ds4::audio_report_hdr2(0x24), 0xA4);
    CHECK_EQ(ds4::audio_report_hdr2(0x20), 0xA0);
    CHECK_EQ(ds4::audio_report_hdr2(0xFF), 0xA7); // never leaks other header bits
}

TEST_CASE("audio: output target follows speaker_select and the jack") {
    using ds4::audio_target;
    CHECK_EQ(audio_target(0, false), ds4::AUDIO_TARGET_SPEAKER);
    CHECK_EQ(audio_target(0, true), ds4::AUDIO_TARGET_HEADSET);
    CHECK_EQ(audio_target(1, true), ds4::AUDIO_TARGET_SPEAKER);
    CHECK_EQ(audio_target(2, false), ds4::AUDIO_TARGET_HEADSET);
}

namespace {
void put_mic_frame(std::vector<uint8_t> &r, size_t at) {
    r[at] = 0x9C; r[at + 1] = 0x31; r[at + 2] = 0x1D;
    for (size_t i = 3; i < ds4::MIC_SBC_FRAME_LEN; i++) r[at + i] = static_cast<uint8_t>(i);
}
std::vector<int> all_frames(const std::vector<uint8_t> &r) {
    std::vector<int> out;
    for (int i = ds4::mic_next_sbc_frame(r.data(), r.size(), ds4::MIC_SBC_SCAN_FROM); i >= 0;
         i = ds4::mic_next_sbc_frame(r.data(), r.size(), i + ds4::MIC_SBC_FRAME_LEN)) {
        out.push_back(i);
    }
    return out;
}
} // namespace

TEST_CASE("mic: only a full 9c 31 1d header starts a frame, never a bare 0x9C (a191a54, wedged decoder)") {
    std::vector<uint8_t> r(160, 0);
    r[0] = 0xA1; r[1] = 0x13;
    r[40] = 0x9C; r[41] = 0x31; r[42] = 0x1D; // inside the state block: before the scan window
    r[76] = 0x9C;                              // bare syncword in the audio header
    put_mic_frame(r, 82);
    r[82 + 20] = 0x9C; r[82 + 21] = 0x31; r[82 + 22] = 0x1D; // look-alike inside the SBC payload
    const auto f = all_frames(r);
    REQUIRE_EQ(f.size(), 1u);
    CHECK_EQ(f[0], 82);
}

TEST_CASE("mic: a frame must end before the trailing CRC") {
    const size_t len = 200;
    std::vector<uint8_t> r(len, 0);
    put_mic_frame(r, len - 4 - ds4::MIC_SBC_FRAME_LEN);       // ends exactly at the CRC
    CHECK_EQ(all_frames(r).size(), 1u);

    std::vector<uint8_t> r2(len, 0);
    r2[len - 4 - ds4::MIC_SBC_FRAME_LEN + 1] = 0x9C;          // would run into the CRC
    r2[len - 4 - ds4::MIC_SBC_FRAME_LEN + 2] = 0x31;
    r2[len - 4 - ds4::MIC_SBC_FRAME_LEN + 3] = 0x1D;
    CHECK_EQ(all_frames(r2).size(), 0u);
}

TEST_CASE("mic: several frames in one report are all found (0x16 carries 4)") {
    const size_t start = 82;
    std::vector<uint8_t> r(start + 4 * ds4::MIC_SBC_FRAME_LEN + 4, 0);
    for (int k = 0; k < 4; k++) put_mic_frame(r, start + k * ds4::MIC_SBC_FRAME_LEN);
    const auto f = all_frames(r);
    REQUIRE_EQ(f.size(), 4u);
    for (int k = 0; k < 4; k++) CHECK_EQ(f[k], static_cast<int>(start + k * ds4::MIC_SBC_FRAME_LEN));
}

TEST_CASE("mic: a too-short report yields no frame and does not underflow") {
    std::vector<uint8_t> r(3, 0x9C);
    CHECK_EQ(ds4::mic_next_sbc_frame(r.data(), r.size(), ds4::MIC_SBC_SCAN_FROM), -1);
}

TEST_CASE("mic: decoded PCM is read with stride 2 (fba2c0c, half-speed mic)") {
    int16_t in[ds4::MIC_PCM_SAMPLES * 2], out[ds4::MIC_PCM_SAMPLES];
    for (size_t i = 0; i < ds4::MIC_PCM_SAMPLES; i++) {
        in[2 * i] = static_cast<int16_t>(i * 3);
        in[2 * i + 1] = static_cast<int16_t>(i * 3); // bluedroid duplicates each sample
    }
    ds4::mic_pcm_destride(in, out);
    for (size_t i = 0; i < ds4::MIC_PCM_SAMPLES; i++) CHECK_EQ(out[i], static_cast<int16_t>(i * 3));
}
