// Xbox 360 / XInput translation (src/xinput_proto.h).

#include <array>
#include <cstring>

#include "xinput_proto.h"
#include "testlib.h"

namespace {

std::array<uint8_t, 63> neutral() {
    std::array<uint8_t, 63> s{};
    s[0] = s[1] = s[2] = s[3] = 0x80;
    s[ds4::OFF_HAT_FACE] = 0x08;
    return s;
}

int16_t le16(const uint8_t *p) {
    return static_cast<int16_t>(p[0] | (p[1] << 8));
}

std::array<uint8_t, xinput::REPORT_LEN> conv(const std::array<uint8_t, 63> &s) {
    std::array<uint8_t, xinput::REPORT_LEN> r{};
    xinput::report_from_ds4(s.data(), r.data());
    return r;
}

} // namespace

TEST_CASE("xinput: report header is type 0, length 20") {
    const auto r = conv(neutral());
    CHECK_EQ(r[0], 0x00);
    CHECK_EQ(r[1], 20);
}

TEST_CASE("xinput: neutral state has no buttons and near-centred sticks") {
    const auto r = conv(neutral());
    CHECK_EQ(r[2], 0);
    CHECK_EQ(r[3], 0);
    for (int off = 6; off <= 12; off += 2) {
        const int v = le16(r.data() + off);
        CHECK(v > -300 && v < 300);
    }
    for (size_t i = 14; i < r.size(); i++) CHECK_EQ(r[i], 0);
}

TEST_CASE("xinput: axes span the full int16 range, Y inverted (up positive)") {
    auto s = neutral();
    s[0] = 0x00; s[1] = 0x00; s[2] = 0xFF; s[3] = 0xFF;
    const auto r = conv(s);
    CHECK_EQ(le16(r.data() + 6), -32768);  // LX full left
    CHECK_EQ(le16(r.data() + 8), 32767);   // LY full up
    CHECK_EQ(le16(r.data() + 10), 32767);  // RX full right
    CHECK_EQ(le16(r.data() + 12), -32768); // RY full down
}

TEST_CASE("xinput: face buttons map by position (cross A, circle B, square X, triangle Y)") {
    auto s = neutral();
    s[ds4::OFF_HAT_FACE] = 0x08 | xinput::DS4_CROSS;
    CHECK_EQ(conv(s)[3], xinput::BTN_A);
    s[ds4::OFF_HAT_FACE] = 0x08 | xinput::DS4_CIRCLE;
    CHECK_EQ(conv(s)[3], xinput::BTN_B);
    s[ds4::OFF_HAT_FACE] = 0x08 | xinput::DS4_SQUARE;
    CHECK_EQ(conv(s)[3], xinput::BTN_X);
    s[ds4::OFF_HAT_FACE] = 0x08 | xinput::DS4_TRIANGLE;
    CHECK_EQ(conv(s)[3], xinput::BTN_Y);
}

TEST_CASE("xinput: hat maps to d-pad bits including diagonals; 8 is released") {
    auto s = neutral();
    const uint8_t expect[9] = {
        xinput::BTN_DPAD_UP, xinput::BTN_DPAD_UP | xinput::BTN_DPAD_RIGHT, xinput::BTN_DPAD_RIGHT,
        xinput::BTN_DPAD_DOWN | xinput::BTN_DPAD_RIGHT, xinput::BTN_DPAD_DOWN,
        xinput::BTN_DPAD_DOWN | xinput::BTN_DPAD_LEFT, xinput::BTN_DPAD_LEFT,
        xinput::BTN_DPAD_UP | xinput::BTN_DPAD_LEFT, 0,
    };
    for (uint8_t h = 0; h <= 8; h++) {
        s[ds4::OFF_HAT_FACE] = h;
        CHECK_EQ(conv(s)[2], expect[h]);
    }
}

TEST_CASE("xinput: shoulders, sticks, menu buttons, PS and touchpad") {
    auto s = neutral();
    s[ds4::OFF_BUTTONS] = xinput::DS4_L1 | xinput::DS4_R1 | xinput::DS4_L3 | xinput::DS4_R3 |
                          xinput::DS4_OPTIONS | xinput::DS4_SHARE;
    s[ds4::OFF_PS_TP_COUNTER] = 0xFC | xinput::DS4_PS; // counter bits must be ignored
    const auto r = conv(s);
    CHECK_EQ(r[2], xinput::BTN_LS | xinput::BTN_RS | xinput::BTN_START | xinput::BTN_BACK);
    CHECK_EQ(r[3], xinput::BTN_LB | xinput::BTN_RB | xinput::BTN_GUIDE);

    auto t = neutral();
    t[ds4::OFF_PS_TP_COUNTER] = xinput::DS4_TOUCHPAD;
    CHECK_EQ(conv(t)[2], xinput::BTN_BACK);
}

TEST_CASE("xinput: analog triggers pass through") {
    auto s = neutral();
    s[ds4::OFF_L2] = 0x12;
    s[ds4::OFF_R2] = 0xFE;
    const auto r = conv(s);
    CHECK_EQ(r[4], 0x12);
    CHECK_EQ(r[5], 0xFE);
}

TEST_CASE("xinput: cross_held reads the cross bit only") {
    auto s = neutral();
    CHECK(!xinput::cross_held(s.data()));
    s[ds4::OFF_HAT_FACE] = 0x08 | xinput::DS4_SQUARE | xinput::DS4_CIRCLE;
    CHECK(!xinput::cross_held(s.data()));
    s[ds4::OFF_HAT_FACE] |= xinput::DS4_CROSS;
    CHECK(xinput::cross_held(s.data()));
}

TEST_CASE("xinput: rumble packet drives only the DS4 motors (large = strong/left)") {
    const uint8_t pkt[8] = {0x00, 0x08, 0x00, 0xAA, 0x55, 0, 0, 0};
    uint8_t p[ds4::OUT_PAYLOAD_LEN];
    REQUIRE(xinput::rumble_payload(pkt, sizeof(pkt), p));
    CHECK_EQ(p[0], ds4::OUT_FLAG_RUMBLE);
    CHECK_EQ(p[xinput::DS4_OUT_OFF_RUMBLE_STRONG], 0xAA);
    CHECK_EQ(p[xinput::DS4_OUT_OFF_RUMBLE_WEAK], 0x55);
    CHECK_EQ(p[ds4::OUT_OFF_LED_R], 0);

    const uint8_t led[3] = {0x01, 0x03, 0x06};
    CHECK(!xinput::rumble_payload(led, sizeof(led), p));
    CHECK(!xinput::rumble_payload(pkt, 3, p));
}

TEST_CASE("xinput: LED ring patterns resolve to player slots") {
    auto player = [](uint8_t pattern) {
        const uint8_t pkt[3] = {0x01, 0x03, pattern};
        return xinput::led_player(pkt, sizeof(pkt));
    };
    CHECK_EQ(player(0x00), 0);  // off
    CHECK_EQ(player(0x01), 0);  // all blinking
    CHECK_EQ(player(0x02), 1);
    CHECK_EQ(player(0x05), 4);
    CHECK_EQ(player(0x06), 1);
    CHECK_EQ(player(0x09), 4);
    CHECK_EQ(player(0x0A), 0);  // rotating
    const uint8_t rumble[8] = {0x00, 0x08, 0x00, 0x06, 0, 0, 0, 0};
    CHECK_EQ(xinput::led_player(rumble, sizeof(rumble)), 0);
}
