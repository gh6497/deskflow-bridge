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

/* The USB touchscreen already has a local Report ID (1). Replace it in the
 * combined map. Its GATT value omits that byte, as required by HOGP. IPC and
 * the bridge retain the original eight bytes on all three channels. */
static inline size_t ble_descriptor_body(uint16_t id, const uint8_t *desc, size_t size)
{
    if (!desc || size < 7 || desc[0] != 0x05 || desc[2] != 0x09 ||
        desc[4] != 0xa1 || desc[5] != 1 || desc[size - 1] != 0xc0) return 0;
    switch (id) {
    case AOA_HID_ID_KEYBOARD: return desc[1] == 1 && desc[3] == 6 ? 6 : 0;
    case AOA_HID_ID_MOUSE:
        return size > 8 && desc[1] == 0x0d && desc[3] == 1 &&
               desc[6] == 0x09 && desc[7] == 0x21 ? 6 : 0; /* Puck */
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
    size_t body = ble_descriptor_body(id, desc, size);
    bool pointer = id == AOA_HID_ID_MOUSE;
    size_t prefix = pointer ? 10 : 8;
    if (!body || size - body > BLE_REPORT_MAP_MAX - prefix) return 0;
    memcpy(out, desc, 6);
    out[6] = 0x85;
    out[7] = (uint8_t)id;
    if (pointer) {
        /* hid-multitouch filters generic Digitizer applications. Its 4.14
         * touchpad mapper also consumes the Puck as a finger and drops the
         * wheel. Consumer Control (0x0c/0x01) passes the fields to hid-input
         * on both older and newer kernels. Restore the Digitizers page for
         * the physical Puck so In Range maps to BTN_TOOL_MOUSE. */
        out[1] = 0x0c;
        out[8] = 0x05;
        out[9] = 0x0d;
    }
    memcpy(out + prefix, desc + body, size - body);
    return prefix + size - body;
}

static inline bool ble_valid_report(uint32_t id, const uint8_t *data, size_t size)
{
    return data && size == 8 && ble_input_index(id) >= 0 &&
           (id != OTG_HID_ID_TOUCH || data[0] == 1);
}

static inline bool ble_drag_motion(const uint8_t previous[8], const uint8_t next[8])
{
    return previous[1] == 1 && next[1] == 1 && previous[2] == next[2] &&
           previous[7] == 1 && next[7] == 1;
}

static inline bool ble_coordinate_motion(unsigned index, const uint8_t previous[8], const uint8_t next[8])
{
    if (index == BLE_TOUCH) return ble_drag_motion(previous, next);
    return index == BLE_POINTER && previous[0] == next[0] && previous[1] == next[1] &&
           !next[6] && !next[7];
}
