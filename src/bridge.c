/*
 * bridge.c - see bridge.h.
 *
 * The keyboard and relative mouse descriptors below are copied verbatim (with
 * permission, Apache-2.0) from scrcpy:
 *   - app/src/hid/hid_keyboard.c  (SC_HID_KEYBOARD_REPORT_DESC and report layout)
 *   - app/src/hid/hid_mouse.c     (SC_HID_MOUSE_REPORT_DESC and report layout)
 * The absolute tablet follows Android's TouchInputMapper::dispatchPointerStylus
 * and Linux drivers/hid/hid-input.c (Digitizer + Tip Switch + In Range).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "bridge.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

#include "keymap.h"

#define LOG_ERR(...)  fprintf(stderr, "ERROR: " __VA_ARGS__)
#define LOG_WARN(...) fprintf(stderr, "WARN:  " __VA_ARGS__)
#define LOG_DBG(...)  fprintf(stderr, "DEBUG: " __VA_ARGS__)

#define HID_KEYBOARD_MAX_KEYS 6
#define HID_ABSOLUTE_MAX 32767
#define MOUSE_SENSITIVITY_MAX 10.0

/* Deskflow wheel deltas are in units of 120 per notch (PlatformScreen.h
 * s_scrollDelta), matching the Windows WHEEL_DELTA convention. */
#define WHEEL_DELTA 120
#define UNLOCK_WAKE_DELAY_MS 800
#define UNLOCK_SWIPE_STEPS 12
#define UNLOCK_SWIPE_INTERVAL_MS 10
#define UNLOCK_PIN_DELAY_MS 500
/* Keep the gesture close to the original click-to-swipe latency, while using
 * twice as many points to avoid the visibly coarse 12-point trajectory. */
#define SIDE_SWIPE_STEPS 24
#define SIDE_SWIPE_INTERVAL_MS 4
#define SIDE_SWIPE_DISTANCE_DEFAULT_PERCENT 17

enum {
    UNLOCK_PHASE_NONE,
    UNLOCK_PHASE_WAIT_PROMPT,
    UNLOCK_PHASE_SWIPE,
    UNLOCK_PHASE_WAIT_PIN,
};

static void side_swipe_tick(struct otg_bridge *b);

#ifndef OTG_NO_AOA
static bool usb_register_report(void *ctx, uint16_t id, const uint8_t *desc,
                                uint16_t size)
{
    return aoa_hid_register(ctx, id, desc, size);
}

static bool usb_send(void *ctx, uint16_t id, const uint8_t *data, uint16_t size)
{
    return aoa_hid_send(ctx, id, data, size);
}

static bool usb_poll(void *ctx)
{
    return aoa_hid_poll(ctx);
}

static bool usb_ready(void *ctx)
{
    return !aoa_hid_is_disconnected(ctx);
}

static void usb_close(void *ctx)
{
    aoa_hid_destroy(ctx);
}

static const char *usb_identity(void *ctx)
{
    (void)ctx;
    return NULL;
}

static const struct otg_hid_transport_ops USB_TRANSPORT = {
    .register_report = usb_register_report,
    .send = usb_send,
    .poll = usb_poll,
    .ready = usb_ready,
    .close = usb_close,
    .identity = usb_identity,
    .wide_relative = false,
};
#endif

/* scrcpy SC_HID_KEYBOARD_REPORT_DESC (8-byte report: 1 modifier + 1 reserved
 * + 6 key slots). Keep the F13..F24 range for keyboard compatibility and
 * existing BLE descriptor caches. */
static const uint8_t KEYBOARD_REPORT_DESC_FULL[] = {
    0x05, 0x01,       /* Usage Page (Generic Desktop) */
    0x09, 0x06,       /* Usage (Keyboard) */
    0xA1, 0x01,       /* Collection (Application) */
    0x05, 0x07,       /* Usage Page (Key Codes) */
    0x19, 0xE0,       /* Usage Minimum (224) */
    0x29, 0xE7,       /* Usage Maximum (231) */
    0x15, 0x00,       /* Logical Minimum (0) */
    0x25, 0x01,       /* Logical Maximum (1) */
    0x75, 0x01,       /* Report Size (1) */
    0x95, 0x08,       /* Report Count (8) */
    0x81, 0x02,       /* Input (Data, Variable, Absolute): modifiers */
    0x75, 0x08,       /* Report Size (8) */
    0x95, 0x01,       /* Report Count (1) */
    0x81, 0x01,       /* Input (Constant): reserved byte */
    0x05, 0x08,       /* Usage Page (LEDs) */
    0x19, 0x01,       /* Usage Minimum (1) */
    0x29, 0x05,       /* Usage Maximum (5) */
    0x75, 0x01,       /* Report Size (1) */
    0x95, 0x05,       /* Report Count (5) */
    0x91, 0x02,       /* Output (Data, Variable, Absolute): LEDs */
    0x75, 0x03,       /* Report Size (3) */
    0x95, 0x01,       /* Report Count (1) */
    0x91, 0x01,       /* Output (Constant): LED padding */
    0x05, 0x07,       /* Usage Page (Key Codes) */
    0x19, 0x00,       /* Usage Minimum (0) */
    0x29, 0x73,       /* Usage Maximum (115) */
    0x15, 0x00,       /* Logical Minimum (0) */
    0x25, 0x73,       /* Logical Maximum (115) */
    0x75, 0x08,       /* Report Size (8) */
    0x95, 0x06,       /* Report Count (6) */
    0x81, 0x00,       /* Input (Data, Array): keys */
    0xC0              /* End Collection */
};

/* scrcpy SC_HID_MOUSE_REPORT_DESC (5-byte report: buttons + X + Y + wheel +
 * horizontal scroll). */
static const uint8_t MOUSE_REPORT_DESC[] = {
    0x05, 0x01,       /* Usage Page (Generic Desktop) */
    0x09, 0x02,       /* Usage (Mouse) */
    0xA1, 0x01,       /* Collection (Application) */
    0x09, 0x01,       /* Usage (Pointer) */
    0xA1, 0x00,       /* Collection (Physical) */
    0x05, 0x09,       /* Usage Page (Buttons) */
    0x19, 0x01,       /* Usage Minimum (1) */
    0x29, 0x07,       /* Usage Maximum (7, including Back) */
    0x15, 0x00,       /* Logical Minimum (0) */
    0x25, 0x01,       /* Logical Maximum (1) */
    0x95, 0x07,       /* Report Count (7) */
    0x75, 0x01,       /* Report Size (1) */
    0x81, 0x02,       /* Input (Data, Variable, Absolute): buttons */
    0x95, 0x01,       /* Report Count (1) */
    0x75, 0x01,       /* Report Size (1) */
    0x81, 0x01,       /* Input (Constant): padding */
    0x05, 0x01,       /* Usage Page (Generic Desktop) */
    0x09, 0x30,       /* Usage (X) */
    0x09, 0x31,       /* Usage (Y) */
    0x09, 0x38,       /* Usage (Wheel) */
    0x15, 0x81,       /* Logical Minimum (-127) */
    0x25, 0x7F,       /* Logical Maximum (127) */
    0x75, 0x08,       /* Report Size (8) */
    0x95, 0x03,       /* Report Count (3) */
    0x81, 0x06,       /* Input (Data, Variable, Relative): X, Y, Wheel */
    0x05, 0x0C,       /* Usage Page (Consumer Page) */
    0x0A, 0x38, 0x02, /* Usage (AC Pan) */
    0x15, 0x81,       /* Logical Minimum (-127) */
    0x25, 0x7F,       /* Logical Maximum (127) */
    0x75, 0x08,       /* Report Size (8) */
    0x95, 0x01,       /* Report Count (1) */
    0x81, 0x06,       /* Input (Data, Variable, Relative): AC Pan */
    0xC0,             /* End Collection (Physical) */
    0xC0              /* End Collection (Application) */
};

/* UHID relative mouse report. The bridge keeps the logical report layout
 * compatible with scrcpy, while UHID gets 16-bit X/Y to avoid splitting a
 * compensated move into many acceleration samples. */
static const uint8_t WIDE_MOUSE_REPORT_DESC[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01,
    0x09, 0x01, 0xA1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x07,
    0x15, 0x00, 0x25, 0x01, 0x95, 0x07, 0x75, 0x01, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x01, 0x81, 0x01,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31,
    0x16, 0x01, 0x80, 0x26, 0xFF, 0x7F,
    0x75, 0x10, 0x95, 0x02, 0x81, 0x06,
    0x09, 0x38, 0x15, 0x81, 0x25, 0x7F,
    0x75, 0x08, 0x95, 0x01, 0x81, 0x06,
    0x05, 0x0C, 0x0A, 0x38, 0x02, 0x15, 0x81, 0x25, 0x7F,
    0x75, 0x08, 0x95, 0x01, 0x81, 0x06,
    0xC0, 0xC0,
};

/*
 * Absolute pointer: flags + buttons + uint16 LE X/Y + two constant bytes +
 * wheel + pan. A Digitizer application makes Android use TouchInputMapper for
 * absolute coordinates. The two constant bytes keep the report size shared
 * with the BLE and UHID transport layout without declaring relative X/Y.
 * Keep Stylus as the default for older Android versions. The opt-in Puck
 * variant uses the mouse tool while retaining the same absolute axes.
 * Buttons live in the Pointer physical collection so Linux
 * maps them to BTN_LEFT/RIGHT/etc., on the SAME input device as the axes.
 */
static const uint8_t ABSOLUTE_MOUSE_REPORT_DESC[] = {
    0x05, 0x0D,       /* Usage Page (Digitizers) */
    0x09, 0x01,       /* Usage (Digitizer) */
    0xA1, 0x01,       /* Collection (Application) */
    0x09, 0x20,       /* Usage (Stylus) */
    0xA1, 0x00,       /* Collection (Physical) */
    0x09, 0x42,       /* Usage (Tip Switch) */
    0x09, 0x32,       /* Usage (In Range) */
    0x15, 0x00,       /* Logical Minimum (0) */
    0x25, 0x01,       /* Logical Maximum (1) */
    0x75, 0x01,       /* Report Size (1) */
    0x95, 0x02,       /* Report Count (2) */
    0x81, 0x02,       /* Input (Data, Variable, Absolute) */
    0x75, 0x06,       /* Report Size (6) */
    0x95, 0x01,       /* Report Count (1) */
    0x81, 0x01,       /* Input (Constant): padding */
    0x05, 0x01,       /* Usage Page (Generic Desktop) */
    0x09, 0x01,       /* Usage (Pointer) */
    0xA1, 0x00,       /* Collection (Physical) */
    0x05, 0x09,       /* Usage Page (Buttons) */
    0x19, 0x01,       /* Usage Minimum (1) */
    0x29, 0x05,       /* Usage Maximum (5) */
    0x15, 0x00,       /* Logical Minimum (0) */
    0x25, 0x01,       /* Logical Maximum (1) */
    0x75, 0x01,       /* Report Size (1) */
    0x95, 0x05,       /* Report Count (5) */
    0x81, 0x02,       /* Input (Data, Variable, Absolute): buttons */
    0x75, 0x03,       /* Report Size (3) */
    0x95, 0x01,       /* Report Count (1) */
    0x81, 0x01,       /* Input (Constant): padding */
    0x05, 0x01,       /* Usage Page (Generic Desktop) */
    0x09, 0x30,       /* Usage (X) */
    0x09, 0x31,       /* Usage (Y) */
    0x15, 0x00,       /* Logical Minimum (0) */
    0x26, 0xFF, 0x7F, /* Logical Maximum (32767) */
    0x75, 0x10,       /* Report Size (16) */
    0x95, 0x02,       /* Report Count (2) */
    0x81, 0x02,       /* Input (Data, Variable, Absolute): X/Y */
    0x75, 0x08,       /* Report Size (8) */
    0x95, 0x02,       /* Report Count (2) */
    0x81, 0x01,       /* Input (Constant): shared-layout padding */
    0x09, 0x38,       /* Usage (Wheel) */
    0x15, 0x81,       /* Logical Minimum (-127) */
    0x25, 0x7F,       /* Logical Maximum (127) */
    0x75, 0x08,       /* Report Size (8) */
    0x95, 0x01,       /* Report Count (1) */
    0x81, 0x06,       /* Input (Data, Variable, Relative): wheel */
    0x05, 0x0C,       /* Usage Page (Consumer) */
    0x0A, 0x38, 0x02, /* Usage (AC Pan) */
    0x81, 0x06,       /* Input (Data, Variable, Relative): pan */
    0xC0, 0xC0, 0xC0  /* End Pointer, Stylus, Application */
};

/* Single contact with Contact ID and Contact Count so Linux binds hid-multitouch
 * and advertises INPUT_PROP_DIRECT. This is separate from the hover device. */
static const uint8_t TOUCH_REPORT_DESC[] = {
    0x05, 0x0D, 0x09, 0x04, 0xA1, 0x01, 0x85, 0x01, /* Touch Screen, report 1 */
    0x09, 0x22, 0xA1, 0x02,                         /* Finger */
    0x09, 0x42, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x01, 0x81, 0x02,
    0x75, 0x07, 0x95, 0x01, 0x81, 0x03,             /* Tip Switch + padding */
    0x09, 0x51, 0x15, 0x00, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x00, 0x26, 0xFF, 0x7F,
    0x75, 0x10, 0x95, 0x02, 0x81, 0x02, 0xC0,       /* Absolute X/Y, end Finger */
    0x05, 0x0D, 0x09, 0x54, 0x15, 0x00, 0x25, 0x01, 0x75, 0x08,
    0x95, 0x01, 0x81, 0x02, 0xC0,                   /* Contact Count */
};

static bool register_mouse_report(struct otg_bridge *b)
{
    if (b->mouse_mode == OTG_MOUSE_RELATIVE) {
        return b->transport_ops->register_report(b->transport_ctx, AOA_HID_ID_MOUSE,
            b->transport_ops->wide_relative ? WIDE_MOUSE_REPORT_DESC : MOUSE_REPORT_DESC,
            b->transport_ops->wide_relative ? sizeof(WIDE_MOUSE_REPORT_DESC) :
                                              sizeof(MOUSE_REPORT_DESC));
    }
    if (b->mouse_mode == OTG_MOUSE_ABSOLUTE) {
        return b->transport_ops->register_report(b->transport_ctx, AOA_HID_ID_MOUSE,
            ABSOLUTE_MOUSE_REPORT_DESC, sizeof(ABSOLUTE_MOUSE_REPORT_DESC));
    }
    uint8_t desc[sizeof(ABSOLUTE_MOUSE_REPORT_DESC)];
    memcpy(desc, ABSOLUTE_MOUSE_REPORT_DESC, sizeof(desc));
    /* The Android profile selects the tool before HID registration. */
    if (b->android_features.hover_tool == OTG_ANDROID_HOVER_PUCK)
        desc[7] = 0x21;
    if (!b->transport_ops->register_report(b->transport_ctx, AOA_HID_ID_MOUSE,
                                           desc, sizeof(desc))) return false;
    return b->mouse_mode != OTG_MOUSE_ABSOLUTE_TOUCH ||
        b->transport_ops->register_report(b->transport_ctx, OTG_HID_ID_TOUCH,
                                         TOUCH_REPORT_DESC, sizeof(TOUCH_REPORT_DESC));
}

static int32_t clamp_position(int32_t value, int32_t size)
{
    if (value < 0) {
        return 0;
    }
    if (value >= size) {
        return size - 1;
    }
    return value;
}

static uint16_t absolute_axis(int32_t value, int32_t extent)
{
    if (extent <= 1) {
        return 0;
    }
    return (uint16_t)((int64_t)clamp_position(value, extent) * HID_ABSOLUTE_MAX /
                      (extent - 1));
}

static int32_t rescale_position(int32_t value, int32_t old_size, int32_t new_size)
{
    if (old_size <= 1 || new_size <= 1) return 0;
    return (int32_t)((int64_t)value * (new_size - 1) / (old_size - 1));
}

/* Keep fractional motion between reports.  Deskflow coordinates are integral,
 * but a 1.5x setting must not round every one-pixel move in the same direction. */
static int32_t scale_motion(struct otg_bridge *b, int32_t delta, double *residual)
{
    if (b->mouse_mode == OTG_MOUSE_RELATIVE ||
        b->sensitivity_multiplier == 1.0) {
        return delta;
    }
    const double scaled = (double)delta * b->sensitivity_multiplier + *residual;
    const int32_t result = (int32_t)scaled; /* truncates toward zero */
    *residual = scaled - (double)result;
    return result;
}

static void move_phone_pointer(struct otg_bridge *b, int32_t dx, int32_t dy)
{
    dx = scale_motion(b, dx, &b->motion_residual_x);
    dy = scale_motion(b, dy, &b->motion_residual_y);
    b->mouse_x = clamp_position(b->mouse_x + dx, b->screen_w);
    b->mouse_y = clamp_position(b->mouse_y + dy, b->screen_h);
}

/* While a synthetic gesture owns the HID reports, keep the latest Deskflow
 * position and the corresponding phone position for hand-off afterwards. */
static void update_saved_motion(struct otg_bridge *b,
                                int32_t *saved_x, int32_t *saved_y,
                                int32_t *saved_mouse_x, int32_t *saved_mouse_y,
                                int32_t x, int32_t y)
{
    int32_t dx = x - *saved_x;
    int32_t dy = y - *saved_y;
    *saved_x = x;
    *saved_y = y;
    dx = scale_motion(b, dx, &b->motion_residual_x);
    dy = scale_motion(b, dy, &b->motion_residual_y);
    *saved_mouse_x = clamp_position(*saved_mouse_x + dx, b->screen_w);
    *saved_mouse_y = clamp_position(*saved_mouse_y + dy, b->screen_h);
}

static int8_t clamp_i8(int32_t v)
{
    if (v > 127) {
        return 127;
    }
    if (v < -127) {
        return -127;
    }
    return (int8_t)v;
}

static uint64_t bridge_now_ns(void)
{
#ifdef _WIN32
    return (uint64_t)GetTickCount64() * 1000000ULL;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
#endif
}

static void bridge_sleep_ms(unsigned milliseconds)
{
#ifdef _WIN32
    Sleep(milliseconds);
#else
    struct timespec delay = {
        .tv_sec = (time_t)(milliseconds / 1000),
        .tv_nsec = (long)(milliseconds % 1000) * 1000000L,
    };
    while (nanosleep(&delay, &delay) != 0) {}
#endif
}

/* Build and send the full keyboard report (mirrors
 * sc_hid_keyboard_generate_input_from_key). */
static bool send_keyboard_report_with_mods(struct otg_bridge *b, uint8_t mods, int usage)
{
    if (!b->transport_ops->ready(b->transport_ctx)) {
        return false;
    }
    uint8_t report[AOA_KEYBOARD_REPORT_SIZE];
    memset(report, 0, sizeof(report));

    report[0] = mods;
    report[1] = 0; /* reserved */

    int n = 0;
    bool phantom = false;
    for (size_t i = 0; i < sizeof(b->keys); ++i) {
        if (b->keys[i] || (int)i == usage) {
            if (n >= HID_KEYBOARD_MAX_KEYS) {
                phantom = true;
                break;
            }
            report[2 + n] = (uint8_t)i;
            ++n;
        }
    }
    if (phantom) {
        /* rollover / phantom state */
        for (int i = 0; i < HID_KEYBOARD_MAX_KEYS; ++i) {
            report[2 + i] = 0x01;
        }
    }

    if (!b->transport_ops->send(b->transport_ctx, AOA_HID_ID_KEYBOARD, report,
                                sizeof(report))) {
        LOG_WARN("failed to send keyboard report\n");
        return false;
    }
    return true;
}

static bool send_keyboard_report_with_shortcut(struct otg_bridge *b, uint8_t mods, int usage)
{
    return send_keyboard_report_with_mods(b, b->hid_mods | mods, usage);
}

static void send_keyboard_report(struct otg_bridge *b)
{
    (void)send_keyboard_report_with_shortcut(b, 0, -1);
}

static uint64_t bridge_now_ms(void)
{
#ifdef _WIN32
    return (uint64_t)GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000U + (uint64_t)ts.tv_nsec / 1000000U;
#endif
}

static void send_key_tap(struct otg_bridge *b, int usage)
{
    if (send_keyboard_report_with_shortcut(b, 0, usage))
        (void)send_keyboard_report_with_shortcut(b, 0, -1);
}

static int pin_digit_usage(char digit)
{
    if (digit >= '1' && digit <= '9') return HID_KEY_1 + (digit - '1');
    if (digit == '0') return HID_KEY_0;
    return -1;
}

/* One click produces one complete system shortcut, never a held/repeating
 * Enter/Backspace or a Meta modifier applied to later typing. Compose reports
 * without changing physical keyboard state, including a physically held Meta.
 * Release the shortcut key before synthetic Meta, even after a send failure. */
static void send_navigation_shortcut(struct otg_bridge *b, uint8_t usage)
{
    unsigned count = 0;
    for (size_t i = 0; i < sizeof(b->keys); ++i) count += b->keys[i] != 0;
    if (b->keys[usage] || count >= HID_KEYBOARD_MAX_KEYS) {
        LOG_WARN("navigation shortcut skipped: key already held or keyboard full\n");
        return;
    }
    if (send_keyboard_report_with_shortcut(b, HID_MOD_LGUI, -1)) {
        (void)send_keyboard_report_with_shortcut(b, HID_MOD_LGUI, usage);
    }
    (void)send_keyboard_report_with_shortcut(b, HID_MOD_LGUI, -1);
    send_keyboard_report(b);
}

static bool send_relative_mouse_report(struct otg_bridge *b, uint8_t buttons,
                                       int32_t dx, int32_t dy, int8_t vscroll,
                                       int8_t hscroll)
{
    if (!b->transport_ops->ready(b->transport_ctx)) {
        return false;
    }
    uint8_t report[OTG_WIDE_MOUSE_REPORT_SIZE];
    uint16_t size;
    if (b->transport_ops->wide_relative) {
        if (dx > INT16_MAX) dx = INT16_MAX;
        if (dx < -INT16_MAX) dx = -INT16_MAX;
        if (dy > INT16_MAX) dy = INT16_MAX;
        if (dy < -INT16_MAX) dy = -INT16_MAX;
        report[0] = buttons;
        report[1] = (uint8_t)dx;
        report[2] = (uint8_t)(dx >> 8);
        report[3] = (uint8_t)dy;
        report[4] = (uint8_t)(dy >> 8);
        report[5] = (uint8_t)vscroll;
        report[6] = (uint8_t)hscroll;
        size = OTG_WIDE_MOUSE_REPORT_SIZE;
    } else {
        report[0] = buttons;
        report[1] = (uint8_t)clamp_i8(dx);
        report[2] = (uint8_t)clamp_i8(dy);
        report[3] = (uint8_t)vscroll;
        report[4] = (uint8_t)hscroll;
        size = AOA_MOUSE_REPORT_SIZE;
    }
    if (!b->transport_ops->send(b->transport_ctx, AOA_HID_ID_MOUSE, report, size)) {
        LOG_WARN("failed to send mouse report\n");
        return false;
    }
    return true;
}

/* Every absolute report is self-contained, including clicks and wheel events.
 * A lost move therefore cannot leave the next click at an old location. */
static void send_mouse_state_with_touch_hover(struct otg_bridge *b, int8_t vs, int8_t hs,
                                              bool restore_hover)
{
    if (!b->transport_ops->ready(b->transport_ctx)) {
        return;
    }
    if (b->mouse_mode == OTG_MOUSE_RELATIVE) {
        (void)send_relative_mouse_report(b, b->mouse_buttons, 0, 0, vs, hs);
        return;
    }

    /* Modern Android absolute pointers use a common scale based on the long
     * edge. The older stylus mapper scales each axis separately. Touch reports
     * below always use the phone's physical axes; this flag controls only the
     * accompanying pointer report, which has a different Android mapper. */
    const int32_t long_edge = b->screen_w > b->screen_h ? b->screen_w : b->screen_h;
    const bool per_axis = b->android_features.axis_mapping == OTG_ANDROID_AXIS_PER_AXIS;
    const int32_t width = per_axis ? b->screen_w : long_edge;
    const int32_t height = per_axis ? b->screen_h : long_edge;
    uint16_t x = absolute_axis(b->mouse_x, width);
    uint16_t y = absolute_axis(b->mouse_y, height);
    uint8_t buttons = b->active ? b->mouse_buttons : 0;
    bool touch_released = false;
    if (b->mouse_mode == OTG_MOUSE_ABSOLUTE_TOUCH) {
        bool down = (buttons & 1) != 0;
        buttons &= (uint8_t)~1;
        if (down || b->touch_down) {
            uint16_t tx = absolute_axis(b->mouse_x, b->screen_w);
            uint16_t ty = absolute_axis(b->mouse_y, b->screen_h);
            /* A direct touchscreen reports coordinates in the natural display orientation. */
            const uint16_t screen_x = tx;
            switch (b->touch_rotation) {
                case 1: tx = HID_ABSOLUTE_MAX - ty; ty = screen_x; break;
                case 2: tx = HID_ABSOLUTE_MAX - tx; ty = HID_ABSOLUTE_MAX - ty; break;
                case 3: tx = ty; ty = HID_ABSOLUTE_MAX - screen_x; break;
            }
            const uint8_t touch[] = {1, down, 0, (uint8_t)tx, (uint8_t)(tx >> 8),
                                     (uint8_t)ty, (uint8_t)(ty >> 8), down};
            if (!b->transport_ops->send(b->transport_ctx, OTG_HID_ID_TOUCH, touch, sizeof(touch))) {
                LOG_WARN("failed to send touch report\n");
            } else {
                touch_released = !down;
            }
            bool was_down = b->touch_down;
            b->touch_down = down;
            /* Keep the contact stream free of mouse hover during a drag. */
            if (down && was_down && !buttons && !vs && !hs) return;
        }
    }
    /* Older Android turns Puck coordinates into accelerated relative motion.
     * Use the pen tool for absolute hover in the legacy profile. */
    const uint8_t range = b->ble_pointer &&
        b->android_features.hover_tool == OTG_ANDROID_HOVER_STYLUS ?
        OTG_HID_POINTER_STYLUS_IN_RANGE : 0x02;
    /* Like Android's mouse, left/right/middle count as pointer down. */
    uint8_t flags = b->active ? (uint8_t)(range | !!(buttons & 0x07)) : 0;
    uint8_t report[AOA_ABSOLUTE_MOUSE_REPORT_SIZE] = {
        flags, buttons, (uint8_t)x, (uint8_t)(x >> 8),
        (uint8_t)y, (uint8_t)(y >> 8), 0, 0, (uint8_t)vs, (uint8_t)hs,
    };
    /* Android hides the cursor on touch down. evdev drops an unchanged hover
     * after touch up, so explicitly re-enter range at the same coordinates.
     * A changed position already generates an event and must reach older
     * Android mouse mappers without a range reset so they can apply the delta. */
    if (restore_hover && touch_released && b->active && !buttons && !vs && !hs &&
        !memcmp(report, b->last_absolute_mouse_state, sizeof(b->last_absolute_mouse_state))) {
        report[0] = 0;
        if (!b->transport_ops->send(b->transport_ctx, AOA_HID_ID_MOUSE, report, sizeof(report))) {
            LOG_WARN("failed to end hover before restoring mouse cursor\n");
        }
        report[0] = flags;
    }
    if (!b->transport_ops->send(b->transport_ctx, AOA_HID_ID_MOUSE, report, sizeof(report))) {
        LOG_WARN("failed to send absolute mouse report\n");
    } else if (b->mouse_mode == OTG_MOUSE_ABSOLUTE_TOUCH) {
        memcpy(b->last_absolute_mouse_state, report, sizeof(b->last_absolute_mouse_state));
    }
}

static void send_mouse_state(struct otg_bridge *b, int8_t vs, int8_t hs)
{
    send_mouse_state_with_touch_hover(b, vs, hs, false);
}

static void log_click_positions(const struct otg_bridge *b, bool press)
{
    const char *action = press ? "down" : "up";
    if (b->mouse_mode == OTG_MOUSE_RELATIVE) {
        LOG_DBG("click %s server=(%d,%d) mouse=(%d,%d) mode=relative screen=%dx%d\n",
                action, b->server_x, b->server_y, b->mouse_x, b->mouse_y,
                b->screen_w, b->screen_h);
        return;
    }

    const int32_t long_edge = b->screen_w > b->screen_h ? b->screen_w : b->screen_h;
    const bool per_axis = b->android_features.axis_mapping == OTG_ANDROID_AXIS_PER_AXIS;
    const int32_t mouse_width = per_axis ? b->screen_w : long_edge;
    const int32_t mouse_height = per_axis ? b->screen_h : long_edge;
    const uint16_t mouse_x = absolute_axis(b->mouse_x, mouse_width);
    const uint16_t mouse_y = absolute_axis(b->mouse_y, mouse_height);
    if (b->mouse_mode != OTG_MOUSE_ABSOLUTE_TOUCH) {
        LOG_DBG("click %s server=(%d,%d) mouse=(%d,%d) mouse-hid=(%u,%u) "
                "touch-hid=n/a per-axis=%s screen=%dx%d rotation=%u\n", action,
                b->server_x, b->server_y, b->mouse_x, b->mouse_y, mouse_x,
                mouse_y, per_axis ? "true" : "false", b->screen_w, b->screen_h,
                b->touch_rotation);
        return;
    }

    uint16_t touch_x = absolute_axis(b->mouse_x, b->screen_w);
    uint16_t touch_y = absolute_axis(b->mouse_y, b->screen_h);
    const uint16_t screen_x = touch_x;
    switch (b->touch_rotation) {
        case 1: touch_x = HID_ABSOLUTE_MAX - touch_y; touch_y = screen_x; break;
        case 2: touch_x = HID_ABSOLUTE_MAX - touch_x; touch_y = HID_ABSOLUTE_MAX - touch_y; break;
        case 3: touch_x = touch_y; touch_y = HID_ABSOLUTE_MAX - screen_x; break;
    }
    LOG_DBG("click %s server=(%d,%d) mouse=(%d,%d) mouse-hid=(%u,%u) "
            "touch-hid=(%u,%u) per-axis=%s screen=%dx%d rotation=%u\n", action,
            b->server_x, b->server_y, b->mouse_x, b->mouse_y, mouse_x, mouse_y,
            touch_x, touch_y,
            per_axis ? "true" : "false", b->screen_w, b->screen_h,
            b->touch_rotation);
}

static void end_pointer(struct otg_bridge *b)
{
    send_mouse_state(b, 0, 0);
    if (otg_bridge_ready(b) && b->transport_ops->end_pointer &&
        !b->transport_ops->end_pointer(b->transport_ctx)) {
        LOG_WARN("failed to end HID pointer session\n");
    }
}

void otg_bridge_set_touch_rotation(struct otg_bridge *b, uint8_t rotation)
{
    if (b->mouse_mode != OTG_MOUSE_ABSOLUTE_TOUCH || rotation == b->touch_rotation) return;
    if (b->touch_down) {
        b->mouse_buttons &= (uint8_t)~1;
        send_mouse_state(b, 0, 0);
    }
    b->touch_rotation = rotation;
}

/*
 * Walk the device's relative pointer by (dx, dy), splitting the travel over
 * as many reports as needed since one report carries at most 127 per axis.
 * `buttons` is sent with every report, so a caller can keep a button released
 * for the whole move.
 */
static void mouse_travel(struct otg_bridge *b, int32_t dx, int32_t dy,
                         uint8_t buttons)
{
    const int32_t max_delta = b->transport_ops->wide_relative ? INT16_MAX : 127;
    while (dx != 0 || dy != 0) {
        int32_t sx = dx > max_delta ? max_delta : dx < -max_delta ? -max_delta : dx;
        int32_t sy = dy > max_delta ? max_delta : dy < -max_delta ? -max_delta : dy;
        if (!send_relative_mouse_report(b, buttons, sx, sy, 0, 0)) return;
        if (b->relative_compensation)
            otg_relative_pointer_record_raw(&b->relative_pointer, sx, sy, bridge_now_ns());
        dx -= sx;
        dy -= sy;
    }
}

static void send_raw_relative_move(struct otg_bridge *b, int32_t dx, int32_t dy,
                                   uint8_t buttons)
{
    const int32_t max_delta = b->transport_ops->wide_relative ? INT16_MAX : 127;
    while (dx != 0 || dy != 0) {
        const int32_t sx = dx > max_delta ? max_delta : dx < -max_delta ? -max_delta : dx;
        const int32_t sy = dy > max_delta ? max_delta : dy < -max_delta ? -max_delta : dy;
        if (!send_relative_mouse_report(b, buttons, sx, sy, 0, 0)) return;
        if (b->relative_compensation)
            otg_relative_pointer_record_raw(&b->relative_pointer, sx, sy, bridge_now_ns());
        dx -= sx;
        dy -= sy;
    }
}

static bool relative_compensated_move(struct otg_bridge *b, uint8_t buttons,
                                      int32_t target_x, int32_t target_y)
{
    const int32_t max_delta = b->transport_ops->wide_relative ? INT16_MAX : 127;
    for (unsigned reports = 0; reports < 2048; ++reports) {
        const double error_x = target_x - b->relative_pointer.cooked_x;
        const double error_y = target_y - b->relative_pointer.cooked_y;
        const struct otg_relative_pointer_move move = otg_relative_pointer_plan(
            &b->relative_pointer, error_x, error_y, bridge_now_ns(), max_delta);
        if (move.no_op) return true;
        if (!send_relative_mouse_report(b, buttons, move.hid_x, move.hid_y, 0, 0))
            return false;
        otg_relative_pointer_apply(&b->relative_pointer, move, bridge_now_ns());
        if (b->relative_pointer.cooked_x < 0.0) b->relative_pointer.cooked_x = 0.0;
        if (b->relative_pointer.cooked_y < 0.0) b->relative_pointer.cooked_y = 0.0;
        if (b->relative_pointer.cooked_x > b->screen_w - 1)
            b->relative_pointer.cooked_x = b->screen_w - 1;
        if (b->relative_pointer.cooked_y > b->screen_h - 1)
            b->relative_pointer.cooked_y = b->screen_h - 1;
    }
    return false;
}

/* Send a mouse report carrying the current button state. */
static void send_mouse_move(struct otg_bridge *b, int32_t dx, int32_t dy)
{
    if (b->relative_compensation) {
        (void)relative_compensated_move(b, b->mouse_buttons, b->mouse_x, b->mouse_y);
        return;
    }
    /* A single report can only carry +/-127 per axis, and the server's cursor
     * can jump much further than that between two packets (a fast flick on a
     * high-poll-rate mouse easily spans >1000px).  Split the travel so no
     * motion is dropped, otherwise the device pointer silently falls behind
     * and eventually sticks to a screen edge. */
    mouse_travel(b, dx, dy, b->mouse_buttons);
}

static void compensated_mouse_warp(struct otg_bridge *b, int32_t tx, int32_t ty)
{
    mouse_travel(b, -b->screen_w, -b->screen_h, 0);
    bridge_sleep_ms(50);
    otg_relative_pointer_reset(&b->relative_pointer, 0.0, 0.0);
    (void)relative_compensated_move(b, 0, tx, ty);
    bridge_sleep_ms(50);
    otg_relative_pointer_clear_velocity(&b->relative_pointer);
    otg_relative_pointer_set_position(&b->relative_pointer, tx, ty);
}

/*
 * A relative Android pointer can undershoot a Deskflow edge when its cooked
 * position is ahead of the physical pointer. An outward screen-sized travel
 * lets Android's own boundary clamp establish the edge again. Keep one flag
 * per edge so repeated DMMV packets at the same edge do not repeatedly inject
 * a large pulse. Moving inward rearms that edge.
 */
static void relative_edge_anchor(struct otg_bridge *b, int32_t x, int32_t y)
{
    const int32_t maxx = b->screen_w - 1;
    const int32_t maxy = b->screen_h - 1;
    uint8_t flags = b->relative_edge_flags;

    if (x > 0) flags &= (uint8_t)~OTG_RELATIVE_EDGE_MIN_X;
    if (x < maxx) flags &= (uint8_t)~OTG_RELATIVE_EDGE_MAX_X;
    if (y > 0) flags &= (uint8_t)~OTG_RELATIVE_EDGE_MIN_Y;
    if (y < maxy) flags &= (uint8_t)~OTG_RELATIVE_EDGE_MAX_Y;

    uint8_t pending = 0;
    if (x == 0 && !(flags & OTG_RELATIVE_EDGE_MIN_X))
        pending |= OTG_RELATIVE_EDGE_MIN_X;
    if (maxx > 0 && x == maxx && !(flags & OTG_RELATIVE_EDGE_MAX_X))
        pending |= OTG_RELATIVE_EDGE_MAX_X;
    if (y == 0 && !(flags & OTG_RELATIVE_EDGE_MIN_Y))
        pending |= OTG_RELATIVE_EDGE_MIN_Y;
    if (maxy > 0 && y == maxy && !(flags & OTG_RELATIVE_EDGE_MAX_Y))
        pending |= OTG_RELATIVE_EDGE_MAX_Y;

    if (pending) {
        int32_t dx = 0;
        int32_t dy = 0;
        if (pending & OTG_RELATIVE_EDGE_MIN_X) dx = -b->screen_w;
        if (pending & OTG_RELATIVE_EDGE_MAX_X) dx = b->screen_w;
        if (pending & OTG_RELATIVE_EDGE_MIN_Y) dy = -b->screen_h;
        if (pending & OTG_RELATIVE_EDGE_MAX_Y) dy = b->screen_h;
        mouse_travel(b, dx, dy, b->mouse_buttons);
        if (b->relative_compensation) {
            const double anchored_x = (pending & OTG_RELATIVE_EDGE_MIN_X) ? 0.0 :
                (pending & OTG_RELATIVE_EDGE_MAX_X) ? maxx : b->relative_pointer.cooked_x;
            const double anchored_y = (pending & OTG_RELATIVE_EDGE_MIN_Y) ? 0.0 :
                (pending & OTG_RELATIVE_EDGE_MAX_Y) ? maxy : b->relative_pointer.cooked_y;
            otg_relative_pointer_set_position(&b->relative_pointer, anchored_x, anchored_y);
        }
        flags |= pending;
    }
    b->relative_edge_flags = flags;
}

/*
 * Best-effort relative-mode warp to (tx, ty) -- the equivalent of the
 * XWarpPointer() the real deskflow client does on enter (deskflow's
 * Client::enter() calls Screen::mouseMove() to place the local cursor on the
 * enter coordinates before any delta is applied).
 *
 * This compatibility path assumes unaccelerated 1:1 motion and matching
 * display bounds. Android mouse speed/acceleration can violate both legs;
 * absolute mode avoids this approximation entirely. For a relative HID:
 *
 *   1. Travel by a full screen width/height towards the *minimum* edge.  Any
 *      starting point clamps onto 0, so afterwards the position is known for
 *      certain -- it is exactly (0, 0) regardless of where the pointer had
 *      been left, whether Android reset it, or whether it got stuck.
 *   2. Travel by the remaining offset to reach the target.  Both the target
 *      and the origin are inside the reported screen, so this leg never
 *      clamps and lands exactly.
 *
 * The buttons are held released for the whole warp so that entering the phone
 * mid-gesture cannot turn into a click or a drag smeared across the screen;
 * the previous state is restored afterwards.
 */
static void mouse_warp(struct otg_bridge *b, int32_t tx, int32_t ty)
{
    int32_t maxx = b->screen_w - 1;
    int32_t maxy = b->screen_h - 1;
    if (maxx < 0) {
        maxx = 0;
    }
    if (maxy < 0) {
        maxy = 0;
    }
    if (tx < 0) {
        tx = 0;
    } else if (tx > maxx) {
        tx = maxx;
    }
    if (ty < 0) {
        ty = 0;
    } else if (ty > maxy) {
        ty = maxy;
    }

    mouse_travel(b, -b->screen_w, -b->screen_h, 0); /* -> (0, 0), known good */
    mouse_travel(b, tx, ty, 0);                     /* -> (tx, ty) exactly  */

    if (b->mouse_buttons) {
        send_mouse_state(b, 0, 0);
    }
}

#ifndef OTG_NO_AOA
static bool usb_register_input(struct otg_bridge *b)
{
    if (!aoa_hid_register(&b->aoa, AOA_HID_ID_KEYBOARD, KEYBOARD_REPORT_DESC_FULL,
                          sizeof(KEYBOARD_REPORT_DESC_FULL))) {
        LOG_ERR("could not register USB keyboard\n");
        return false;
    }
    if (!register_mouse_report(b)) {
        LOG_ERR("could not register USB pointer or touchscreen\n");
        return false;
    }
    return true;
}

static bool usb_uses_puck(const struct otg_bridge *b)
{
    return b->transport_ops == &USB_TRANSPORT &&
        (b->mouse_mode == OTG_MOUSE_ABSOLUTE_MOUSE || b->mouse_mode == OTG_MOUSE_ABSOLUTE_TOUCH);
}
#endif

#ifdef OTG_NO_AOA
static bool usb_uses_puck(const struct otg_bridge *b)
{
    (void)b;
    return false;
}
#endif

int otg_bridge_open_with_options(struct otg_bridge *b, const char *serial,
                                 int32_t screen_w, int32_t screen_h,
                                 enum otg_mouse_mode mouse_mode,
                                 const struct otg_android_pointer_features *features)
{
#ifdef OTG_NO_AOA
    (void)b;
    (void)serial;
    (void)screen_w;
    (void)screen_h;
    (void)mouse_mode;
    (void)features;
    LOG_ERR("AOA transport is unavailable in this build\n");
    return -1;
#else
    memset(b, 0, sizeof(*b));
    if (screen_w < 1 || screen_w > INT16_MAX ||
        screen_h < 1 || screen_h > INT16_MAX) {
        LOG_ERR("screen width and height must be in 1..32767\n");
        return -1;
    }
    b->screen_w = screen_w;
    b->screen_h = screen_h;
    b->mouse_mode = mouse_mode;
    b->android_features = features ? *features :
        (struct otg_android_pointer_features){OTG_ANDROID_AXIS_COMMON, OTG_ANDROID_HOVER_PUCK};
    b->sensitivity_multiplier = 1.0;
    otg_relative_pointer_init(&b->relative_pointer, NULL, 0.0, 0.0);
    b->side_swipe_distance_percent = SIDE_SWIPE_DISTANCE_DEFAULT_PERCENT;
    b->unlock_with_space = true;

    if (!aoa_hid_init(&b->aoa)) {
        return -1;
    }
    if (!aoa_hid_open(&b->aoa, serial)) {
        aoa_hid_destroy(&b->aoa);
        return -1;
    }
    b->transport_ops = &USB_TRANSPORT;
    b->transport_ctx = &b->aoa;
    b->external_transport = false;
    /* Keep the AOA input devices for the USB session. Removing the keyboard
     * at a screen edge changes Android's configuration and can restart apps. */
    if (!usb_register_input(b)) {
        otg_bridge_close(b);
        return -1;
    }
    b->aoa.settle_input = usb_uses_puck(b);
    return 0;
#endif
}

int otg_bridge_open(struct otg_bridge *b, const char *serial,
                    int32_t screen_w, int32_t screen_h,
                    enum otg_mouse_mode mouse_mode)
{
    return otg_bridge_open_with_options(b, serial, screen_w, screen_h,
                                        mouse_mode, NULL);
}

int otg_bridge_open_transport_with_options(struct otg_bridge *b,
                                           const struct otg_hid_transport_ops *ops,
                                           void *ctx, int32_t screen_w, int32_t screen_h,
                                           enum otg_mouse_mode mouse_mode,
                                           const struct otg_android_pointer_features *features)
{
    memset(b, 0, sizeof(*b));
    if (!ops || !ops->register_report || !ops->send || !ops->poll ||
        !ops->ready || !ops->close || screen_w < 1 || screen_w > INT16_MAX ||
        screen_h < 1 || screen_h > INT16_MAX) {
        return -1;
    }
    b->screen_w = screen_w;
    b->screen_h = screen_h;
    b->mouse_mode = mouse_mode;
    b->android_features = features ? *features :
        (struct otg_android_pointer_features){OTG_ANDROID_AXIS_COMMON, OTG_ANDROID_HOVER_PUCK};
    b->sensitivity_multiplier = 1.0;
    otg_relative_pointer_init(&b->relative_pointer, NULL, 0.0, 0.0);
    b->side_swipe_distance_percent = SIDE_SWIPE_DISTANCE_DEFAULT_PERCENT;
    b->unlock_with_space = true;
    b->transport_ops = ops;
    b->transport_ctx = ctx;
    b->external_transport = true;
    if (!ops->register_report(ctx, AOA_HID_ID_KEYBOARD,
                              KEYBOARD_REPORT_DESC_FULL,
                              sizeof(KEYBOARD_REPORT_DESC_FULL)) ||
        !register_mouse_report(b)) {
        ops->close(ctx);
        b->transport_ops = NULL;
        b->transport_ctx = NULL;
        return -1;
    }
    return 0;
}

int otg_bridge_open_transport(struct otg_bridge *b,
                              const struct otg_hid_transport_ops *ops,
                              void *ctx, int32_t screen_w, int32_t screen_h,
                              enum otg_mouse_mode mouse_mode)
{
    return otg_bridge_open_transport_with_options(b, ops, ctx, screen_w,
                                                   screen_h, mouse_mode, NULL);
}

void otg_bridge_close(struct otg_bridge *b)
{
    if (b->active) {
        otg_bridge_leave(b);
    }
    if (b->transport_ops) {
        b->transport_ops->close(b->transport_ctx);
        b->transport_ops = NULL;
        b->transport_ctx = NULL;
    }
    if (b->external_transport) {
        memset(&b->aoa, 0, sizeof(b->aoa));
    }
}

void otg_bridge_set_middle_button_action(struct otg_bridge *b,
                                         enum otg_middle_button_action action)
{
    if (action != OTG_MIDDLE_BUTTON_HOME) {
        action = OTG_MIDDLE_BUTTON_NORMAL;
    }
    if (b->middle_button_home_down && action != OTG_MIDDLE_BUTTON_HOME) {
        b->middle_button_home_down = false;
    }
    b->middle_button_action = action;
}

void otg_bridge_set_right_button_action(struct otg_bridge *b,
                                       enum otg_right_button_action action)
{
    if (action != OTG_RIGHT_BUTTON_BACK) {
        action = OTG_RIGHT_BUTTON_NORMAL;
    }
    if (b->right_button_back_down && action != OTG_RIGHT_BUTTON_BACK) {
        b->right_button_back_down = false;
        b->mouse_buttons &= (uint8_t)~(1U << 3);
        if (b->active) send_mouse_state(b, 0, 0);
    }
    b->right_button_action = action;
}

void otg_bridge_set_side_button_action(struct otg_bridge *b, uint8_t button,
                                       enum otg_side_button_action action)
{
    if (action != OTG_SIDE_BUTTON_SWIPE_UP &&
        action != OTG_SIDE_BUTTON_SWIPE_DOWN) {
        action = OTG_SIDE_BUTTON_NORMAL;
    }
    if (button == 4) {
        b->side_button_1_action = action;
    } else if (button == 5) {
        b->side_button_2_action = action;
    }
}

void otg_bridge_set_side_swipe_distance(struct otg_bridge *b, uint8_t percent)
{
    if (!percent) percent = SIDE_SWIPE_DISTANCE_DEFAULT_PERCENT;
    if (percent > 100) percent = 100;
    b->side_swipe_distance_percent = percent;
}

bool otg_bridge_set_sensitivity(struct otg_bridge *b, double multiplier)
{
    if (!b || !(multiplier >= 1.0) || multiplier > MOUSE_SENSITIVITY_MAX) {
        return false;
    }
    b->sensitivity_multiplier = multiplier;
    b->motion_residual_x = b->motion_residual_y = 0;
    return true;
}

bool otg_bridge_set_relative_pointer_config(
    struct otg_bridge *b, const struct otg_relative_pointer_config *config)
{
    if (!b || !config || b->mouse_mode != OTG_MOUSE_RELATIVE) return false;
    b->relative_compensation = config->enabled && b->transport_ops &&
                               b->transport_ops->wide_relative;
    struct otg_relative_pointer_config effective = *config;
    effective.enabled = b->relative_compensation;
    const double cooked_x = b->relative_pointer.cooked_x;
    const double cooked_y = b->relative_pointer.cooked_y;
    otg_relative_pointer_init(&b->relative_pointer, &effective,
                              cooked_x, cooked_y);
    return true;
}

void otg_bridge_set_android_features(struct otg_bridge *b,
                                     const struct otg_android_pointer_features *features)
{
    if (!b || !features ||
        (b->android_features.axis_mapping == features->axis_mapping &&
         b->android_features.hover_tool == features->hover_tool)) return;
    b->android_features = *features;
    if (b->active && b->mouse_mode != OTG_MOUSE_RELATIVE)
        send_mouse_state(b, 0, 0);
}

void otg_bridge_set_ble_pointer(struct otg_bridge *b)
{
    b->ble_pointer = true;
}

bool otg_bridge_check(struct otg_bridge *b)
{
    return b->transport_ops && b->transport_ops->poll(b->transport_ctx);
}

bool otg_bridge_ready(const struct otg_bridge *b)
{
    return b->transport_ops && b->transport_ops->ready(b->transport_ctx);
}

const char *otg_bridge_identity(const struct otg_bridge *b)
{
    return b->transport_ops && b->transport_ops->identity ?
        b->transport_ops->identity(b->transport_ctx) : NULL;
}

void otg_bridge_reset_input(struct otg_bridge *b)
{
    if (b->side_swipe_pending) {
        b->mouse_buttons = b->side_swipe_saved_buttons;
        send_mouse_state(b, 0, 0);
        b->mouse_x = b->side_swipe_saved_mouse_x;
        b->mouse_y = b->side_swipe_saved_mouse_y;
    }
    b->hid_mods = 0;
    memset(b->keys, 0, sizeof(b->keys));
    memset(b->key_buttons, 0, sizeof(b->key_buttons));
    b->middle_button_home_down = false;
    b->right_button_back_down = false;
    b->side_button_1_down = false;
    b->side_button_2_down = false;
    b->side_swipe_pending = false;
    b->side_swipe_step = 0;
    b->mouse_buttons = 0;
    b->mouse_x = b->mouse_y = 0;
    b->server_x = b->server_y = 0;
    b->active = b->have_mouse_pos = false;
    b->have_server_pos = false;
    b->relative_edge_flags = 0;
    if (b->relative_compensation)
        otg_relative_pointer_reset(&b->relative_pointer, 0.0, 0.0);
    b->residual_hscroll = b->residual_vscroll = 0;
    b->motion_residual_x = b->motion_residual_y = 0;
    b->unlock_attempted = false;
    b->unlock_pending = false;
    b->unlock_phase = UNLOCK_PHASE_NONE;
    b->unlock_swipe_step = 0;
    if (b->transport_ops && otg_bridge_ready(b)) {
        send_keyboard_report(b);
        end_pointer(b);
    }
}

bool otg_bridge_resize(struct otg_bridge *b, int32_t width, int32_t height)
{
    if (width < 1 || width > INT16_MAX || height < 1 || height > INT16_MAX) return false;
    if (width == b->screen_w && height == b->screen_h) return true;
    const int32_t old_width = b->screen_w;
    const int32_t old_height = b->screen_h;
    if (b->side_swipe_pending) {
        b->mouse_buttons = b->side_swipe_saved_buttons;
        send_mouse_state(b, 0, 0);
        b->mouse_x = b->side_swipe_saved_mouse_x;
        b->mouse_y = b->side_swipe_saved_mouse_y;
        b->server_x = b->side_swipe_saved_x;
        b->server_y = b->side_swipe_saved_y;
        b->side_swipe_pending = false;
    }
    b->mouse_buttons = 0;
    b->residual_hscroll = b->residual_vscroll = 0;
    b->motion_residual_x = b->motion_residual_y = 0;
    if (b->active) send_mouse_state(b, 0, 0); /* Release at the old drag location. */
    b->mouse_x = rescale_position(b->mouse_x, old_width, width);
    b->mouse_y = rescale_position(b->mouse_y, old_height, height);
    b->server_x = rescale_position(b->server_x, old_width, width);
    b->server_y = rescale_position(b->server_y, old_height, height);
    if (b->unlock_pending) {
        b->unlock_saved_x = rescale_position(b->unlock_saved_x, old_width, width);
        b->unlock_saved_y = rescale_position(b->unlock_saved_y, old_height, height);
        b->unlock_saved_mouse_x = rescale_position(b->unlock_saved_mouse_x, old_width, width);
        b->unlock_saved_mouse_y = rescale_position(b->unlock_saved_mouse_y, old_height, height);
    }
    b->screen_w = width; b->screen_h = height;
    if (b->mouse_mode == OTG_MOUSE_RELATIVE) {
        b->have_mouse_pos = false;
        b->have_server_pos = false;
        b->relative_edge_flags = 0;
        if (b->relative_compensation)
            otg_relative_pointer_reset(&b->relative_pointer, 0.0, 0.0);
    }
    if (b->active) send_mouse_state(b, 0, 0);
    return true;
}

static void schedule_unlock(struct otg_bridge *b)
{
    b->unlock_pending = true;
    b->unlock_due_ms = bridge_now_ms() + UNLOCK_WAKE_DELAY_MS;
    b->unlock_phase = UNLOCK_PHASE_WAIT_PROMPT;
    b->unlock_swipe_step = 0;
    b->unlock_saved_x = b->server_x;
    b->unlock_saved_y = b->server_y;
    b->unlock_saved_mouse_x = b->mouse_x;
    b->unlock_saved_mouse_y = b->mouse_y;
    /* ADB lock-state detection may finish after mouse input has started.
     * Release any drag and discard wheel/navigation state before the synthetic
     * sequence takes ownership. External mouse actions are dropped until done;
     * motion only updates the server position used when handing control back. */
    b->middle_button_home_down = b->right_button_back_down = false;
    b->residual_hscroll = b->residual_vscroll = 0;
    if (b->mouse_buttons) {
        b->mouse_buttons = 0;
        send_mouse_state(b, 0, 0);
    }
    /* Keep the existing wake tap, then allow the lock screen to settle before
     * requesting the PIN prompt. */
    send_key_tap(b, HID_KEY_ENTER);
    LOG_DBG("unlock %s scheduled after screen entry\n", b->unlock_with_space ? "Space key" : "swipe");
}

void otg_bridge_enter(struct otg_bridge *b, int16_t x, int16_t y, uint16_t mask)
{
    /* Seed modifier state from the server's reported active-modifier mask;
     * subsequent modifier key events will refine it. */
    b->hid_mods = modmask_to_hid(mask);

    b->server_x = clamp_position(x, b->screen_w);
    b->server_y = clamp_position(y, b->screen_h);
    b->mouse_x = b->server_x;
    b->mouse_y = b->server_y;
    b->have_mouse_pos = true;
    b->have_server_pos = true;
    b->motion_residual_x = b->motion_residual_y = 0;
    b->active = true;
    b->mouse_buttons = 0;
    if (b->mouse_mode != OTG_MOUSE_RELATIVE) {
        send_mouse_state(b, 0, 0); /* hover at enter position, never click */
    } else {
        if (b->relative_compensation)
            compensated_mouse_warp(b, b->mouse_x, b->mouse_y);
        else
            mouse_warp(b, b->mouse_x, b->mouse_y);
        /* mouse_warp always establishes the minimum corner first. Keep those
         * anchors and verify any maximum edge with the same outward pulse used
         * for later DMMV targets. */
        b->relative_edge_flags = OTG_RELATIVE_EDGE_MIN_X | OTG_RELATIVE_EDGE_MIN_Y;
        relative_edge_anchor(b, b->mouse_x, b->mouse_y);
    }
    send_keyboard_report(b);
    if (b->unlock_pin[0] && !b->unlock_attempted) {
        b->unlock_attempted = true;
        if (!b->unlock_adb_gated) schedule_unlock(b);
        else LOG_DBG("waiting for ADB lock-state result\n");
    }
    LOG_DBG("enter server=(%d,%d) mouse=(%d,%d) mask=0x%04x\n", x, y,
            b->mouse_x, b->mouse_y, mask);
}

void otg_bridge_leave(struct otg_bridge *b)
{
    if (b->side_swipe_pending) {
        b->mouse_buttons = b->side_swipe_saved_buttons;
        send_mouse_state(b, 0, 0);
        b->mouse_x = b->side_swipe_saved_mouse_x;
        b->mouse_y = b->side_swipe_saved_mouse_y;
        b->side_swipe_pending = false;
    }
    const bool release_back = b->right_button_back_down;
    if (b->middle_button_home_down || release_back) {
        if (release_back) b->mouse_buttons &= (uint8_t)~(1U << 3);
        b->middle_button_home_down = b->right_button_back_down = false;
        if (release_back) send_mouse_state(b, 0, 0);
    }
    if (b->mouse_buttons) {
        /* Never leave a button stuck down on the device. */
        b->mouse_buttons = 0;
        send_mouse_state(b, 0, 0);
    }
    bool was_active = b->active;
    b->active = false;
    if (was_active && b->mouse_mode != OTG_MOUSE_RELATIVE) {
        end_pointer(b); /* end hover after releasing buttons */
    }
    if (was_active && usb_uses_puck(b)) {
        otg_bridge_release_keyboard(b);
    }
    if (b->have_mouse_pos) {
        /* server_x/server_y are the Deskflow position at the moment the
         * cursor left the screen; mouse_x/mouse_y may be sensitivity-scaled. */
        LOG_DBG("leave server=(%d,%d) mouse=(%d,%d) (screen %dx%d)\n",
                b->server_x, b->server_y, b->mouse_x, b->mouse_y,
                b->screen_w, b->screen_h);
    } else {
        LOG_DBG("leave (cursor position unknown)\n");
    }
    b->have_mouse_pos = false;
    b->have_server_pos = false;
    b->relative_edge_flags = 0;
    if (b->relative_compensation)
        otg_relative_pointer_reset(&b->relative_pointer, 0.0, 0.0);
    b->residual_hscroll = 0;
    b->residual_vscroll = 0;
    b->side_button_1_down = false;
    b->side_button_2_down = false;
    b->unlock_pending = false;
    b->unlock_phase = UNLOCK_PHASE_NONE;
    if (b->unlock_adb_gated) b->unlock_attempted = false;
}

bool otg_bridge_set_unlock_pin(struct otg_bridge *b, const char *pin)
{
    if (!b) return false;
    memset(b->unlock_pin, 0, sizeof(b->unlock_pin));
    b->unlock_attempted = false;
    b->unlock_pending = false;
    b->unlock_adb_gated = false;
    b->unlock_phase = UNLOCK_PHASE_NONE;
    b->unlock_swipe_step = 0;
    if (!pin || !*pin) return true;
    size_t length = strlen(pin);
    if (length < 4 || length > 32) return false;
    for (size_t i = 0; i < length; ++i) {
        if (pin[i] < '0' || pin[i] > '9') return false;
    }
    memcpy(b->unlock_pin, pin, length);
    return true;
}

void otg_bridge_set_unlock_adb_gated(struct otg_bridge *b, bool gated)
{
    if (!b) return;
    b->unlock_adb_gated = gated;
}

void otg_bridge_set_unlock_with_space(struct otg_bridge *b, bool with_space)
{
    b->unlock_with_space = with_space;
}

void otg_bridge_unlock_adb_state(struct otg_bridge *b, bool valid, bool locked)
{
    if (!b || !b->unlock_adb_gated || !b->active || !b->unlock_attempted ||
        b->unlock_pending || !valid || !locked) return;
    schedule_unlock(b);
}

void otg_bridge_unlock_tick(struct otg_bridge *b)
{
    if (!b) return;
    side_swipe_tick(b);
    if (!b->unlock_pending || !b->active) return;
    if (bridge_now_ms() < b->unlock_due_ms) return;

    const uint64_t now = bridge_now_ms();
    if (b->unlock_phase == UNLOCK_PHASE_WAIT_PROMPT) {
        if (b->unlock_with_space) {
            /* Android SystemUI handles Space on the interactive lock screen.
             * Some ROMs do not; keep the swipe available as a separate mode. */
            send_key_tap(b, HID_KEY_SPACE);
            b->unlock_phase = UNLOCK_PHASE_WAIT_PIN;
            b->unlock_due_ms = now + UNLOCK_PIN_DELAY_MS;
            return;
        }
        if (b->mouse_mode == OTG_MOUSE_RELATIVE) {
            b->unlock_pending = false;
            b->unlock_phase = UNLOCK_PHASE_NONE;
            /* Relative mode cannot replay the hidden absolute position. Keep
             * the device/server anchors aligned so the next DMMV is measured
             * from the pointer position that was actually retained. */
            b->server_x = b->mouse_x;
            b->server_y = b->mouse_y;
            b->have_server_pos = b->have_mouse_pos;
            b->motion_residual_x = b->motion_residual_y = 0;
            LOG_WARN("swipe-based automatic unlock requires absolute mouse mode; skipped\n");
            return;
        }
        b->mouse_x = b->screen_w / 2;
        b->mouse_y = b->screen_h - 1;
        b->mouse_buttons = 1; /* Tip Switch: begin the upward swipe. */
        send_mouse_state(b, 0, 0);
        b->unlock_swipe_step = 0;
        b->unlock_phase = UNLOCK_PHASE_SWIPE;
        b->unlock_due_ms = now + UNLOCK_SWIPE_INTERVAL_MS;
        return;
    }
    if (b->unlock_phase == UNLOCK_PHASE_SWIPE) {
        ++b->unlock_swipe_step;
        b->mouse_y = (int32_t)((int64_t)(b->screen_h - 1) *
                                (UNLOCK_SWIPE_STEPS - b->unlock_swipe_step) /
                                UNLOCK_SWIPE_STEPS);
        send_mouse_state(b, 0, 0);
        if (b->unlock_swipe_step < UNLOCK_SWIPE_STEPS) {
            b->unlock_due_ms = now + UNLOCK_SWIPE_INTERVAL_MS;
            return;
        }
        b->mouse_buttons = 0; /* Release at the top of the lock screen. */
        send_mouse_state(b, 0, 0);
        b->mouse_x = b->unlock_saved_mouse_x;
        b->mouse_y = b->unlock_saved_mouse_y;
        send_mouse_state(b, 0, 0);
        b->unlock_phase = UNLOCK_PHASE_WAIT_PIN;
        b->unlock_due_ms = now + UNLOCK_PIN_DELAY_MS;
        return;
    }
    if (b->unlock_phase == UNLOCK_PHASE_WAIT_PIN) {
        for (size_t i = 0; b->unlock_pin[i]; ++i) {
            const int usage = pin_digit_usage(b->unlock_pin[i]);
            if (usage >= 0) send_key_tap(b, usage);
        }
        send_key_tap(b, HID_KEY_ENTER);
        b->unlock_pending = false;
        b->unlock_phase = UNLOCK_PHASE_NONE;
        /* Motion also arrives during the PIN delay. Restore the latest server
         * position, not the pre-swipe cursor or the synthetic swipe endpoint. */
        b->mouse_x = b->unlock_saved_mouse_x;
        b->mouse_y = b->unlock_saved_mouse_y;
        if (b->mouse_mode != OTG_MOUSE_RELATIVE) send_mouse_state(b, 0, 0);
        LOG_DBG("unlock PIN sequence sent\n");
    }
}

void otg_bridge_release_keyboard(struct otg_bridge *b)
{
    const bool release_back = b->right_button_back_down;
    b->hid_mods = 0;
    memset(b->keys, 0, sizeof(b->keys));
    memset(b->key_buttons, 0, sizeof(b->key_buttons));
    b->middle_button_home_down = false;
    b->right_button_back_down = false;
    if (release_back) {
        b->mouse_buttons &= (uint8_t)~(1U << 3);
        if (b->active) send_mouse_state(b, 0, 0);
    }
    send_keyboard_report(b);
}

static enum otg_side_button_action side_button_action(
    const struct otg_bridge *b, uint8_t button)
{
    if (button == 4) return b->side_button_1_action;
    if (button == 5) return b->side_button_2_action;
    return OTG_SIDE_BUTTON_NORMAL;
}

static bool side_button_down_state(struct otg_bridge *b, uint8_t button,
                                   bool value)
{
    if (button == 4) {
        b->side_button_1_down = value;
        return true;
    }
    if (button == 5) {
        b->side_button_2_down = value;
        return true;
    }
    return false;
}

static void side_swipe_start(struct otg_bridge *b, uint8_t button,
                             enum otg_side_button_action action)
{
    if (b->mouse_mode == OTG_MOUSE_RELATIVE) {
        LOG_WARN("side-button swipe requires absolute mouse mode; ignored\n");
        return;
    }
    if (b->side_swipe_pending || b->mouse_buttons) {
        return;
    }

    int32_t distance = (int32_t)((int64_t)b->screen_h *
                                 b->side_swipe_distance_percent / 100);
    if (distance < 1) distance = 1;
    int32_t target = b->mouse_y +
        (action == OTG_SIDE_BUTTON_SWIPE_UP ? -distance : distance);
    target = clamp_position(target, b->screen_h);

    b->side_swipe_pending = true;
    b->side_swipe_button = button;
    b->side_swipe_saved_buttons = b->mouse_buttons;
    b->side_swipe_saved_x = b->server_x;
    b->side_swipe_saved_y = b->server_y;
    b->side_swipe_saved_mouse_x = b->mouse_x;
    b->side_swipe_saved_mouse_y = b->mouse_y;
    b->side_swipe_start_y = b->mouse_y;
    b->side_swipe_target_y = target;
    b->side_swipe_step = 0;
    b->side_swipe_due_ms = bridge_now_ms();
    b->mouse_buttons |= 1; /* Tip Switch: begin a touch-like drag. */
    send_mouse_state(b, 0, 0);
}

static void side_swipe_tick(struct otg_bridge *b)
{
    if (!b->side_swipe_pending || bridge_now_ms() < b->side_swipe_due_ms) return;
    ++b->side_swipe_step;
    b->mouse_y = b->side_swipe_start_y +
        (int32_t)((int64_t)(b->side_swipe_target_y - b->side_swipe_start_y) *
                  b->side_swipe_step / SIDE_SWIPE_STEPS);
    send_mouse_state(b, 0, 0);
    if (b->side_swipe_step < SIDE_SWIPE_STEPS) {
        b->side_swipe_due_ms = bridge_now_ms() + SIDE_SWIPE_INTERVAL_MS;
        return;
    }

    /* Release the synthetic touch at the end, then put the pointer back at
     * the latest server position so the next absolute event remains aligned. */
    b->mouse_buttons = b->side_swipe_saved_buttons;
    send_mouse_state(b, 0, 0);
    b->mouse_x = b->side_swipe_saved_mouse_x;
    b->mouse_y = b->side_swipe_saved_mouse_y;
    send_mouse_state(b, 0, 0);
    b->side_swipe_pending = false;
    b->side_swipe_step = 0;
}

static uint8_t symbol_mods(const struct otg_bridge *b, uint32_t keyid, uint16_t mask)
{
    const uint8_t shifts = HID_MOD_LSHIFT | HID_MOD_RSHIFT;
    const uint8_t altgr = (mask & DF_MOD_ALTGR) ? HID_MOD_RALT : 0;
    bool shift;
    /* Preserve real Ctrl/Alt/GUI shortcuts, even if a key was held on entry. */
    if ((mask & (DF_MOD_CONTROL | DF_MOD_ALT | DF_MOD_META | DF_MOD_SUPER)) ||
        (b->hid_mods & ~(shifts | altgr)) || !keyid_us_symbol_shift(keyid, &shift))
        return b->hid_mods;
    uint8_t mods = b->hid_mods & ~altgr;
    if (!shift) mods &= ~shifts;
    else if (!(mods & shifts)) mods |= HID_MOD_LSHIFT;
    return mods;
}

void otg_bridge_key(struct otg_bridge *b, uint32_t keyid, bool down)
{
    otg_bridge_key_event(b, keyid, 0, 0, false, down);
}

void otg_bridge_key_event(struct otg_bridge *b, uint32_t keyid, uint16_t button,
                          uint16_t mask, bool layout_known, bool down)
{
    /* These AOA modes keep a keyboard registered even outside the phone.
     * Ignore late events there so they cannot type or carry into re-entry. */
    if (!b->active && usb_uses_puck(b)) return;

    bool keypad = keyid_is_keypad(keyid);
    int usage = -1;
    if (!down && button) {
        for (size_t i = 0; i < sizeof(b->keys); ++i) {
            if (b->key_buttons[i][0] == button || b->key_buttons[i][1] == button) {
                usage = (int)i;
                keypad = b->key_buttons[i][1] == button;
                break;
            }
        }
    }
    if (usage < 0) usage = keyid_to_hid(keyid);
    if (usage < 0) {
        LOG_DBG("unmapped key 0x%04x\n", keyid);
        return;
    }

    uint8_t mod_bit = 0;
    if (hid_usage_is_modifier((uint8_t)usage, &mod_bit)) {
        if (down) {
            b->hid_mods |= mod_bit;
        } else {
            b->hid_mods &= (uint8_t)~mod_bit;
        }
    } else if (usage < (int)sizeof(b->keys)) {
        uint16_t *owner = &b->key_buttons[usage][keypad];
        const uint8_t source = keypad ? 2 : 1;
        if (!down && button && *owner && *owner != button) return;
        if (down && (b->keys[usage] & source)) return;
        const bool other_held = (b->keys[usage] & ~source) != 0;
        uint8_t mods = b->hid_mods;
        if (down && !other_held && (layout_known || keypad))
            mods = symbol_mods(b, keyid, mask);
        /* Send modifier changes before the key, and restore immediately so
         * the next key or pointer event still sees the physical modifiers. */
        if (mods != b->hid_mods && !send_keyboard_report_with_mods(b, mods, -1))
            mods = b->hid_mods;
        *owner = down ? button : 0;
        if (down) b->keys[usage] |= source;
        else b->keys[usage] &= (uint8_t)~source;
        if (other_held) return; /* The HID usage stays down. */
        if (mods != b->hid_mods)
            (void)send_keyboard_report_with_mods(b, mods, -1);
    } else {
        return; /* out of report range */
    }

    send_keyboard_report(b);
}

void otg_bridge_mouse_button(struct otg_bridge *b, uint8_t button, bool press)
{
    if (!b->active || b->unlock_pending) {
        return;
    }
    if (button == 1) log_click_positions(b, press);
    if (button == 2 && b->middle_button_action == OTG_MIDDLE_BUTTON_HOME) {
        if (b->middle_button_home_down != press) {
            b->middle_button_home_down = press;
            if (press) send_navigation_shortcut(b, HID_KEY_ENTER);
        }
        return;
    }
    if (button == 3 && b->right_button_action == OTG_RIGHT_BUTTON_BACK) {
        if (b->right_button_back_down != press) {
            b->right_button_back_down = press;
            if (press) b->mouse_buttons |= (uint8_t)(1U << 3); /* HID button 4 -> BTN_SIDE -> Back. */
            else b->mouse_buttons &= (uint8_t)~(1U << 3);
            send_mouse_state(b, 0, 0);
        }
        return;
    }
    if (button == 4 || button == 5) {
        enum otg_side_button_action action = side_button_action(b, button);
        if (action != OTG_SIDE_BUTTON_NORMAL &&
            b->mouse_mode != OTG_MOUSE_RELATIVE) {
            if (press) {
                bool already_down = button == 4 ? b->side_button_1_down : b->side_button_2_down;
                if (!already_down) {
                    side_button_down_state(b, button, true);
                    side_swipe_start(b, button, action);
                }
            } else {
                side_button_down_state(b, button, false);
            }
            return;
        }
    }
    /* deskflow ButtonID -> HID button bit
     * kButtonLeft=1, Middle=2, Right=3, Extra0=4, Extra1=5. */
    uint8_t bit;
    switch (button) {
        case 1: bit = 1 << 0; break; /* left */
        case 2: bit = 1 << 2; break; /* middle */
        case 3: bit = 1 << 1; break; /* right */
        case 4: bit = 1 << 3; break; /* extra0 */
        case 5: bit = 1 << 4; break; /* extra1 */
        default: return;
    }
    if (press) {
        b->mouse_buttons |= bit;
    } else {
        b->mouse_buttons &= (uint8_t)~bit;
    }
    send_mouse_state_with_touch_hover(b, 0, 0, button == 1 && !press);
}

void otg_bridge_mouse_move(struct otg_bridge *b, int16_t x, int16_t y)
{
    if (!b->active) {
        return;
    }
    int32_t tx = clamp_position(x, b->screen_w);
    int32_t ty = clamp_position(y, b->screen_h);
    if (b->side_swipe_pending) {
        update_saved_motion(b, &b->side_swipe_saved_x, &b->side_swipe_saved_y,
                            &b->side_swipe_saved_mouse_x, &b->side_swipe_saved_mouse_y,
                            tx, ty);
        b->server_x = tx;
        b->server_y = ty;
        b->have_server_pos = true;
        return;
    }
    if (b->unlock_pending) {
        update_saved_motion(b, &b->unlock_saved_x, &b->unlock_saved_y,
                            &b->unlock_saved_mouse_x, &b->unlock_saved_mouse_y,
                            tx, ty);
        b->server_x = tx;
        b->server_y = ty;
        b->have_server_pos = true;
        return;
    }
    const bool had_server_position = b->have_server_pos;
    const bool had_position = b->have_mouse_pos;
    const int32_t dx = tx - (had_server_position ? b->server_x : tx);
    const int32_t dy = ty - (had_server_position ? b->server_y : ty);
    b->server_x = tx;
    b->server_y = ty;
    b->have_server_pos = true;

    if (b->mouse_mode != OTG_MOUSE_RELATIVE) {
        if (had_server_position) {
            move_phone_pointer(b, dx, dy);
        } else {
            b->mouse_x = tx;
            b->mouse_y = ty;
            b->motion_residual_x = b->motion_residual_y = 0;
        }
        b->have_mouse_pos = true;
        send_mouse_state(b, 0, 0);
    } else if (!had_position) {
        b->mouse_x = tx;
        b->mouse_y = ty;
        b->have_mouse_pos = true;
        if (b->relative_compensation) compensated_mouse_warp(b, tx, ty);
        else mouse_warp(b, tx, ty);
        b->relative_edge_flags = OTG_RELATIVE_EDGE_MIN_X | OTG_RELATIVE_EDGE_MIN_Y;
        relative_edge_anchor(b, tx, ty);
    } else {
        b->mouse_x = tx;
        b->mouse_y = ty;
        send_mouse_move(b, dx, dy);
        relative_edge_anchor(b, tx, ty);
    }
}

void otg_bridge_mouse_rel_move(struct otg_bridge *b, int16_t dx, int16_t dy)
{
    if (!b->active) {
        return;
    }
    if (b->side_swipe_pending) {
        const int32_t tx = clamp_position(b->side_swipe_saved_x + dx, b->screen_w);
        const int32_t ty = clamp_position(b->side_swipe_saved_y + dy, b->screen_h);
        update_saved_motion(b, &b->side_swipe_saved_x, &b->side_swipe_saved_y,
                            &b->side_swipe_saved_mouse_x, &b->side_swipe_saved_mouse_y,
                            tx, ty);
        b->server_x = tx;
        b->server_y = ty;
        b->have_server_pos = true;
        return;
    }
    if (b->unlock_pending) {
        const int32_t tx = clamp_position(b->unlock_saved_x + dx, b->screen_w);
        const int32_t ty = clamp_position(b->unlock_saved_y + dy, b->screen_h);
        update_saved_motion(b, &b->unlock_saved_x, &b->unlock_saved_y,
                            &b->unlock_saved_mouse_x, &b->unlock_saved_mouse_y,
                            tx, ty);
        b->server_x = tx;
        b->server_y = ty;
        b->have_server_pos = true;
        return;
    }
    /* Locked-screen DMRM has no absolute target. Accumulate within the screen
     * so reversing after an overshoot responds immediately. The next DMMV
     * provides the authoritative position again. */
    const int32_t old_x = b->have_server_pos ? b->server_x : b->mouse_x;
    const int32_t old_y = b->have_server_pos ? b->server_y : b->mouse_y;
    const int32_t tx = clamp_position(old_x + dx, b->screen_w);
    const int32_t ty = clamp_position(old_y + dy, b->screen_h);
    const int32_t actual_dx = tx - old_x;
    const int32_t actual_dy = ty - old_y;
    b->server_x = tx;
    b->server_y = ty;
    b->have_server_pos = true;
    if (b->mouse_mode != OTG_MOUSE_RELATIVE) {
        move_phone_pointer(b, actual_dx, actual_dy);
        b->have_mouse_pos = true;
        send_mouse_state(b, 0, 0);
    } else {
        b->mouse_x = clamp_position(b->mouse_x + dx, b->screen_w);
        b->mouse_y = clamp_position(b->mouse_y + dy, b->screen_h);
        b->have_mouse_pos = true;
        if (b->relative_compensation) send_raw_relative_move(b, dx, dy, b->mouse_buttons);
        else send_mouse_move(b, dx, dy);
    }
}

void otg_bridge_mouse_wheel(struct otg_bridge *b, int16_t x, int16_t y)
{
    if (!b->active || b->unlock_pending) {
        return;
    }
    /* Mirror scrcpy's sc_hid_mouse_generate_input_from_scroll: accumulate
     * fractional scroll and emit an event once a whole notch accumulates. */
    b->residual_hscroll += (float)x / WHEEL_DELTA;
    b->residual_vscroll += (float)y / WHEEL_DELTA;

    int8_t hs = clamp_i8((int32_t)b->residual_hscroll);
    int8_t vs = clamp_i8((int32_t)b->residual_vscroll);
    b->residual_hscroll -= hs;
    b->residual_vscroll -= vs;

    if (hs == 0 && vs == 0) {
        return;
    }
    send_mouse_state(b, vs, hs);
}
