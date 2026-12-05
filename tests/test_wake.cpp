// Wake-on-PS and host-gone power-off (src/wake.cpp) against fake USB/BT/clock.
//
// wake.cpp is included directly so its file-static state can be reset between
// cases. If you add a static to wake.cpp, reset it in wake_test_reset() below.

#include "../src/wake.cpp"

#include <array>

#include "ps_shortcut.h"
#include "testlib.h"

namespace {

void wake_test_reset(bool enable_wake) {
    fake_reset();
    hw.config.enable_wake = enable_wake;
    host_suspended = false;
    host_resumed_event = false;
    state = WAKE_IDLE;
    state_entered_us = 0;
    key_attempts = 0;
    prev_b7 = 0x08;
    prev_b8 = 0x00;
    prev_b9 = 0x00;
    host_gone_at_us = 0;
    host_gone_fired = false;
    controller_up = false;
    reconnect_until_us = 0;
    last_host_read_us = 0;
    ps_shortcut_reset();
    wake_init();
}

// Run the main-loop task for `ms`, 1 ms per iteration.
void run_ms(uint64_t ms) {
    for (uint64_t i = 0; i < ms; i++) {
        advance_ms(1);
        // A present, running host keeps reading the gamepad endpoint.
        if (hw.host_reading && hw.mounted && !hw.suspended) wake_on_host_read();
        wake_task();
    }
}

// A DS4 0x11 state payload (as passed to wake_on_bt_input: data + 4).
struct State {
    std::array<uint8_t, 63> b{};
    State() {
        b[0] = b[1] = b[2] = b[3] = 0x80;
        b[4] = 0x08; // hat released
    }
    State &r1() { b[5] |= 0x02; return *this; }
    State &ps() { b[6] |= 0x01; return *this; }
    State &counter(uint8_t c) { b[6] = static_cast<uint8_t>((b[6] & 0x03) | (c << 2)); return *this; }
    State &cross() { b[4] = 0x28; return *this; }
};

void feed(const State &s) { wake_on_bt_input(s.b.data(), s.b.size()); }

// The host suspends the bus (S3), with the controller still connected.
void host_sleeps() {
    hw.suspended = true;
    tud_suspend_cb(true);
}

// The host resumes the bus in reaction to our remote wakeup.
void host_resumes() {
    hw.suspended = false;
    tud_resume_cb();
}

constexpr uint8_t F15 = 0x68;

int f15_keydowns() {
    int n = 0;
    for (const auto &r : hw.hid_reports) {
        if (r.instance == 1 && r.data.size() == 8 && r.data[2] == F15) n++;
    }
    return n;
}

} // namespace

// ---------------------------------------------------------------------------
// Host gone -> power the controller off (battery save). Runs with wake on or off.
// ---------------------------------------------------------------------------

TEST_CASE("power-off: suspended host powers the controller off after the 3 s debounce") {
    wake_test_reset(false);
    wake_on_bt_connect();
    hw.suspended = true;
    run_ms(2999);
    CHECK_EQ(hw.power_off_calls, 0);
    run_ms(2);
    CHECK_EQ(hw.power_off_calls, 1);
}

TEST_CASE("power-off: unconfigured device (xHCI port reset, no suspend callback) counts as host gone (284a25a)") {
    wake_test_reset(false);
    wake_on_bt_connect();
    hw.mounted = false;     // the port was reset: no tud_suspend_cb ever ran
    hw.suspended = false;
    run_ms(3100);
    CHECK_EQ(hw.power_off_calls, 1);
}

TEST_CASE("power-off: PC shut down but port still powered (looks mounted) -> off after 20 s silence + 3 s") {
    wake_test_reset(false);
    wake_on_bt_connect();
    run_ms(60000);                 // host awake and reading: never
    CHECK_EQ(hw.power_off_calls, 0);
    hw.host_reading = false;       // PC off; bus state still says mounted, not suspended
    run_ms(22990);
    CHECK_EQ(hw.power_off_calls, 0);
    run_ms(20);
    CHECK_EQ(hw.power_off_calls, 1);
}

TEST_CASE("power-off: controller switched on while the PC is off goes back off (wake on)") {
    wake_test_reset(true);
    hw.host_reading = false;       // PC off, port powered: nobody reads
    wake_on_bt_connect();          // user presses PS: the lightbar sits at the gold connect colour
    run_ms(22990);
    CHECK_EQ(hw.power_off_calls, 0);
    run_ms(20);
    CHECK_EQ(hw.power_off_calls, 1);
    wake_on_bt_disconnect();
    wake_on_bt_connect();          // and again
    run_ms(23010);
    CHECK_EQ(hw.power_off_calls, 2);
}

TEST_CASE("power-off: a host that starts reading within 20 s of connect keeps the controller") {
    wake_test_reset(false);
    hw.host_reading = false;
    wake_on_bt_connect();
    run_ms(15000);                 // enumerating / resuming
    hw.host_reading = true;
    run_ms(60000);
    CHECK_EQ(hw.power_off_calls, 0);
}

TEST_CASE("power-off: a brief hub suspend (< 3 s) does not power off") {
    wake_test_reset(false);
    wake_on_bt_connect();
    hw.suspended = true;
    run_ms(2000);
    hw.suspended = false;
    run_ms(10);
    hw.suspended = true;
    run_ms(2000);
    CHECK_EQ(hw.power_off_calls, 0);
}

TEST_CASE("power-off: never without a controller link") {
    wake_test_reset(true);
    hw.suspended = true;
    run_ms(10000);
    CHECK_EQ(hw.power_off_calls, 0);

    wake_on_bt_connect();
    wake_on_bt_disconnect(); // 284a25a: this was never called from the HCI handler
    run_ms(10000);
    CHECK_EQ(hw.power_off_calls, 0);
}

TEST_CASE("power-off: wake on -> once per absence (a reconnect is the user pressing PS)") {
    wake_test_reset(true);
    wake_on_bt_connect();
    hw.suspended = true;
    run_ms(3001);
    CHECK_EQ(hw.power_off_calls, 1);
    run_ms(20000);
    CHECK_EQ(hw.power_off_calls, 1);

    hw.suspended = false; // host back
    run_ms(10);
    hw.suspended = true;  // and asleep again
    run_ms(3001);
    CHECK_EQ(hw.power_off_calls, 2);
}

TEST_CASE("power-off: wake off -> re-checks every window (controller switched on while host sleeps)") {
    wake_test_reset(false);
    wake_on_bt_connect();
    hw.suspended = true;
    run_ms(3001);
    CHECK_EQ(hw.power_off_calls, 1);
    run_ms(3000);
    CHECK_EQ(hw.power_off_calls, 2);
}

TEST_CASE("power-off: a fresh BT connect restarts the debounce") {
    wake_test_reset(false);
    wake_on_bt_connect();
    hw.suspended = true;
    run_ms(2500);
    wake_on_bt_connect();
    run_ms(2900);
    CHECK_EQ(hw.power_off_calls, 0);
    run_ms(200);
    CHECK_EQ(hw.power_off_calls, 1);
}

TEST_CASE("power-off: deliberate USB reconnect (FUNC_RECONNECT / jack follow) gets a 5 s grace") {
    wake_test_reset(false);
    wake_on_bt_connect();
    wake_note_usb_reconnect();
    hw.suspended = true;
    tud_suspend_cb(true);   // the reconnect looks like a suspend
    run_ms(4999);
    CHECK_EQ(hw.power_off_calls, 0);
    // Grace over and the bus is still down: now it is a real absence (+3 s).
    run_ms(2999);
    CHECK_EQ(hw.power_off_calls, 0);
    run_ms(10);
    CHECK_EQ(hw.power_off_calls, 1);
}

TEST_CASE("power-off: re-mount ends the reconnect grace early") {
    wake_test_reset(false);
    wake_on_bt_connect();
    wake_note_usb_reconnect();
    tud_mount_cb();
    hw.suspended = true;
    run_ms(3001);
    CHECK_EQ(hw.power_off_calls, 1);
}

// ---------------------------------------------------------------------------
// Wake-up: suspended host + controller input -> USB remote wakeup + F15
// ---------------------------------------------------------------------------

TEST_CASE("wake: button press while suspended -> remote wakeup, then F15 down/up twice, then done") {
    wake_test_reset(true);
    wake_on_bt_connect();
    host_sleeps();

    feed(State());                      // unchanged input: nothing
    CHECK_EQ(hw.remote_wakeup_calls, 0);
    feed(State().r1());                 // R1: wakes the radio out of sniff more reliably than PS
    CHECK_EQ(hw.remote_wakeup_calls, 1);
    CHECK_EQ(state, WAKE_REQUESTED);

    host_resumes();
    run_ms(149);
    CHECK_EQ(hw.hid_reports.size(), 0u); // 150 ms settle: host is still re-initialising USB
    run_ms(1);
    REQUIRE_EQ(hw.hid_reports.size(), 1u);
    CHECK_EQ(hw.hid_reports[0].instance, 1);   // the boot keyboard, not the gamepad
    CHECK_EQ(hw.hid_reports[0].data[2], F15);

    run_ms(80);                                // key hold
    REQUIRE_EQ(hw.hid_reports.size(), 2u);
    CHECK_EQ(hw.hid_reports[1].data[2], 0);    // key up

    run_ms(200);                               // second attempt (Windows wake-and-resleep)
    run_ms(80);
    run_ms(200);
    CHECK_EQ(f15_keydowns(), 2);
    CHECK_EQ(hw.hid_reports.size(), 4u);
    CHECK_EQ(state, WAKE_DONE);

    run_ms(10000);
    CHECK_EQ(hw.hid_reports.size(), 4u);       // and then quiet
}

TEST_CASE("wake: the report counter in byte 6 is not a button press") {
    wake_test_reset(true);
    wake_on_bt_connect();
    host_sleeps();
    for (uint8_t c = 0; c < 64; c++) feed(State().counter(c));
    CHECK_EQ(hw.remote_wakeup_calls, 0);
    feed(State().counter(5).ps());
    CHECK_EQ(hw.remote_wakeup_calls, 1);
}

TEST_CASE("wake: BT reconnect while suspended wakes the host (PS after the power-off)") {
    wake_test_reset(true);
    wake_on_bt_connect();
    host_sleeps();
    run_ms(3001);
    CHECK_EQ(hw.power_off_calls, 1);
    wake_on_bt_disconnect();   // controller gone

    wake_on_bt_connect();      // user presses PS: controller reconnects
    CHECK_EQ(hw.remote_wakeup_calls, 1);
    host_resumes();
    run_ms(150);
    CHECK_EQ(f15_keydowns(), 1);
}

TEST_CASE("wake: Linux quirk - REMOTE_WAKEUP feature not set but bus suspended -> forced DCD wake") {
    wake_test_reset(true);
    wake_on_bt_connect();
    hw.remote_wakeup_enabled = false;
    host_sleeps();
    feed(State().cross());
    CHECK_EQ(hw.dcd_remote_wakeup_calls, 1);
    CHECK_EQ(state, WAKE_REQUESTED);
    host_resumes();
    run_ms(150);
    CHECK_EQ(f15_keydowns(), 1);
}

TEST_CASE("wake: no resume within 5 s -> give up, re-arm on the next suspend") {
    wake_test_reset(true);
    wake_on_bt_connect();
    host_sleeps();
    feed(State().r1());
    run_ms(5001);              // host never resumes
    CHECK_EQ(state, WAKE_DONE);
    CHECK_EQ(hw.hid_reports.size(), 0u);

    host_sleeps();             // a fresh suspend re-arms even from DONE
    CHECK_EQ(state, WAKE_PENDING_PRESS);
    feed(State());
    feed(State().r1());
    CHECK_EQ(hw.remote_wakeup_calls, 2);
}

TEST_CASE("wake: a hung attempt is aborted by the next suspend (endpoint busy forever)") {
    wake_test_reset(true);
    wake_on_bt_connect();
    host_sleeps();
    feed(State().r1());
    host_resumes();
    hw.hid_ready = false;      // keyboard endpoint never becomes ready
    run_ms(2000);
    CHECK_EQ(hw.hid_reports.size(), 0u);
    CHECK_EQ(state, WAKE_REQUESTED);

    host_sleeps();
    CHECK_EQ(state, WAKE_PENDING_PRESS);
}

TEST_CASE("wake: keydown waits for the keyboard endpoint to become ready") {
    wake_test_reset(true);
    wake_on_bt_connect();
    host_sleeps();
    feed(State().r1());
    host_resumes();
    hw.hid_ready = false;
    run_ms(500);
    CHECK_EQ(hw.hid_reports.size(), 0u);
    hw.hid_ready = true;
    run_ms(1);
    CHECK_EQ(f15_keydowns(), 1);
}

TEST_CASE("wake: host awake -> button presses never send keystrokes") {
    wake_test_reset(true);
    wake_on_bt_connect();
    feed(State().r1());        // speculative tud_remote_wakeup(): false while not suspended
    feed(State());
    feed(State().ps());
    CHECK_EQ(hw.remote_wakeup_calls, 3);
    CHECK_EQ(hw.dcd_remote_wakeup_calls, 0);
    run_ms(2000);
    CHECK_EQ(hw.hid_reports.size(), 0u);
}

TEST_CASE("wake: speculative wakeup catches a suspend that a hub hid from tud_suspend_cb") {
    wake_test_reset(true);
    wake_on_bt_connect();
    hw.suspended = true;       // bus suspended, but no tud_suspend_cb
    feed(State().r1());
    CHECK_EQ(state, WAKE_REQUESTED);
    host_resumes();
    run_ms(150);
    CHECK_EQ(f15_keydowns(), 1);
}

TEST_CASE("wake: disabled -> no wakeup and no keystrokes, but power-off still works") {
    wake_test_reset(false);
    wake_on_bt_connect();
    host_sleeps();
    feed(State().r1());
    wake_on_bt_connect();
    CHECK_EQ(hw.remote_wakeup_calls, 0);
    CHECK_EQ(hw.dcd_remote_wakeup_calls, 0);
    run_ms(3001);
    CHECK_EQ(hw.hid_reports.size(), 0u);
    CHECK_EQ(hw.power_off_calls, 1);
}
