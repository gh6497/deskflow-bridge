/* HID device IDs shared by the bridge and its transports. SPDX-License-Identifier: Apache-2.0 */
#pragma once

#define AOA_HID_ID_KEYBOARD 1
#define AOA_HID_ID_MOUSE    2
/* ID 3 is the UHID system wake device. */
#define OTG_HID_ID_TOUCH    4
/* Dedicated standard relative mouse for Android 17 wheel/pan scrolling. */
#define OTG_HID_ID_WHEEL    5
/* Keyboard and touchscreen reports remain eight bytes. The absolute pointer
 * keeps two constant padding bytes so its wheel and pan fields share the
 * report layout used by the transports. */
#define OTG_KEYBOARD_REPORT_SIZE 8
#define OTG_POINTER_REPORT_SIZE  10
#define OTG_TOUCH_REPORT_SIZE    8
#define OTG_WHEEL_REPORT_SIZE    5
#define OTG_REPORT_MAX_SIZE      OTG_POINTER_REPORT_SIZE

#define OTG_POINTER_FLAGS_OFFSET  0
#define OTG_POINTER_BUTTONS_OFFSET 1
#define OTG_POINTER_X_OFFSET      2
#define OTG_POINTER_Y_OFFSET      4
#define OTG_POINTER_PADDING_OFFSET 6
#define OTG_POINTER_WHEEL_OFFSET  8
#define OTG_POINTER_PAN_OFFSET    9

/* BLE Report ID 2 adds a pen range bit in the absolute pointer report's padding. */
#define OTG_HID_POINTER_STYLUS_IN_RANGE 0x04
