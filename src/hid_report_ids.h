/* HID device IDs shared by the bridge and its transports. SPDX-License-Identifier: Apache-2.0 */
#pragma once

#define AOA_HID_ID_KEYBOARD 1
#define AOA_HID_ID_MOUSE    2
/* ID 3 is the UHID system wake device. */
#define OTG_HID_ID_TOUCH    4

/* BLE Report ID 2 adds a pen range bit in the absolute pointer report's padding. */
#define OTG_HID_POINTER_STYLUS_IN_RANGE 0x04
