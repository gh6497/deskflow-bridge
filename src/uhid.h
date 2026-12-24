/* scrcpy UHID transport; descriptors/reports remain owned by bridge.c.
 * SPDX-License-Identifier: Apache-2.0 */
#ifndef OTG_UHID_H
#define OTG_UHID_H
#include "bridge.h"
#include "clipboard.h"

/* Separate System Control device: wake-only, never Power/Sleep or text input. */
#define OTG_UHID_ID_WAKE 3
/* Android 17 dispatches wheel input through a standard mouse, not the
 * absolute Digitizer/Puck mapper. This device carries zero X/Y
 * motion and the original vertical/horizontal wheel deltas. */
#define OTG_UHID_ID_WHEEL OTG_HID_ID_WHEEL

struct otg_uhid {
    struct otg_clipboard_channel *channel;
    unsigned registered;
    enum otg_mouse_mode mouse_mode;
    uint8_t deferred_mouse_desc[128];
    uint16_t deferred_mouse_size;
    uint8_t pointer_state[2]; /* flags and buttons from the last absolute report */
    bool touch_down;
};
void otg_uhid_init(struct otg_uhid *hid, struct otg_clipboard_channel *channel,
                   enum otg_mouse_mode mouse_mode);
bool otg_uhid_wake(struct otg_uhid *hid);
const struct otg_hid_transport_ops *otg_uhid_ops(void);
#endif
