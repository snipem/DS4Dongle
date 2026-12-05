//
// Xbox 360 (XInput) wire protocol helpers: the translation between the DS4
// state payload and the 20-byte XInput input report, and the XInput output
// packets (rumble / player LED) back into DS4 output payloads.
//
// Pure C++ like ds4_proto.h: compiled into the firmware and the host tests.
//

#ifndef DS4_BRIDGE_XINPUT_PROTO_H
#define DS4_BRIDGE_XINPUT_PROTO_H

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "ds4_proto.h"

namespace xinput {

// ---------------------------------------------------------------------------
// USB identity of a wired Xbox 360 controller
// ---------------------------------------------------------------------------
// Deliberately NOT the real pad's 028E (the ID DS4Windows' virtual pad uses).
// xusb22.inf matches USB\Vid_045E&Pid_028E as a hardware ID, which outranks
// usbccgp: xusb22 then owns the WHOLE device and the headset audio and wake
// keyboard get no driver (tested on Windows 11, 2026-12-05: no child devices
// at all). 0x0290 is in no inbox INF, so usbccgp splits the composite device
// and xusb22 binds only the XInput function, through its MS OS 2.0 compatible
// ID USB\MS_COMP_XUSB10 (see usb_descriptors.cpp). XInput games see the same
// "Xbox 360 Controller for Windows" either way. Linux xpad binds any 045E
// vendor-class 5D/01 interface.
constexpr uint16_t VID = 0x045E;
constexpr uint16_t PID = 0x0290;
constexpr uint16_t BCD_DEVICE = 0x0114;
constexpr uint8_t ITF_CLASS = 0xFF;
constexpr uint8_t ITF_SUBCLASS = 0x5D;
constexpr uint8_t ITF_PROTOCOL = 0x01;

// ---------------------------------------------------------------------------
// Input report (device -> host), 20 bytes
// ---------------------------------------------------------------------------
constexpr size_t REPORT_LEN = 20;

// byte 2
constexpr uint8_t BTN_DPAD_UP = 0x01;
constexpr uint8_t BTN_DPAD_DOWN = 0x02;
constexpr uint8_t BTN_DPAD_LEFT = 0x04;
constexpr uint8_t BTN_DPAD_RIGHT = 0x08;
constexpr uint8_t BTN_START = 0x10;
constexpr uint8_t BTN_BACK = 0x20;
constexpr uint8_t BTN_LS = 0x40;
constexpr uint8_t BTN_RS = 0x80;
// byte 3
constexpr uint8_t BTN_LB = 0x01;
constexpr uint8_t BTN_RB = 0x02;
constexpr uint8_t BTN_GUIDE = 0x04;
constexpr uint8_t BTN_A = 0x10;
constexpr uint8_t BTN_B = 0x20;
constexpr uint8_t BTN_X = 0x40;
constexpr uint8_t BTN_Y = 0x80;

// DS4 face buttons (high nibble of OFF_HAT_FACE) and OFF_BUTTONS bits.
constexpr uint8_t DS4_SQUARE = 0x10;
constexpr uint8_t DS4_CROSS = 0x20;
constexpr uint8_t DS4_CIRCLE = 0x40;
constexpr uint8_t DS4_TRIANGLE = 0x80;
constexpr uint8_t DS4_L1 = 0x01;
constexpr uint8_t DS4_R1 = 0x02;
constexpr uint8_t DS4_SHARE = 0x10;
constexpr uint8_t DS4_OPTIONS = 0x20;
constexpr uint8_t DS4_L3 = 0x40;
constexpr uint8_t DS4_R3 = 0x80;
constexpr uint8_t DS4_PS = 0x01;
constexpr uint8_t DS4_TOUCHPAD = 0x02;

// Cross held in a DS4 state payload (the "connect as Xbox" modifier).
DS4_INLINE bool cross_held(const uint8_t *payload) {
    return (payload[ds4::OFF_HAT_FACE] & DS4_CROSS) != 0;
}

// DS4 axis 0..255 (centre 0x80) -> XInput int16. v*257 spans 0..65535, so the
// ends hit -32768 / +32767 exactly and 0x80 lands within 0.4 % of zero.
DS4_INLINE int16_t axis(uint8_t v) {
    return static_cast<int16_t>(static_cast<int32_t>(v) * 257 - 32768);
}

// XInput Y is up-positive, DS4 Y is down-positive.
DS4_INLINE int16_t axis_inverted(uint8_t v) {
    return static_cast<int16_t>(-1 - static_cast<int32_t>(axis(v)));
}

DS4_INLINE void put_le16(uint8_t *p, int16_t v) {
    p[0] = static_cast<uint8_t>(static_cast<uint16_t>(v) & 0xFF);
    p[1] = static_cast<uint8_t>(static_cast<uint16_t>(v) >> 8);
}

// DS4 hat (0 = N, clockwise, 8 = released) -> XInput d-pad bits.
DS4_INLINE uint8_t dpad(uint8_t hat) {
    static constexpr uint8_t map[8] = {
        BTN_DPAD_UP,
        BTN_DPAD_UP | BTN_DPAD_RIGHT,
        BTN_DPAD_RIGHT,
        BTN_DPAD_DOWN | BTN_DPAD_RIGHT,
        BTN_DPAD_DOWN,
        BTN_DPAD_DOWN | BTN_DPAD_LEFT,
        BTN_DPAD_LEFT,
        BTN_DPAD_UP | BTN_DPAD_LEFT,
    };
    return hat < 8 ? map[hat] : 0;
}

// DS4 state payload (the 63-byte USB/BT state block) -> XInput input report.
// Layout as Xbox 360 hardware: cross A, circle B, square X, triangle Y,
// L1/R1 LB/RB, L2/R2 analog triggers, share or touchpad click Back,
// options Start, PS Guide.
DS4_INLINE void report_from_ds4(const uint8_t *s, uint8_t out[REPORT_LEN]) {
    memset(out, 0, REPORT_LEN);
    out[0] = 0x00;
    out[1] = static_cast<uint8_t>(REPORT_LEN);

    const uint8_t hat_face = s[ds4::OFF_HAT_FACE];
    const uint8_t btn = s[ds4::OFF_BUTTONS];
    const uint8_t ps_tp = s[ds4::OFF_PS_TP_COUNTER];

    uint8_t b2 = dpad(hat_face & 0x0F);
    if (btn & DS4_OPTIONS) b2 |= BTN_START;
    if (btn & (DS4_SHARE)) b2 |= BTN_BACK;
    if (ps_tp & DS4_TOUCHPAD) b2 |= BTN_BACK;
    if (btn & DS4_L3) b2 |= BTN_LS;
    if (btn & DS4_R3) b2 |= BTN_RS;

    uint8_t b3 = 0;
    if (btn & DS4_L1) b3 |= BTN_LB;
    if (btn & DS4_R1) b3 |= BTN_RB;
    if (ps_tp & DS4_PS) b3 |= BTN_GUIDE;
    if (hat_face & DS4_CROSS) b3 |= BTN_A;
    if (hat_face & DS4_CIRCLE) b3 |= BTN_B;
    if (hat_face & DS4_SQUARE) b3 |= BTN_X;
    if (hat_face & DS4_TRIANGLE) b3 |= BTN_Y;

    out[2] = b2;
    out[3] = b3;
    out[4] = s[ds4::OFF_L2];
    out[5] = s[ds4::OFF_R2];
    put_le16(out + 6, axis(s[ds4::OFF_LX + 0]));
    put_le16(out + 8, axis_inverted(s[ds4::OFF_LX + 1]));
    put_le16(out + 10, axis(s[ds4::OFF_LX + 2]));
    put_le16(out + 12, axis_inverted(s[ds4::OFF_LX + 3]));
}

// ---------------------------------------------------------------------------
// Output packets (host -> device)
// ---------------------------------------------------------------------------
//   00 08 00 <large> <small> 00 00 00   rumble (large = left/low-frequency)
//   01 03 <pattern>                     player LED ring
constexpr uint8_t OUT_RUMBLE = 0x00;
constexpr uint8_t OUT_LED = 0x01;

// DS4 output payload offsets for the motors (USB 0x05 bytes 4/5).
constexpr size_t DS4_OUT_OFF_RUMBLE_WEAK = 3;   // right, high-frequency
constexpr size_t DS4_OUT_OFF_RUMBLE_STRONG = 4; // left, low-frequency

// Rumble packet -> DS4 payload that touches only the motors. Returns false for
// anything that is not a well-formed rumble packet.
inline bool rumble_payload(const uint8_t *pkt, uint16_t len, uint8_t payload[ds4::OUT_PAYLOAD_LEN]) {
    if (len < 5 || pkt[0] != OUT_RUMBLE || pkt[1] < 5) return false;
    memset(payload, 0, ds4::OUT_PAYLOAD_LEN);
    payload[0] = ds4::OUT_FLAG_RUMBLE;
    payload[DS4_OUT_OFF_RUMBLE_WEAK] = pkt[4];
    payload[DS4_OUT_OFF_RUMBLE_STRONG] = pkt[3];
    return true;
}

// Lightbar while connected as an Xbox 360 controller: a faint Xbox 360 green
// (#107C10 scaled down to about a quarter).
constexpr uint8_t LED_R = 0x04;
constexpr uint8_t LED_G = 0x1F;
constexpr uint8_t LED_B = 0x04;

// Player number (1-4) a LED-ring packet settles on, or 0 when it is not a
// player assignment (off, blinking, rotating, ...). Patterns 2-5 flash then
// stay on as player 1-4, 6-9 are player 1-4 on.
inline uint8_t led_player(const uint8_t *pkt, uint16_t len) {
    if (len < 3 || pkt[0] != OUT_LED) return 0;
    const uint8_t p = pkt[2];
    if (p >= 0x02 && p <= 0x05) return static_cast<uint8_t>(p - 0x01);
    if (p >= 0x06 && p <= 0x09) return static_cast<uint8_t>(p - 0x05);
    return 0;
}

// Lightbar colour per player slot (the PS4's own player colours), dimmed.
inline void player_color(uint8_t player, uint8_t &r, uint8_t &g, uint8_t &b) {
    switch (player) {
        case 1: r = 0x00; g = 0x00; b = 0x40; break; // blue
        case 2: r = 0x40; g = 0x00; b = 0x00; break; // red
        case 3: r = 0x00; g = 0x40; b = 0x00; break; // green
        default: r = 0x20; g = 0x00; b = 0x20; break; // pink
    }
}

} // namespace xinput

#endif // DS4_BRIDGE_XINPUT_PROTO_H
