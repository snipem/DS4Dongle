// PS-button shortcut (src/ps_shortcut.cpp): short press -> Win+G (Xbox Game
// Bar), long press -> Win+Tab, sent on the extra boot-keyboard interface.

#include "../src/ps_shortcut.cpp"

#include <array>

#include "testlib.h"

namespace {

void ps_test_reset() {
    fake_reset();
    ps_shortcut_reset();
    hw.kbd_reports.clear();
    hw.config.ps_shortcut_enabled = 1;
}

std::array<uint8_t, 63> state(bool ps, uint8_t counter = 0) {
    std::array<uint8_t, 63> s{};
    s[0] = s[1] = s[2] = s[3] = 0x80;
    s[4] = 0x08;
    s[6] = static_cast<uint8_t>((counter << 2) | (ps ? 0x01 : 0x00));
    return s;
}

// The controller sends a report about every 4 ms (250 Hz over BT at minimum).
void hold(bool ps, uint32_t ms) {
    static uint8_t counter = 0;
    for (uint32_t t = 0; t < ms; t += 4) {
        advance_ms(4);
        const auto s = state(ps, counter++ & 0x3F);
        ps_shortcut_tick(s.data(), s.size());
    }
}

bool is(const FakeKbdReport &r, uint8_t modifier, uint8_t key) {
    return r.instance == 1 && r.modifier == modifier && r.key == key;
}

} // namespace

TEST_CASE("ps shortcut: short press -> Win+G on release, key up 30 ms later") {
    ps_test_reset();
    hold(true, 200);
    CHECK_EQ(hw.kbd_reports.size(), 0u); // nothing while held
    hold(false, 200);
    REQUIRE_EQ(hw.kbd_reports.size(), 2u);
    CHECK(is(hw.kbd_reports[0], KEYBOARD_MODIFIER_LEFTGUI, HID_KEY_G));
    CHECK(is(hw.kbd_reports[1], 0, 0));
}

TEST_CASE("ps shortcut: long press (>= 750 ms) -> Win+Tab once, no Win+G on release") {
    ps_test_reset();
    hold(true, 2000);
    hold(false, 200);
    REQUIRE_EQ(hw.kbd_reports.size(), 2u);
    CHECK(is(hw.kbd_reports[0], KEYBOARD_MODIFIER_LEFTGUI, HID_KEY_TAB));
    CHECK(is(hw.kbd_reports[1], 0, 0));
}

TEST_CASE("ps shortcut: the report counter in byte 6 is not the PS button") {
    ps_test_reset();
    hold(false, 2000); // counter runs through all 64 values several times
    CHECK_EQ(hw.kbd_reports.size(), 0u);
}

TEST_CASE("ps shortcut: a PS dropout shorter than 50 ms does not split the press") {
    ps_test_reset();
    hold(true, 200);
    hold(false, 40);
    hold(true, 200);
    hold(false, 200);
    REQUIRE_EQ(hw.kbd_reports.size(), 2u);
    CHECK(is(hw.kbd_reports[0], KEYBOARD_MODIFIER_LEFTGUI, HID_KEY_G));
}

TEST_CASE("ps shortcut: two separate presses -> two Win+G") {
    ps_test_reset();
    hold(true, 150);
    hold(false, 300);
    hold(true, 150);
    hold(false, 300);
    REQUIRE_EQ(hw.kbd_reports.size(), 4u);
    CHECK(is(hw.kbd_reports[2], KEYBOARD_MODIFIER_LEFTGUI, HID_KEY_G));
}

TEST_CASE("ps shortcut: disabled in config -> no keyboard reports") {
    ps_test_reset();
    hw.config.ps_shortcut_enabled = 0;
    hold(true, 2000);
    hold(false, 200);
    CHECK_EQ(hw.kbd_reports.size(), 0u);
}

TEST_CASE("ps shortcut: short reports are ignored") {
    ps_test_reset();
    const auto s = state(true);
    for (int i = 0; i < 500; i++) {
        advance_ms(4);
        ps_shortcut_tick(s.data(), 9);
    }
    CHECK_EQ(hw.kbd_reports.size(), 0u);
}

TEST_CASE("ps shortcut: key up is retried until the endpoint is ready (no stuck Win key)") {
    ps_test_reset();
    hold(true, 100);
    hold(false, 56);          // release detected -> Win+G sent
    REQUIRE_EQ(hw.kbd_reports.size(), 1u);
    hw.hid_ready = false;
    hold(false, 100);
    CHECK_EQ(hw.kbd_reports.size(), 1u);
    hw.hid_ready = true;
    hold(false, 4);
    REQUIRE_EQ(hw.kbd_reports.size(), 2u);
    CHECK(is(hw.kbd_reports[1], 0, 0));
}

TEST_CASE("ps shortcut: reset (BT disconnect) releases a pending key") {
    ps_test_reset();
    hold(true, 100);
    hold(false, 56);
    REQUIRE_EQ(hw.kbd_reports.size(), 1u);
    ps_shortcut_reset();
    REQUIRE_EQ(hw.kbd_reports.size(), 2u);
    CHECK(is(hw.kbd_reports[1], 0, 0));
}
