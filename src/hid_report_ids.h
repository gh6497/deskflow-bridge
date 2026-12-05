/* HID device IDs shared by the bridge and its transports. SPDX-License-Identifier: Apache-2.0 */
#pragma once

#define AOA_HID_ID_KEYBOARD 1
#define AOA_HID_ID_MOUSE    2
/* ID 3 is the UHID system wake device. */
#define OTG_HID_ID_TOUCH    4
/* Keyboard and touchscreen reports remain eight bytes.  The absolute pointer
 * also carries relative X/Y so Android can classify it as a cursor device and
 * route wheel and side-button events through its normal mouse mapper. */
#define OTG_KEYBOARD_REPORT_SIZE 8
#define OTG_POINTER_REPORT_SIZE  10
#define OTG_TOUCH_REPORT_SIZE    8
#define OTG_REPORT_MAX_SIZE      OTG_POINTER_REPORT_SIZE

#define OTG_POINTER_FLAGS_OFFSET  0
#define OTG_POINTER_BUTTONS_OFFSET 1
#define OTG_POINTER_X_OFFSET      2
#define OTG_POINTER_Y_OFFSET      4
#define OTG_POINTER_REL_X_OFFSET  6
#define OTG_POINTER_REL_Y_OFFSET  7
#define OTG_POINTER_WHEEL_OFFSET  8
#define OTG_POINTER_PAN_OFFSET    9

/* BLE Report ID 2 adds a pen range bit in the absolute pointer report's padding. */
#define OTG_HID_POINTER_STYLUS_IN_RANGE 0x04
