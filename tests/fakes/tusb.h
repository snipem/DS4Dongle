// Fake TinyUSB: only the API surface the tested firmware sources use. Constant
// values are copied from TinyUSB 0.21.0 (class/audio/audio.h, class/hid/hid.h).

#pragma once

#include <cstdint>
#include <cstdio>

#include "fake_hw.h"

#define TU_U16_LOW(u16) ((uint8_t) ((u16) & 0x00ff))
#define TU_U16_HIGH(u16) ((uint8_t) (((u16) >> 8) & 0x00ff))
#define tu_u16_low(u16) TU_U16_LOW(u16)
#define tu_u16_high(u16) TU_U16_HIGH(u16)
#define TU_ARRAY_SIZE(a) (sizeof(a) / sizeof(*(a)))
#define TU_VERIFY(cond) do { if (!(cond)) return false; } while (0)
#define TU_LOG2(...) ((void) 0)
#define TU_BREAKPOINT() (hw.breakpoints++)

typedef struct {
    uint8_t bmRequestType;
    uint8_t bRequest;
    uint16_t wValue;
    uint16_t wIndex;
    uint16_t wLength;
} tusb_control_request_t;

// class/audio/audio.h
enum {
    AUDIO10_CS_REQ_SET_CUR = 0x01,
    AUDIO10_CS_REQ_GET_CUR = 0x81,
    AUDIO10_CS_REQ_GET_MIN = 0x82,
    AUDIO10_CS_REQ_GET_MAX = 0x83,
    AUDIO10_CS_REQ_GET_RES = 0x84,
};
enum {
    AUDIO10_FU_CTRL_MUTE = 0x01,
    AUDIO10_FU_CTRL_VOLUME = 0x02,
};

// class/hid/hid.h
#define HID_KEY_G 0x0A
#define HID_KEY_TAB 0x2B
enum { KEYBOARD_MODIFIER_LEFTGUI = 1u << 3 };

// device API
bool tud_suspended(void);
bool tud_mounted(void);
bool tud_connected(void);
bool tud_connect(void);
bool tud_disconnect(void);
bool tud_remote_wakeup(void);
bool tud_hid_n_ready(uint8_t instance);
bool tud_hid_n_report(uint8_t instance, uint8_t report_id, void const *report, uint16_t len);
bool tud_hid_n_keyboard_report(uint8_t instance, uint8_t report_id, uint8_t modifier,
                               const uint8_t keycode[6]);
bool tud_audio_buffer_and_schedule_control_xfer(uint8_t rhport, tusb_control_request_t const *p_request,
                                                void *data, uint16_t len);
