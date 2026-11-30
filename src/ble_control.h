/* GUI discovery/attach and parked Windows BLE session control.
 * SPDX-License-Identifier: Apache-2.0 */
#ifndef OTG_BLE_CONTROL_H
#define OTG_BLE_CONTROL_H
#include <stdbool.h>
#include <stddef.h>

enum otg_ble_control_phase { OTG_BLE_ACTIVE, OTG_BLE_PAUSING, OTG_BLE_IDLE };
struct otg_ble_control {
    enum otg_ble_control_phase phase;
    bool stop;
    bool discover;
    bool attached;
    char host[1025], name[256], line[1536];
    unsigned port, width, height, sensitivity_centi;
    bool absolute_per_axis;
    bool middle_button_home;
    bool right_button_back;
    unsigned side_button_1_action;
    unsigned side_button_2_action;
    unsigned side_swipe_distance_percent;
    size_t used;
};
/* Commands are bounded UTF-8 lines: pause, stop, or
 * resume<TAB>host<TAB>port<TAB>screen<TAB>width<TAB>height<TAB>middle-action
 * [<TAB>right-action<TAB>side-1-action<TAB>side-2-action<TAB>distance-percent
 * <TAB>sensitivity-hundredths [<TAB>per-axis]].
 * Legacy commands without the optional fields default to normal actions and
 * a 17 percent swipe distance, 1x sensitivity and common axis scaling.
 * attach uses the same settings on both platforms. A legacy attach with only
 * host, port, screen, width, height and optional per-axis keeps the launch mappings.
 * discover uses the same fields as resume and requests the identity/attach
 * handshake again. Both are accepted only after the release/drain acknowledgement. The peer
 * and HID descriptors are deliberately immutable for this provider lifetime. */
bool otg_ble_control_feed(struct otg_ble_control *c, const char *bytes, size_t size);
#endif
