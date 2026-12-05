//
// Xbox 360 (XInput) USB function: the vendor-class gamepad interface that
// Windows' xusb22 driver, Linux xpad and SDL/Steam treat as a wired Xbox 360
// controller. Used instead of the DS4 HID interface when the controller
// connects with Cross held (see usb.cpp, OPINIONATED builds only).
//

#ifndef DS4_BRIDGE_XINPUT_H
#define DS4_BRIDGE_XINPUT_H

#include <cstdint>

// Interface 9 + vendor class descriptor 17 + EP IN 7 + EP OUT 7.
constexpr uint16_t XINPUT_ITF_DESC_LEN = 40;

// Write the XInput interface block for interface number `itf` into `out`
// (XINPUT_ITF_DESC_LEN bytes). `in_interval` is the IN endpoint's bInterval.
void xinput_itf_descriptor(uint8_t *out, uint8_t itf, uint8_t in_interval);

// True while the XInput interface is configured and its IN endpoint is idle.
bool xinput_ready();

// Translate a DS4 state payload and queue it on the IN endpoint.
bool xinput_send_state(const uint8_t *ds4_state);

// Forget the rumble / LED state forwarded to the controller (new connection).
void xinput_reset_output();

#endif // DS4_BRIDGE_XINPUT_H
