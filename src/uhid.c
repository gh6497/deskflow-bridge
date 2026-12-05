/* scrcpy control_msg.c / UhidManager.java: CREATE(12), INPUT(13), DESTROY(14).
 * No SDK input injection: send the bridge's original keyboard/tablet reports.
 * SPDX-License-Identifier: Apache-2.0 */
#include "uhid.h"
#include <string.h>

/* Generic Desktop / System Control / System Wake Up -> Linux KEY_WAKEUP (143)
 * -> Android KEYCODE_WAKEUP. scrcpy uses BUS_VIRTUAL, so Android does not apply
 * the external-keyboard wake policy to ordinary keys or pointer movement. */
static const uint8_t WAKE_REPORT_DESC[] = {
    0x05, 0x01,       /* Usage Page (Generic Desktop) */
    0x09, 0x80,       /* Usage (System Control) */
    0xa1, 0x01,       /* Collection (Application) */
    0x15, 0x00,       /* Logical Minimum (0) */
    0x25, 0x01,       /* Logical Maximum (1) */
    0x09, 0x83,       /* Usage (System Wake Up) */
    0x75, 0x01,       /* Report Size (1) */
    0x95, 0x01,       /* Report Count (1) */
    0x81, 0x02,       /* Input (Data, Variable, Absolute) */
    0x75, 0x07,       /* Report Size (7) */
    0x95, 0x01,       /* Report Count (1) */
    0x81, 0x03,       /* Input (Constant) */
    0xc0,            /* End Collection */
};

#define UHID_MOUSE_STARTUP_MS 40

static bool deferred_mouse(const struct otg_uhid *hid)
{
    return hid->mouse_mode == OTG_MOUSE_ABSOLUTE_MOUSE || hid->mouse_mode == OTG_MOUSE_ABSOLUTE_TOUCH;
}

static void put16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)(value >> 8); p[1] = (uint8_t)value;
}

static bool create_device(struct otg_uhid *hid, uint16_t id, const char *name,
                          const uint8_t *desc, uint16_t size)
{
    if (id < 1 || id > OTG_HID_ID_TOUCH || !desc || !size || size > 4096 ||
        (hid->registered & (1U << id))) return false;
    size_t length = strlen(name);
    uint8_t message[10 + 127 + 4096] = {12};
    put16(message + 1, id);
    /* Distinct generic products keep Android from grouping the temporary
     * mouse with the keyboard, which would keep its cursor alive on removal. */
    const bool temporary_mouse = id == AOA_HID_ID_MOUSE && deferred_mouse(hid);
    put16(message + 3, 0);
    put16(message + 5, temporary_mouse ? 1 : id == OTG_HID_ID_TOUCH ? 2 : 0);
    message[7] = (uint8_t)length;
    memcpy(message + 8, name, length);
    put16(message + 8 + length, size);
    memcpy(message + 10 + length, desc, size);
    if (otg_control_channel_send_then_hold(hid->channel, message, 10 + length + size,
                                          temporary_mouse ? UHID_MOUSE_STARTUP_MS : 0)) return false;
    if (temporary_mouse) memset(hid->pointer_state, 0, sizeof(hid->pointer_state));
    hid->registered |= 1U << id;
    return true;
}

static bool register_report(void *ctx, uint16_t id, const uint8_t *desc, uint16_t size)
{
    struct otg_uhid *hid = ctx;
    if (id == OTG_HID_ID_TOUCH && hid->mouse_mode == OTG_MOUSE_ABSOLUTE_TOUCH)
        return create_device(hid, id, "Deskflow UHID touch", desc, size);
    if (id != AOA_HID_ID_KEYBOARD && id != AOA_HID_ID_MOUSE) return false;
    const char *name = id == AOA_HID_ID_KEYBOARD ? "Deskflow UHID keyboard" : "Deskflow UHID pointer";
    if (id == AOA_HID_ID_MOUSE && deferred_mouse(hid)) {
        if (!desc || !size || size > sizeof(hid->deferred_mouse_desc) || hid->deferred_mouse_size)
            return false;
        memcpy(hid->deferred_mouse_desc, desc, size);
        hid->deferred_mouse_size = size;
    } else if (!create_device(hid, id, name, desc, size)) {
        return false;
    }
    return id != AOA_HID_ID_MOUSE || create_device(hid, OTG_UHID_ID_WAKE,
        "Deskflow UHID wake", WAKE_REPORT_DESC, sizeof(WAKE_REPORT_DESC));
}

static bool destroy_device(struct otg_uhid *hid, uint16_t id)
{
    uint8_t msg[3] = {14};
    put16(msg + 1, id);
    hid->registered &= ~(1U << id);
    return otg_control_channel_send(hid->channel, msg, sizeof(msg)) == 0;
}

static bool send_report(void *ctx, uint16_t id, const uint8_t *data, uint16_t size)
{
    struct otg_uhid *hid = ctx;
    if (id < 1 || id > OTG_HID_ID_TOUCH || !data || !size || size > 4096) return false;
    const bool temporary_mouse = id == AOA_HID_ID_MOUSE && deferred_mouse(hid);
    const bool in_range = (data[0] & 0x02) != 0;
    if (!(hid->registered & (1U << id))) {
        if (!temporary_mouse) return false;
        if (!in_range) return true;
        if (!create_device(hid, id, "Deskflow UHID pointer", hid->deferred_mouse_desc,
                           hid->deferred_mouse_size)) return false;
    }
    /* A motion sample can replace another only while the buttons, range or
     * active touch contact are unchanged. Keep the first report of each state. */
    bool motion = false;
    if (temporary_mouse && size == AOA_ABSOLUTE_MOUSE_REPORT_SIZE) {
        motion = in_range && !data[OTG_POINTER_WHEEL_OFFSET] &&
                 !data[OTG_POINTER_PAN_OFFSET] &&
                 !memcmp(hid->pointer_state, data, sizeof(hid->pointer_state));
        memcpy(hid->pointer_state, data, sizeof(hid->pointer_state));
    } else if (id == OTG_HID_ID_TOUCH && size == OTG_TOUCH_REPORT_SIZE) {
        /* The bridge's touch report uses a single contact with ID 0. */
        const bool down = data[0] == 1 && data[1] == 1 && data[2] == 0 && data[7] == 1;
        motion = down && hid->touch_down;
        hid->touch_down = down;
    }
    uint8_t message[5 + 4096] = {13};
    put16(message + 1, id); put16(message + 3, size);
    memcpy(message + 5, data, size);
    if (motion) return otg_control_channel_send_latest(hid->channel, message, 5 + size, id) == 0;
    return otg_control_channel_send(hid->channel, message, 5 + size) == 0;
}

static bool end_pointer(void *ctx)
{
    struct otg_uhid *hid = ctx;
    /* A range change can also refresh hover during the same screen visit. */
    return !deferred_mouse(hid) || !(hid->registered & (1U << AOA_HID_ID_MOUSE)) ||
           destroy_device(hid, AOA_HID_ID_MOUSE);
}

static bool poll_transport(void *ctx)
{
    struct otg_uhid *hid = ctx;
    /* Main owns the reader and dispatches clipboard/LED messages together. */
    return otg_control_channel_flush(hid->channel) == 0;
}

static bool ready(void *ctx)
{
    struct otg_uhid *hid = ctx;
    unsigned required = (1U << AOA_HID_ID_KEYBOARD) | (1U << OTG_UHID_ID_WAKE);
    if (hid->mouse_mode == OTG_MOUSE_ABSOLUTE_TOUCH) required |= 1U << OTG_HID_ID_TOUCH;
    if (!deferred_mouse(hid)) required |= 1U << AOA_HID_ID_MOUSE;
    return hid->channel->ready && (hid->registered & required) == required &&
           (!deferred_mouse(hid) || hid->deferred_mouse_size);
}

static void close_transport(void *ctx)
{
    struct otg_uhid *hid = ctx;
    /* Bridge leave ends the pointer range; AOA unregister/BLE close have
     * their own keyboard release. Do the same explicitly before UHID destroy,
     * even if Deskflow disconnected while a key was held outside the screen. */
    if (hid->registered & (1U << 1)) {
        const uint8_t released[8] = {0};
        (void)send_report(hid, 1, released, sizeof(released));
    }
    if (hid->registered & (1U << OTG_UHID_ID_WAKE)) {
        const uint8_t released = 0;
        (void)send_report(hid, OTG_UHID_ID_WAKE, &released, sizeof(released));
    }
    /* A live contact is released by bridge leave before closing the transport. */
    for (uint16_t id = 1; id <= OTG_HID_ID_TOUCH; ++id) {
        if (!(hid->registered & (1U << id))) continue;
        (void)destroy_device(hid, id);
    }
    hid->registered = 0;
    /* Session stop drains pending releases/destroys with a bounded deadline,
     * then closes the socket. Server EOF also destroys all UHID devices. */
}

void otg_uhid_init(struct otg_uhid *hid, struct otg_clipboard_channel *channel,
                   enum otg_mouse_mode mouse_mode)
{
    memset(hid, 0, sizeof(*hid));
    hid->channel = channel;
    hid->mouse_mode = mouse_mode;
    channel->shared_uhid = true;
}

bool otg_uhid_wake(struct otg_uhid *hid)
{
    if (!hid || !hid->channel || !ready(hid)) return false;
    const uint8_t pressed = 1, released = 0;
    return send_report(hid, OTG_UHID_ID_WAKE, &pressed, sizeof(pressed)) &&
           send_report(hid, OTG_UHID_ID_WAKE, &released, sizeof(released));
}

const struct otg_hid_transport_ops *otg_uhid_ops(void)
{
    static const struct otg_hid_transport_ops ops = {
        register_report, send_report, poll_transport, ready, close_transport, NULL, end_pointer
    };
    return &ops;
}
