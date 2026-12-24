/* HID over GATT Report Protocol layout for the bridge's absolute-touch mode.
 * SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include "hid_report_ids.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum ble_input { BLE_KEYBOARD, BLE_POINTER, BLE_TOUCH, BLE_WHEEL, BLE_INPUT_COUNT };
/* bridge.c registers keyboard, pointer and touchscreen; BLE transports append
 * the dedicated wheel report automatically for Android 17 scrolling. */
#define BLE_BRIDGE_INPUT_COUNT BLE_WHEEL

static inline int ble_input_index(uint32_t id)
{
    switch (id) {
    case AOA_HID_ID_KEYBOARD: return BLE_KEYBOARD;
    case AOA_HID_ID_MOUSE: return BLE_POINTER;
    case OTG_HID_ID_TOUCH: return BLE_TOUCH;
    case OTG_HID_ID_WHEEL: return BLE_WHEEL;
    default: return -1;
    }
}

static inline uint8_t ble_report_id(unsigned index)
{
    const uint8_t ids[] = {AOA_HID_ID_KEYBOARD, AOA_HID_ID_MOUSE, OTG_HID_ID_TOUCH, OTG_HID_ID_WHEEL};
    return ids[index];
}

static inline size_t ble_report_size(uint32_t id)
{
    switch (id) {
    case AOA_HID_ID_MOUSE: return OTG_POINTER_REPORT_SIZE;
    case OTG_HID_ID_WHEEL: return OTG_WHEEL_REPORT_SIZE;
    default: return OTG_TOUCH_REPORT_SIZE;
    }
}

/* The USB touchscreen already has a local Report ID (1). Replace it in the
 * combined map. Its GATT value omits that byte, as required by HOGP. IPC and
 * the bridge retain the report bytes without the GATT Report ID. */
static inline size_t ble_descriptor_body(uint16_t id, const uint8_t *desc, size_t size)
{
    if (!desc || size < 7 || desc[0] != 0x05 || desc[2] != 0x09 ||
        desc[4] != 0xa1 || desc[5] != 1 || desc[size - 1] != 0xc0) return 0;
    switch (id) {
    case AOA_HID_ID_KEYBOARD: return desc[1] == 1 && desc[3] == 6 ? 6 : 0;
    case AOA_HID_ID_MOUSE: {
        /* Replace the Puck or Stylus tool's two flag bits and six padding
         * bits. The rest starts with the nested Pointer collection for
         * buttons and axes. */
        static const uint8_t tool_flags[] = {
            0xa1, 0x00, 0x09, 0x42, 0x09, 0x32,
            0x15, 0, 0x25, 1, 0x75, 1, 0x95, 2, 0x81, 2,
            0x75, 6, 0x95, 1, 0x81, 1,
        };
        const size_t body = 8 + sizeof(tool_flags);
        return size > body && desc[1] == 0x0d && desc[3] == 1 &&
               desc[6] == 0x09 && (desc[7] == 0x20 || desc[7] == 0x21) &&
               !memcmp(desc + 8, tool_flags, sizeof(tool_flags)) ? body : 0;
    }
    case OTG_HID_ID_TOUCH:
        return size > 8 && desc[1] == 0x0d && desc[3] == 4 &&
               desc[6] == 0x85 && desc[7] == 1 ? 8 : 0;
    default: return 0;
    }
}

#define BLE_REPORT_MAP_MAX 512 /* ATT attribute value limit */

static inline size_t ble_hogp_descriptor(uint16_t id, const uint8_t *desc, size_t size,
                                          uint8_t out[BLE_REPORT_MAP_MAX])
{
    /* Consumer Control passes the tools and wheel through hid-input even
     * when hid-multitouch handles the touchscreen in the same report map.
     * Both tools share a report and an input node. In Range maps to
     * BTN_TOOL_MOUSE under Puck and BTN_TOOL_PEN under Stylus. */
    static const uint8_t pointer_header[] = {
        0x05, 0x0c, 0x09, 1, 0xa1, 1, 0x85, AOA_HID_ID_MOUSE,
        0x05, 0x0d, 0x09, 0x21, 0xa1, 0,
        0x09, 0x42, 0x09, 0x32, 0x15, 0, 0x25, 1,
        0x75, 1, 0x95, 2, 0x81, 2, 0xc0,                 /* Tip, Puck in range */
        0x09, 0x20, 0xa1, 0, 0x09, 0x32, 0x15, 0, 0x25, 1,
        0x75, 1, 0x95, 1, 0x81, 2, 0xc0,                 /* Stylus in range */
        0x09, 0x21, 0xa1, 0, 0x75, 5, 0x95, 1, 0x81, 1,  /* Padding, then Pointer */
    };
    size_t body = ble_descriptor_body(id, desc, size);
    bool pointer = id == AOA_HID_ID_MOUSE;
    size_t prefix = pointer ? sizeof(pointer_header) : 8;
    if (!body || size - body > BLE_REPORT_MAP_MAX - prefix) return 0;
    if (pointer) {
        memcpy(out, pointer_header, prefix);
    } else {
        memcpy(out, desc, 6);
        out[6] = 0x85;
        out[7] = (uint8_t)id;
    }
    memcpy(out + prefix, desc + body, size - body);
    return prefix + size - body;
}

/* Separate relative mouse for Android 17 scrolling. Consumer Control passes
 * through hid-multitouch on Linux 4.9 through 7.0+ (hid-multitouch drops a
 * Generic Desktop Mouse collection). Because the touchscreen lacks a Win8
 * certification blob, hid-multitouch sets HID_QUIRK_MULTI_INPUT so Report ID 5
 * gets its own evdev node with BTN_LEFT..BTN_BACK and REL_X/Y/WHEEL/HWHEEL,
 * which Android EventHub/InputReader maps to CursorInputMapper. */
static inline size_t ble_wheel_hogp_descriptor(uint8_t out[BLE_REPORT_MAP_MAX])
{
    static const uint8_t wheel_desc[] = {
        0x05, 0x0c,       /* Usage Page (Consumer) */
        0x09, 0x01,       /* Usage (Consumer Control) */
        0xa1, 0x01,       /* Collection (Application) */
        0x85, OTG_HID_ID_WHEEL, /* Report ID (5) */
        0x05, 0x01,       /* Usage Page (Generic Desktop) */
        0x09, 0x01,       /* Usage (Pointer) */
        0xa1, 0x00,       /* Collection (Physical) */
        0x05, 0x09,       /* Usage Page (Buttons) */
        0x19, 0x01,       /* Usage Minimum (1) */
        0x29, 0x07,       /* Usage Maximum (7) */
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
        0x25, 0x7f,       /* Logical Maximum (127) */
        0x75, 0x08,       /* Report Size (8) */
        0x95, 0x03,       /* Report Count (3) */
        0x81, 0x06,       /* Input (Data, Variable, Relative): X, Y, Wheel */
        0x05, 0x0c,       /* Usage Page (Consumer Page) */
        0x0a, 0x38, 0x02, /* Usage (AC Pan) */
        0x15, 0x81,       /* Logical Minimum (-127) */
        0x25, 0x7f,       /* Logical Maximum (127) */
        0x75, 0x08,       /* Report Size (8) */
        0x95, 0x01,       /* Report Count (1) */
        0x81, 0x06,       /* Input (Data, Variable, Relative): AC Pan */
        0xc0,             /* End Collection (Physical) */
        0xc0,             /* End Collection (Application) */
    };
    memcpy(out, wheel_desc, sizeof(wheel_desc));
    return sizeof(wheel_desc);
}

static inline bool ble_has_wheel(const uint8_t *pointer)
{
    return pointer[OTG_POINTER_WHEEL_OFFSET] || pointer[OTG_POINTER_PAN_OFFSET];
}

static inline void ble_split_wheel_report(const uint8_t *pointer,
                                          uint8_t clean_pointer[OTG_POINTER_REPORT_SIZE],
                                          uint8_t wheel[OTG_WHEEL_REPORT_SIZE])
{
    memcpy(clean_pointer, pointer, OTG_POINTER_REPORT_SIZE);
    clean_pointer[OTG_POINTER_WHEEL_OFFSET] = 0;
    clean_pointer[OTG_POINTER_PAN_OFFSET] = 0;
    memset(wheel, 0, OTG_WHEEL_REPORT_SIZE);
    wheel[3] = pointer[OTG_POINTER_WHEEL_OFFSET];
    wheel[4] = pointer[OTG_POINTER_PAN_OFFSET];
}

static inline bool ble_valid_report(uint32_t id, const uint8_t *data, size_t size)
{
    return data && ble_input_index(id) >= 0 && size == ble_report_size(id) &&
           (id != OTG_HID_ID_TOUCH || data[0] == 1);
}

static inline bool ble_drag_motion(const uint8_t *previous, const uint8_t *next)
{
    return previous[1] == 1 && next[1] == 1 && previous[2] == next[2] &&
           previous[7] == 1 && next[7] == 1;
}

static inline bool ble_coordinate_motion(unsigned index, const uint8_t *previous, const uint8_t *next)
{
    if (index == BLE_TOUCH) return ble_drag_motion(previous, next);
    return index == BLE_POINTER && previous[0] == next[0] && previous[1] == next[1] &&
           !next[OTG_POINTER_WHEEL_OFFSET] && !next[OTG_POINTER_PAN_OFFSET];
}
