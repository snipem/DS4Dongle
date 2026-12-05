//
// Xbox 360 (XInput) USB function as a TinyUSB application class driver.
//
// TinyUSB has no XInput class, so this registers one through
// usbd_app_driver_get_cb(). App drivers are offered each interface before the
// built-in ones, which matters: the built-in vendor driver (enabled for the
// MS OS 2.0 request) would otherwise claim this class-0xFF interface.
//

#include "xinput.h"

#include <cstring>

#include "pico.h"
#include "tusb.h"
#include "device/usbd_pvt.h"

#include "bt.h"
#include "ds4_proto.h"
#include "wake.h"
#include "xinput_proto.h"

namespace {

// EP 0x81 IN like real hardware. The real pad's OUT is 0x01, which the audio
// speaker stream already uses, so OUT goes to 0x02 (EP2 IN is the mic; IN and
// OUT of one endpoint number are independent on the RP2040).
constexpr uint8_t EP_IN = 0x81;
constexpr uint8_t EP_OUT = 0x02;
constexpr uint8_t EP_SIZE = 32;
constexpr uint8_t OUT_INTERVAL = 8; // real pad; rumble/LED need no more

uint8_t ep_in = 0;
uint8_t ep_out = 0;
CFG_TUSB_MEM_ALIGN uint8_t in_buf[xinput::REPORT_LEN];
CFG_TUSB_MEM_ALIGN uint8_t out_buf[EP_SIZE];

// Last motor values / player forwarded over BT. Games often resend the same
// rumble every frame; only changes go to the controller, so the BT link keeps
// its bandwidth for the headset audio stream.
int16_t last_strong = -1, last_weak = -1;
uint8_t last_player = 0;

void handle_output(const uint8_t *pkt, uint16_t len) {
    uint8_t payload[ds4::OUT_PAYLOAD_LEN];
    if (xinput::rumble_payload(pkt, len, payload)) {
        const uint8_t strong = payload[xinput::DS4_OUT_OFF_RUMBLE_STRONG];
        const uint8_t weak = payload[xinput::DS4_OUT_OFF_RUMBLE_WEAK];
        if (strong == last_strong && weak == last_weak) return;
        last_strong = strong;
        last_weak = weak;
        ds4_output(payload, sizeof(payload));
        return;
    }
    // The lightbar starts Xbox green (usb.cpp, persona chosen) and takes the
    // player colour once the host assigns a slot on the LED ring.
    const uint8_t player = xinput::led_player(pkt, len);
    if (player && player != last_player) {
        last_player = player;
        uint8_t r, g, b;
        xinput::player_color(player, r, g, b);
        ds4_set_led(r, g, b);
    }
}

void arm_out(uint8_t rhport) {
    if (ep_out) usbd_edpt_xfer(rhport, ep_out, out_buf, sizeof(out_buf), false);
}

void drv_init() {}

bool drv_deinit() { return true; }

void drv_reset(uint8_t rhport) {
    (void) rhport;
    ep_in = ep_out = 0;
}

uint16_t drv_open(uint8_t rhport, tusb_desc_interface_t const *itf, uint16_t max_len) {
    TU_VERIFY(itf->bInterfaceClass == xinput::ITF_CLASS &&
              itf->bInterfaceSubClass == xinput::ITF_SUBCLASS &&
              itf->bInterfaceProtocol == xinput::ITF_PROTOCOL, 0);

    // Skip the vendor class descriptor (0x21) to the endpoints.
    uint8_t const *p = tu_desc_next(itf);
    uint8_t const *end = reinterpret_cast<uint8_t const *>(itf) + max_len;
    while (p < end && tu_desc_type(p) != TUSB_DESC_ENDPOINT && tu_desc_type(p) != TUSB_DESC_INTERFACE) {
        p = tu_desc_next(p);
    }
    TU_VERIFY(p < end, 0);
    TU_ASSERT(usbd_open_edpt_pair(rhport, p, itf->bNumEndpoints, TUSB_XFER_INTERRUPT, &ep_out, &ep_in), 0);
    for (uint8_t i = 0; i < itf->bNumEndpoints; i++) p = tu_desc_next(p);

    arm_out(rhport);
    return static_cast<uint16_t>(p - reinterpret_cast<uint8_t const *>(itf));
}

// No interface requests are needed by xusb22 / xpad: stall them (usbd answers
// GET/SET_INTERFACE itself).
bool drv_control_xfer(uint8_t rhport, uint8_t stage, tusb_control_request_t const *request) {
    (void) rhport;
    (void) stage;
    (void) request;
    return false;
}

bool drv_xfer(uint8_t rhport, uint8_t ep_addr, xfer_result_t result, uint32_t xferred_bytes) {
    if (ep_addr == ep_out) {
        if (result == XFER_RESULT_SUCCESS) handle_output(out_buf, static_cast<uint16_t>(xferred_bytes));
        arm_out(rhport);
    } else if (ep_addr == ep_in && result == XFER_RESULT_SUCCESS) {
        // The host read a gamepad report: it is alive (see wake.cpp).
        wake_on_host_read();
    }
    return true;
}

const usbd_class_driver_t driver = {
    .name = "XINPUT",
    .init = drv_init,
    .deinit = drv_deinit,
    .reset = drv_reset,
    .open = drv_open,
    .control_xfer_cb = drv_control_xfer,
    .xfer_cb = drv_xfer,
    .xfer_isr = nullptr,
    .sof = nullptr,
};

} // namespace

usbd_class_driver_t const *usbd_app_driver_get_cb(uint8_t *driver_count) {
    *driver_count = 1;
    return &driver;
}

void xinput_itf_descriptor(uint8_t *out, uint8_t itf, uint8_t in_interval) {
    const uint8_t desc[XINPUT_ITF_DESC_LEN] = {
        // Interface: vendor class 0xFF / 0x5D / 0x01 (Xbox 360 gamepad)
        0x09, TUSB_DESC_INTERFACE, itf, 0x00, 0x02,
        xinput::ITF_CLASS, xinput::ITF_SUBCLASS, xinput::ITF_PROTOCOL, 0x00,
        // Vendor descriptor 0x21, as on the real pad (names the two endpoints)
        0x11, 0x21, 0x00, 0x01, 0x01, 0x25, EP_IN, 0x14, 0x00, 0x00, 0x00, 0x00,
        0x13, EP_OUT, 0x08, 0x00, 0x00,
        // EP IN
        0x07, TUSB_DESC_ENDPOINT, EP_IN, TUSB_XFER_INTERRUPT, EP_SIZE, 0x00, in_interval,
        // EP OUT
        0x07, TUSB_DESC_ENDPOINT, EP_OUT, TUSB_XFER_INTERRUPT, EP_SIZE, 0x00, OUT_INTERVAL,
    };
    memcpy(out, desc, sizeof(desc));
}

bool __not_in_flash_func(xinput_ready)() {
    return ep_in && tud_mounted() && !tud_suspended() && !usbd_edpt_busy(0, ep_in);
}

bool __not_in_flash_func(xinput_send_state)(const uint8_t *ds4_state) {
    if (!xinput_ready()) return false;
    if (!usbd_edpt_claim(0, ep_in)) return false;
    xinput::report_from_ds4(ds4_state, in_buf);
    return usbd_edpt_xfer(0, ep_in, in_buf, sizeof(in_buf), false);
}

void xinput_reset_output() {
    last_strong = last_weak = -1;
    last_player = 0;
}
