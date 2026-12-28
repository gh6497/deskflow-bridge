/* Android local UHID transport.  It writes Linux uhid_event records directly
 * to the phone's /dev/uhid from the Shizuku or root process.
 * SPDX-License-Identifier: Apache-2.0 */
#ifndef DESKFLOW_BRIDGE_ANDROID_UHID_LOCAL_H
#define DESKFLOW_BRIDGE_ANDROID_UHID_LOCAL_H

#include <stdbool.h>
#include <stdint.h>

#include "bridge.h"

#define OTG_ANDROID_UHID_ID_WAKE 3

struct otg_android_uhid {
    int fds[OTG_HID_ID_WHEEL + 1];
    uint32_t registered;
    enum otg_mouse_mode mouse_mode;
    char device_path[256];
    uint8_t deferred_mouse_desc[4096];
    uint16_t deferred_mouse_size;
    bool touch_down;
    bool wheel_mouse;
};

bool otg_android_uhid_open(struct otg_android_uhid *hid,
                           enum otg_mouse_mode mouse_mode,
                           const char *path);
void otg_android_uhid_close(struct otg_android_uhid *hid);
void otg_android_uhid_set_wheel_enabled(struct otg_android_uhid *hid, bool enabled);
bool otg_android_uhid_wake(struct otg_android_uhid *hid);
double otg_android_uhid_cursor_scale(const struct otg_android_uhid *hid);
const struct otg_hid_transport_ops *otg_android_uhid_ops(void);

#endif
