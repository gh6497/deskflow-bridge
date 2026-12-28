/*
 * bridge.h - glue between the Deskflow event stream and the AOA HID device.
 *
 * Maintains the current keyboard / mouse state and translates Deskflow events
 * into USB HID input reports.  The keyboard and relative mouse follow scrcpy;
 * the absolute pointer uses an HID tablet to avoid Android mouse acceleration.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef DESKFLOW_BRIDGE_BRIDGE_H
#define DESKFLOW_BRIDGE_BRIDGE_H

#include <stdbool.h>
#include <stdint.h>

#include "android_compat.h"
#include "hid_report_ids.h"
#include "relative_pointer.h"

#ifndef OTG_NO_AOA
#include "aoa_hid.h"
#else
/* Android's local UHID build does not link libusb.  The AOA state is kept in
 * the public bridge layout for source compatibility, but is never used by the
 * transport-only entry point. */
struct aoa_hid {
    int unused;
};
#define AOA_KEYBOARD_REPORT_SIZE OTG_KEYBOARD_REPORT_SIZE
#define AOA_MOUSE_REPORT_SIZE 5
#define AOA_ABSOLUTE_MOUSE_REPORT_SIZE OTG_POINTER_REPORT_SIZE
#endif

/*
 * HID transport contract.  The bridge owns the report state and encoding;
 * transports only publish descriptors and deliver complete input reports.
 * `ready` is deliberately separate from a successful open: BLE is not ready
 * until the phone has subscribed to all its input characteristics.
 */
struct otg_hid_transport_ops {
    bool (*register_report)(void *ctx, uint16_t id,
                            const uint8_t *desc, uint16_t desc_size);
    bool (*send)(void *ctx, uint16_t id, const uint8_t *data, uint16_t size);
    bool (*poll)(void *ctx);
    bool (*ready)(void *ctx);
    void (*close)(void *ctx);
    const char *(*identity)(void *ctx);
    /* Optional: end the screen visit after sending the final pointer report. */
    bool (*end_pointer)(void *ctx);
    /* UHID can use 16-bit relative X/Y reports. AOA and BLE keep 8-bit reports. */
    bool wide_relative;
};

enum otg_mouse_mode {
    OTG_MOUSE_ABSOLUTE,
    OTG_MOUSE_RELATIVE,
    OTG_MOUSE_ABSOLUTE_MOUSE,
    OTG_MOUSE_ABSOLUTE_TOUCH,
};

#define OTG_WIDE_MOUSE_REPORT_SIZE 7

enum otg_relative_edge_flag {
    OTG_RELATIVE_EDGE_MIN_X = 1u << 0,
    OTG_RELATIVE_EDGE_MAX_X = 1u << 1,
    OTG_RELATIVE_EDGE_MIN_Y = 1u << 2,
    OTG_RELATIVE_EDGE_MAX_Y = 1u << 3,
};

enum otg_middle_button_action {
    OTG_MIDDLE_BUTTON_NORMAL,
    OTG_MIDDLE_BUTTON_HOME,
};

enum otg_right_button_action {
    OTG_RIGHT_BUTTON_NORMAL,
    OTG_RIGHT_BUTTON_BACK,
};

enum otg_side_button_action {
    OTG_SIDE_BUTTON_NORMAL,
    OTG_SIDE_BUTTON_SWIPE_UP,
    OTG_SIDE_BUTTON_SWIPE_DOWN,
};

struct otg_bridge {
    struct aoa_hid aoa;
    const struct otg_hid_transport_ops *transport_ops;
    void *transport_ctx;
    bool external_transport;

    /* keyboard state */
    uint8_t hid_mods;         /* HID modifier byte (bits 0..7) */
    /* A main key and its keypad alias can hold the same HID usage. Bit 0
     * tracks the main key and bit 1 the keypad. Each has its own release ID. */
    uint8_t keys[0x74];
    uint16_t key_buttons[0x74][2];

    /* mouse state */
    enum otg_mouse_mode mouse_mode;
    struct otg_android_pointer_features android_features;
    bool ble_pointer;
    bool touch_down;
    uint8_t touch_rotation;
    uint8_t last_absolute_mouse_state[6]; /* range, buttons and X/Y */
    enum otg_middle_button_action middle_button_action;
    bool middle_button_home_down;
    enum otg_right_button_action right_button_action;
    bool right_button_back_down;
    enum otg_side_button_action side_button_1_action;
    enum otg_side_button_action side_button_2_action;
    uint8_t side_swipe_distance_percent;
    bool side_button_1_down;
    bool side_button_2_down;
    bool side_swipe_pending;
    uint8_t side_swipe_button;
    uint8_t side_swipe_saved_buttons;
    int32_t side_swipe_start_y;
    int32_t side_swipe_target_y;
    int32_t side_swipe_saved_x, side_swipe_saved_y;
    int32_t side_swipe_saved_mouse_x, side_swipe_saved_mouse_y;
    unsigned side_swipe_step;
    uint64_t side_swipe_due_ms;
    uint8_t mouse_buttons;    /* HID button byte */
    int32_t mouse_x, mouse_y; /* current phone pointer position */
    int32_t server_x, server_y; /* latest Deskflow absolute cursor position */
    bool have_mouse_pos;
    bool have_server_pos;
    /* Edges already anchored by an outward relative report. */
    uint8_t relative_edge_flags;
    bool relative_compensation;
    struct otg_relative_pointer relative_pointer;
    /*
     * True between "enter" and "leave", i.e. while the phone is the screen
     * the server is sending mouse events for.  Motion received outside that
     * window is dropped instead of being replayed to the device.
     */
    bool active;
    /* Virtual screen size reported to the server.  Absolute mode maps this
     * rectangle to the tablet's common logical range, independent of Android's
     * display resolution and mouse speed. */
    int32_t screen_w, screen_h;
    float residual_hscroll;
    float residual_vscroll;

    /* Optional, experimental numeric PIN unlock sequence.  The PIN is kept
     * only in the bridge process and is never included in diagnostic output. */
    char unlock_pin[33];
    bool unlock_attempted;
    bool unlock_pending; /* Synthetic unlock owns reports; track motion, drop actions. */
    bool unlock_adb_gated;
    bool unlock_with_space;
    uint64_t unlock_due_ms;
    unsigned unlock_phase;
    unsigned unlock_swipe_step;
    int32_t unlock_saved_x, unlock_saved_y; /* Latest server position, not swipe position. */
    int32_t unlock_saved_mouse_x, unlock_saved_mouse_y;
    double sensitivity_multiplier;
    double motion_residual_x, motion_residual_y;
};

/*
 * Open the Android device over USB and register the HID keyboard + mouse.
 *
 * `screen_w`/`screen_h` must be in 1..32767 (Deskflow signed coordinates).
 * Absolute mode scales these coordinates to the full Android display; its
 * optional sensitivity multiplier scales motion deltas before clamping.
 * Relative compatibility mode additionally assumes matching display bounds
 * and unaccelerated 1:1 motion, which Android does not normally guarantee.
 * Returns 0 on success, non-zero on failure.
 */
int otg_bridge_open(struct otg_bridge *b, const char *serial,
                    int32_t screen_w, int32_t screen_h,
                    enum otg_mouse_mode mouse_mode);
int otg_bridge_open_with_options(struct otg_bridge *b, const char *serial,
                                 int32_t screen_w, int32_t screen_h,
                                 enum otg_mouse_mode mouse_mode,
                                 const struct otg_android_pointer_features *features);

/* Open the bridge with a caller-owned transport (used by Linux BLE). */
int otg_bridge_open_transport(struct otg_bridge *b,
                              const struct otg_hid_transport_ops *ops,
                              void *ctx, int32_t screen_w, int32_t screen_h,
                              enum otg_mouse_mode mouse_mode);
int otg_bridge_open_transport_with_options(struct otg_bridge *b,
                                           const struct otg_hid_transport_ops *ops,
                                           void *ctx, int32_t screen_w, int32_t screen_h,
                                           enum otg_mouse_mode mouse_mode,
                                           const struct otg_android_pointer_features *features);

void otg_bridge_close(struct otg_bridge *b);

/* Event handlers (driven by the deskflow client callbacks). */
void otg_bridge_enter(struct otg_bridge *b, int16_t x, int16_t y, uint16_t mask);
void otg_bridge_leave(struct otg_bridge *b);
/* Configure an experimental numeric PIN sequence sent once after enter. */
bool otg_bridge_set_unlock_pin(struct otg_bridge *b, const char *pin);
void otg_bridge_set_unlock_adb_gated(struct otg_bridge *b, bool gated);
void otg_bridge_set_unlock_with_space(struct otg_bridge *b, bool with_space);
void otg_bridge_unlock_adb_state(struct otg_bridge *b, bool valid, bool locked);
void otg_bridge_unlock_tick(struct otg_bridge *b);
void otg_bridge_key(struct otg_bridge *b, uint32_t keyid, bool down);
void otg_bridge_key_event(struct otg_bridge *b, uint32_t keyid, uint16_t button,
                          uint16_t mask, bool layout_known, bool down);
/* Release a cancelled clipboard input barrier without disturbing pointer state. */
void otg_bridge_release_keyboard(struct otg_bridge *b);
void otg_bridge_mouse_button(struct otg_bridge *b, uint8_t button, bool press);
void otg_bridge_set_touch_rotation(struct otg_bridge *b, uint8_t rotation);
/* Configure Android Meta+Enter (Home). Must be set while idle. */
void otg_bridge_set_middle_button_action(struct otg_bridge *b,
                                         enum otg_middle_button_action action);
/* Configure the mouse side button as Android Back. Must be set while idle. */
void otg_bridge_set_right_button_action(struct otg_bridge *b,
                                        enum otg_right_button_action action);
/* Configure Deskflow Extra0/Extra1 (mouse buttons 4/5). */
void otg_bridge_set_side_button_action(struct otg_bridge *b, uint8_t button,
                                       enum otg_side_button_action action);
/* Configure the synthetic swipe distance as a percentage of screen height. */
void otg_bridge_set_side_swipe_distance(struct otg_bridge *b, uint8_t percent);
/* Configure absolute-mode motion scaling. Must be set while the bridge is idle. */
bool otg_bridge_set_sensitivity(struct otg_bridge *b, double multiplier);
/* Configure Android relative-pointer compensation. Must be set while idle. */
bool otg_bridge_set_relative_pointer_config(
    struct otg_bridge *b, const struct otg_relative_pointer_config *config);
/* Apply a resolved Android compatibility profile. HID descriptors must already
 * match this profile for USB/UHID. BLE descriptors contain both hover tools,
 * so the profile can also change while the provider is parked. */
void otg_bridge_set_android_features(struct otg_bridge *b,
                                     const struct otg_android_pointer_features *features);
/* The BLE report map can select the pen tool for legacy absolute positioning. */
void otg_bridge_set_ble_pointer(struct otg_bridge *b);
void otg_bridge_mouse_move(struct otg_bridge *b, int16_t x, int16_t y);
void otg_bridge_mouse_rel_move(struct otg_bridge *b, int16_t dx, int16_t dy);
void otg_bridge_mouse_wheel(struct otg_bridge *b, int16_t x, int16_t y);

/*
 * Periodic health check: returns true if the USB device is still connected.
 * Called from the event-loop idle callback so a phone unplug is noticed and
 * the connection to the deskflow server can be torn down (which lets the
 * server return the cursor to the primary screen).
 */
bool otg_bridge_check(struct otg_bridge *b);

/* Whether the transport can currently accept input reports. */
bool otg_bridge_ready(const struct otg_bridge *b);
const char *otg_bridge_identity(const struct otg_bridge *b);
/* Drop input state without reopening HID; best-effort release if still ready. */
void otg_bridge_reset_input(struct otg_bridge *b);

/* Release any drag before switching coordinate spaces; preserve keyboard and
 * transport registration. The caller gates old Deskflow motion until CIAK. */
bool otg_bridge_resize(struct otg_bridge *b, int32_t width, int32_t height);

#endif /* DESKFLOW_BRIDGE_BRIDGE_H */
