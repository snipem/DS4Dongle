//
// DualShock 4 wire-protocol helpers: report layouts and the translations
// between the controller's Bluetooth reports and the wired-DS4 USB reports the
// host sees.
//
// Pure C++, no Pico SDK / TinyUSB / BTstack dependency: compiled into the
// firmware *and* into the host unit tests (tests/). Most rules here were
// reverse-engineered or learnt from a bug on real hardware -- the tests in
// tests/test_ds4_proto.cpp pin each one down, and name the commit that found it.
//
// Header-only and force-inlined: several helpers are called from functions that
// run from RAM (__not_in_flash_func), and an out-of-line copy would live in
// flash.
//

#ifndef DS4_BRIDGE_DS4_PROTO_H
#define DS4_BRIDGE_DS4_PROTO_H

#include <cstddef>
#include <cstdint>
#include <cstring>

#define DS4_INLINE inline __attribute__((always_inline))

namespace ds4 {

// ---------------------------------------------------------------------------
// Input: BT report 0x11..0x19 -> USB input report 0x01
// ---------------------------------------------------------------------------
// A BT interrupt report arrives as  a1 <id> <hdr> <hdr> | state payload ...
// The 63-byte state payload is byte-identical to the USB report 0x01 payload.
constexpr size_t BT_INPUT_HDR_LEN = 4;
constexpr size_t STATE_LEN = 63;

// Offsets into the state payload (after the 4-byte BT header).
constexpr size_t OFF_LX = 0;              // LX LY RX RY at 0..3, centre 0x80
constexpr size_t OFF_HAT_FACE = 4;        // low nibble hat (0x08 = released), high nibble face buttons
constexpr size_t OFF_BUTTONS = 5;         // L1 R1 L2 R2 share options L3 R3
constexpr size_t OFF_PS_TP_COUNTER = 6;   // bit0 PS, bit1 touchpad click, bits 2-7 report counter
constexpr size_t OFF_L2 = 7;
constexpr size_t OFF_R2 = 8;
constexpr size_t OFF_BATTERY_EXT = 29;    // bits0-3 battery level, bit4 cable, bit5 headphones, bit6 mic
constexpr size_t OFF_NUM_TOUCH = 32;      // num_touch_reports. 33 is the touch *timestamp* -- not this.

constexpr uint8_t PS_TP_MASK = 0x03;      // the rest of OFF_PS_TP_COUNTER is a rolling counter
constexpr uint8_t EXT_HEADPHONES = 0x20;
constexpr uint8_t MAX_TOUCH_REPORTS = 4;

constexpr uint8_t BT_REPORT_STATE = 0x11;
constexpr uint8_t BT_REPORT_MIC_FIRST = 0x12; // 0x12..0x19: state block + headset-mic SBC audio
constexpr uint8_t BT_REPORT_MIC_LAST = 0x19;

// Whether the state block of BT input report `report_id` may be forwarded to
// the host. 0x11 always; the mic-audio variants 0x12..0x19 were seen during
// duplex audio with a state block that is not 0x11-layout (hid-playstation:
// "invalid num_touch_reports=213"), so they must pass a touch-count sanity
// check. Heuristic -- see TODO.md.
DS4_INLINE bool state_forwardable(uint8_t report_id, const uint8_t *payload) {
    return report_id == BT_REPORT_STATE || payload[OFF_NUM_TOUCH] <= MAX_TOUCH_REPORTS;
}

// Headphones plugged into the controller's 3.5 mm jack.
DS4_INLINE bool headset_plugged(const uint8_t *payload) {
    return (payload[OFF_BATTERY_EXT] & EXT_HEADPHONES) != 0;
}

DS4_INLINE bool ps_pressed(const uint8_t *payload) {
    return (payload[OFF_PS_TP_COUNTER] & 0x01) != 0;
}

// Inactivity detection, for the inactivity disconnect. Activity is *change*,
// not distance from neutral: a worn stick that rests at 110 or 150 (drift),
// or a controller put down on a button, must still count as idle. Absolute
// dead zones (the old 120..140 check) kept a drifting pad awake forever.
//   - any digital input (hat/face, shoulder/menu buttons, PS, touchpad click)
//     differing from the reference is activity;
//   - an analog axis (4 sticks, L2, R2) is activity only once it moves more
//     than ACTIVITY_AXIS_DELTA from the reference -- well above resting noise.
// On activity the reference moves to the current state, so slow creep never
// adds up across reports.
constexpr uint8_t ACTIVITY_AXIS_DELTA = 12;

struct ActivityRef {
    uint8_t axes[6];    // LX LY RX RY L2 R2
    uint8_t digital[3]; // hat/face, buttons, PS/TP (counter masked)
    bool valid = false;
};

// True if `payload` shows user input relative to `ref` (and updates `ref`).
// The first call after a reset only captures the reference and reports
// activity, which restarts the caller's idle timer.
DS4_INLINE bool input_activity(const uint8_t *payload, ActivityRef &ref) {
    const uint8_t axes[6] = {
        payload[OFF_LX], payload[OFF_LX + 1], payload[OFF_LX + 2], payload[OFF_LX + 3],
        payload[OFF_L2], payload[OFF_R2],
    };
    const uint8_t digital[3] = {
        payload[OFF_HAT_FACE], payload[OFF_BUTTONS],
        static_cast<uint8_t>(payload[OFF_PS_TP_COUNTER] & PS_TP_MASK),
    };
    bool active = !ref.valid || memcmp(digital, ref.digital, sizeof(digital)) != 0;
    for (size_t i = 0; i < 6 && !active; i++) {
        const int d = static_cast<int>(axes[i]) - static_cast<int>(ref.axes[i]);
        if (d > ACTIVITY_AXIS_DELTA || d < -ACTIVITY_AXIS_DELTA) active = true;
    }
    if (active) {
        memcpy(ref.axes, axes, sizeof(axes));
        memcpy(ref.digital, digital, sizeof(digital));
        ref.valid = true;
    }
    return active;
}

// ---------------------------------------------------------------------------
// Feature reports (GET_REPORT from the host)
// ---------------------------------------------------------------------------
constexpr size_t CALIB_LEN = 36;          // BT 0x05 payload == USB 0x02 payload length
constexpr uint8_t BT_CRC_LEN = 4;
constexpr uint16_t A3_USB_PAYLOAD_LEN = 48;

// Translate the BT calibration feature report (0x05) into the USB (0x02)
// layout. The six gyro plus/minus words are grouped all-plus-then-all-minus
// (pitch+, yaw+, roll+, pitch-, yaw-, roll-) over BT but interleaved per axis
// (pitch+, pitch-, yaw+, yaw-, roll+, roll-) over USB (hid-playstation
// dualshock4_get_calibration_data). Bias (0-5) and accel (18-35) words match.
inline void calib_bt_to_usb(const uint8_t *bt, uint8_t *usb) {
    memcpy(usb, bt, CALIB_LEN);
    usb[6] = bt[6];   usb[7] = bt[7];   // gyro pitch plus
    usb[8] = bt[12];  usb[9] = bt[13];  // gyro pitch minus
    usb[10] = bt[8];  usb[11] = bt[9];  // gyro yaw plus
    usb[12] = bt[14]; usb[13] = bt[15]; // gyro yaw minus
    usb[14] = bt[10]; usb[15] = bt[11]; // gyro roll plus
    usb[16] = bt[16]; usb[17] = bt[17]; // gyro roll minus
}

// Turn a cached BT feature response  [id][payload][crc32]  into the USB
// GET_REPORT payload (no id, no CRC). Returns the payload length, 0 = STALL.
inline uint16_t feature_bt_to_usb(uint8_t report_id, const uint8_t *bt, size_t bt_len,
                                  uint8_t *buf, uint16_t reqlen) {
    if (bt_len <= 1 + BT_CRC_LEN) return 0;
    uint16_t payload_len = static_cast<uint16_t>(bt_len - 1 - BT_CRC_LEN);
    if (payload_len > reqlen) payload_len = reqlen;
    memcpy(buf, bt + 1, payload_len);

    // 0xA3 firmware info: the BT payload is 3 bytes shorter than the USB
    // report. hid-playstation ("expected 49 got 45") and the dualshock-tools
    // clone check both require the full 48+id bytes; every field they parse
    // (build date, hw/sw versions, all < offset 0x2d) fits in the BT payload,
    // so zero-pad the tail.
    if (report_id == 0xA3 && payload_len < A3_USB_PAYLOAD_LEN && reqlen >= A3_USB_PAYLOAD_LEN) {
        memset(buf + payload_len, 0, A3_USB_PAYLOAD_LEN - payload_len);
        payload_len = A3_USB_PAYLOAD_LEN;
    }
    return payload_len;
}

// Feature 0x81: controller MAC, byte order reversed (LSB first). 6 bytes.
inline void feature_81(const uint8_t ctrl_mac[6], uint8_t *buf) {
    for (int i = 0; i < 6; i++) buf[i] = ctrl_mac[5 - i];
}

// Feature 0x12: controller MAC, 08 25 00, paired host MAC (both LSB first). 15 bytes.
inline void feature_12(const uint8_t ctrl_mac[6], const uint8_t host_mac[6], uint8_t *buf) {
    memset(buf, 0, 15);
    for (int i = 0; i < 6; i++) buf[i] = ctrl_mac[5 - i];
    buf[6] = 0x08;
    buf[7] = 0x25;
    buf[8] = 0x00;
    for (int i = 0; i < 6; i++) buf[9 + i] = host_mac[5 - i];
}

// ---------------------------------------------------------------------------
// Output: USB report 0x05 -> BT output report 0x11
// ---------------------------------------------------------------------------
// The payload ("flags byte first") is identical between USB 0x05 bytes 1..N
// and BT 0x11 bytes 3..N+2.
constexpr size_t OUT_PAYLOAD_LEN = 31;
constexpr size_t BT_OUTPUT_LEN = 78;      // 0x11 report: 74 data + 4 CRC
constexpr size_t BT_OUTPUT_MAX_PAYLOAD = 71;

// Flags byte (payload[0]).
constexpr uint8_t OUT_FLAG_RUMBLE = 0x01;
constexpr uint8_t OUT_FLAG_LED = 0x02;
constexpr uint8_t OUT_FLAG_FLASH = 0x04;
constexpr uint8_t OUT_FLAG_VOL_LEFT = 0x10;
constexpr uint8_t OUT_FLAG_VOL_RIGHT = 0x20;
constexpr uint8_t OUT_FLAG_VOL_MIC = 0x40;
constexpr uint8_t OUT_FLAG_VOL_SPEAKER = 0x80;
constexpr uint8_t OUT_FLAGS_VOLUME = 0xF0;

// Payload offsets.
constexpr size_t OUT_OFF_LED_R = 5;
constexpr size_t OUT_OFF_LED_G = 6;
constexpr size_t OUT_OFF_LED_B = 7;
constexpr size_t OUT_OFF_VOL_LEFT = 18;
constexpr size_t OUT_OFF_VOL_RIGHT = 19;
constexpr size_t OUT_OFF_VOL_MIC = 20;
constexpr size_t OUT_OFF_VOL_SPEAKER = 21;

// BT 0x11 header byte 2: bit7 EnableAudio, bit5 always set, bits 0-2 EnableMic.
constexpr uint8_t OUT_HDR2_BASE = 0x20;
constexpr uint8_t OUT_HDR2_MIC = 0x04;
constexpr uint8_t MIC_GAIN_MAX = 0x40;    // a real DS4 v2 runs its mic hot

// Copy a host USB 0x05 payload (after the report id) into a BT output payload.
// With lock_volume the volume-update flags are stripped, so game/host volume
// changes never reach the controller.
inline void usb_output_to_payload(const uint8_t *usb, uint16_t len, bool lock_volume,
                                  uint8_t payload[OUT_PAYLOAD_LEN]) {
    memset(payload, 0, OUT_PAYLOAD_LEN);
    if (len > OUT_PAYLOAD_LEN) len = OUT_PAYLOAD_LEN;
    memcpy(payload, usb, len);
    if (lock_volume) payload[0] &= static_cast<uint8_t>(~OUT_FLAGS_VOLUME);
}

// Headset L/R and built-in-speaker volume. The mic-volume flag stays CLEAR:
// ds4_enable_mic owns the mic gain, and setting it here (to 0) muted the
// headset mic on every host volume change.
inline void volume_payload(uint8_t left, uint8_t right, uint8_t speaker,
                           uint8_t payload[OUT_PAYLOAD_LEN]) {
    memset(payload, 0, OUT_PAYLOAD_LEN);
    payload[0] = OUT_FLAG_VOL_LEFT | OUT_FLAG_VOL_RIGHT | OUT_FLAG_VOL_SPEAKER;
    payload[OUT_OFF_VOL_LEFT] = left;
    payload[OUT_OFF_VOL_RIGHT] = right;
    payload[OUT_OFF_VOL_SPEAKER] = speaker;
}

inline uint8_t output_hdr2(bool mic_on) {
    return mic_on ? (OUT_HDR2_BASE | OUT_HDR2_MIC) : OUT_HDR2_BASE;
}

// Carries the mic gain with the enable: VolumeMic 0x00 has "special behaviour"
// (psdevwiki) and the enable was only seen to take effect on an output that
// also set volumes.
inline void mic_enable_payload(bool on, uint8_t payload[OUT_PAYLOAD_LEN]) {
    memset(payload, 0, OUT_PAYLOAD_LEN);
    payload[0] = OUT_FLAG_VOL_MIC;
    payload[OUT_OFF_VOL_MIC] = on ? MIC_GAIN_MAX : 0x00;
}

inline void led_payload(uint8_t r, uint8_t g, uint8_t b, uint8_t payload[OUT_PAYLOAD_LEN]) {
    memset(payload, 0, OUT_PAYLOAD_LEN);
    payload[0] = OUT_FLAG_LED;
    payload[OUT_OFF_LED_R] = r;
    payload[OUT_OFF_LED_G] = g;
    payload[OUT_OFF_LED_B] = b;
}

// BT output report 0x11 without the 0xA2 transport byte; the trailing 4 CRC
// bytes are left zero for bt_write() to fill.
inline void bt_output_report(uint8_t hdr2, const uint8_t *payload, uint16_t len,
                             uint8_t pkt[BT_OUTPUT_LEN]) {
    memset(pkt, 0, BT_OUTPUT_LEN);
    pkt[0] = 0x11;
    pkt[1] = 0xC0; // HID + CRC
    pkt[2] = hdr2;
    if (len > BT_OUTPUT_MAX_PAYLOAD) len = BT_OUTPUT_MAX_PAYLOAD;
    memcpy(pkt + 3, payload, len);
}

// ---------------------------------------------------------------------------
// Audio: speaker report 0x17 and headset mic (0x12..0x19)
// ---------------------------------------------------------------------------
constexpr uint8_t AUDIO_TARGET_SPEAKER = 0x02;
constexpr uint8_t AUDIO_TARGET_HEADSET = 0x24;

// speaker_select: 0 auto (follow the jack), 1 built-in, 2 headphone, 3 disable.
inline uint8_t audio_target(uint8_t speaker_select, bool headset) {
    return (speaker_select == 2 || (speaker_select == 0 && headset))
               ? AUDIO_TARGET_HEADSET
               : AUDIO_TARGET_SPEAKER;
}

// 0x17 header byte 2. Carries the EnableMic bits of the 0x11 header: the
// controller sends one mic report per output report, so speaker audio must
// keep the mic enabled or it stops streaming.
inline uint8_t audio_report_hdr2(uint8_t out_hdr2) {
    return 0xA0 | (out_hdr2 & 0x07);
}

// Mic audio: SBC 16 kHz mono, 16 blocks, 8 subbands, loudness, bitpool 29 ->
// 66-byte frames with header 9c 31 1d, 128 samples (8 ms) each.
constexpr size_t MIC_SBC_FRAME_LEN = 66;
constexpr size_t MIC_SBC_SCAN_FROM = 75;  // audio header start (data incl. the 0xA1 byte)
constexpr size_t MIC_PCM_SAMPLES = 128;

// Offset of the next mic SBC frame at or after `from` in a BT report `data`
// (incl. the 0xA1 byte, len incl. the 4 CRC bytes), or -1. Matches the full
// 3-byte frame header: a lone 0x9C syncword also occurs inside SBC payloads,
// and one misaligned frame wedged the decoder permanently.
DS4_INLINE int mic_next_sbc_frame(const uint8_t *data, uint16_t len, size_t from) {
    const int end = static_cast<int>(len) - BT_CRC_LEN; // frame must end before the CRC
    for (int i = static_cast<int>(from); i + static_cast<int>(MIC_SBC_FRAME_LEN) <= end; i++) {
        if (data[i] == 0x9C && data[i + 1] == 0x31 && data[i + 2] == 0x1D) return i;
    }
    return -1;
}

// btstack's bluedroid wrapper runs the SBC decoder with pcmStride 2, so a mono
// frame comes back with each sample in every other slot (while reporting 128 x
// 1 channel). Reading it linearly played half speed and dropped half a frame.
inline void mic_pcm_destride(const int16_t *in, int16_t *out) {
    for (size_t i = 0; i < MIC_PCM_SAMPLES; i++) out[i] = in[i * 2];
}

} // namespace ds4

#endif // DS4_BRIDGE_DS4_PROTO_H
