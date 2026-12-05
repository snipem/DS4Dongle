//
// Created by awalol on 2026/3/4.
//

#ifndef DS5_BRIDGE_USB_H
#define DS5_BRIDGE_USB_H

#include <cstdint>

extern uint8_t mute[2]; // 0: SPEAKER(0x02) 1: MIC(0x05)
extern float volume[2]; // 0: SPEAKER(0x02) 1: MIC(0x05)

// Re-seed the speaker volume from config on the next GET_CUR (fresh enumeration).
void usb_audio_reset_volume_sync();

// --- Jack-follow audio exposure (config: audio_follow_jack) ---------------
// Whether the USB audio function is part of the CURRENT enumeration. Latched
// at connect time so every descriptor request within one enumeration agrees.
bool usb_audio_exposed();

// Sample jack + config state into that latch. Call right before tud_connect().
void usb_audio_latch_exposure();

// Main-loop task: re-enumerates the dongle when the headset jack state changes,
// so the audio device appears/disappears with the headset. No-op when
// audio_follow_jack is off.
void usb_audio_exposure_task();

// --- Bus attach (pull-up) -------------------------------------------------
// Use these instead of tud_connect()/tud_disconnect() so the persona logic
// knows whether the device is currently on the bus.
void usb_bus_connect();
void usb_bus_disconnect();

// --- Controller persona: DualShock 4 or Xbox 360 (XInput) ----------------
// The BT layer has the controller up (first feature response): pick the
// persona from the next input report and put the device on the bus (done by
// usb_audio_exposure_task). Replaces a direct tud_connect().
void usb_on_controller_ready();
// Every controller input report: whether Cross is held. PS + Cross to connect
// selects the Xbox 360 persona (OPINIONATED builds only).
void usb_note_controller_input(bool cross);
// Persona of the CURRENT enumeration (latched like usb_audio_exposed()).
bool usb_xbox_mode();
// HID instance of the wake / Game Bar keyboard. The Xbox persona has no HID
// gamepad, so the keyboard moves from instance 1 to 0.
inline uint8_t usb_kbd_hid_instance() {
    return usb_xbox_mode() ? 0 : 1;
}

#endif //DS5_BRIDGE_USB_H