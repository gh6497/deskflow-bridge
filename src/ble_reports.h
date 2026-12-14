/* HID over GATT Report Protocol layout for the bridge's absolute-touch mode.
 * SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include "hid_report_ids.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum ble_input { BLE_KEYBOARD, BLE_POINTER, BLE_TOUCH, BLE_INPUT_COUNT };

static inline int ble_input_index(uint32_t id)
{
    switch (id) {
    case AOA_HID_ID_KEYBOARD: return BLE_KEYBOARD;
    case AOA_HID_ID_MOUSE: return BLE_POINTER;
    case OTG_HID_ID_TOUCH: return BLE_TOUCH;
    default: return -1;
    }
}

static inline uint8_t ble_report_id(unsigned index)
{
    const uint8_t ids[] = {AOA_HID_ID_KEYBOARD, AOA_HID_ID_MOUSE, OTG_HID_ID_TOUCH};
    return ids[index];
}

static inline size_t ble_report_size(uint32_t id)
{
    return id == AOA_HID_ID_MOUSE ? OTG_POINTER_REPORT_SIZE : OTG_TOUCH_REPORT_SIZE;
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
