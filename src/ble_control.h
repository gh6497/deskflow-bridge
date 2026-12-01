/* GUI discovery/attach and parked Windows BLE session control.
 * SPDX-License-Identifier: Apache-2.0 */
#ifndef OTG_BLE_CONTROL_H
#define OTG_BLE_CONTROL_H
#include <stdbool.h>
#include <stddef.h>

enum otg_ble_control_phase { OTG_BLE_ACTIVE, OTG_BLE_PAUSING, OTG_BLE_IDLE };
#define OTG_BLE_ADB_FIELD_SIZE 4096
struct otg_ble_adb_settings {
    char path[OTG_BLE_ADB_FIELD_SIZE], target[OTG_BLE_ADB_FIELD_SIZE];
    char server[OTG_BLE_ADB_FIELD_SIZE], version[OTG_BLE_ADB_FIELD_SIZE];
    char unlock_pin[33];
    bool audio, clipboard, unlock_with_space;
    unsigned audio_gain_db;
};
struct otg_ble_control {
    enum otg_ble_control_phase phase;
    bool stop;
    bool discover;
    bool attached;
    char host[1025], name[256];
    char line[1536 + 8 * OTG_BLE_ADB_FIELD_SIZE]; // Hex-encoded ADB fields.
    unsigned port, width, height, sensitivity_centi;
    bool absolute_per_axis;
    bool middle_button_home;
    bool right_button_back;
    unsigned side_button_1_action;
    unsigned side_button_2_action;
    unsigned side_swipe_distance_percent;
    bool adb_pending;
    struct otg_ble_adb_settings adb;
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
 * A full attach may include a per-axis/common-axis field followed by ADB settings:
 * audio gain (or off), clipboard (0/1), hex-encoded ADB path, target, scrcpy server
 * and version, optional PIN, and space/swipe. PINs only travel on the private pipe.
 * discover uses the same fields as resume and requests the identity/attach
 * handshake again. Both are accepted only after the release/drain acknowledgement. The peer
 * and HID descriptors are deliberately immutable for this provider lifetime. */
bool otg_ble_control_feed(struct otg_ble_control *c, const char *bytes, size_t size);
#endif
