/* Android wm/InputReader display discovery; no video or extra scrcpy socket.
 * SPDX-License-Identifier: Apache-2.0 */
#ifndef OTG_ADB_DISPLAY_H
#define OTG_ADB_DISPLAY_H
#include <stdbool.h>

struct otg_display_sample {
    int width, height, rotation, android_api;
    int pointer_speed;
    double cursor_scale;
};
struct otg_display_size {
    int width, height, virtual_width, virtual_height, rotation, android_api;
    int pointer_speed;
    double cursor_scale;
};
bool otg_display_parse(const char *text, struct otg_display_sample *sample);

/* Query the API before HID registration so a profile can select its complete
 * descriptor. Returns false when the target is unavailable or the value is
 * invalid. */
bool otg_android_query_api(const char *adb, const char *serial, int *api);

struct otg_display_monitor;
/* No ADB command is run until poll. All queries are asynchronous, bounded and
 * directed at this exact transport. The initial virtual axes retain scaling. */
struct otg_display_monitor *otg_display_monitor_create(const char *adb, const char *serial,
                                                      int width, int height);
bool otg_display_monitor_poll(struct otg_display_monitor *monitor, struct otg_display_size *size);
void otg_display_monitor_request_lock(struct otg_display_monitor *monitor);
bool otg_display_monitor_take_lock_state(struct otg_display_monitor *monitor,
                                         bool *valid, bool *locked);
void otg_display_monitor_prefer_companion(struct otg_display_monitor *monitor);
void otg_display_monitor_destroy(struct otg_display_monitor *monitor);
#endif
