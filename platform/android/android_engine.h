/* Android entry point for the shared Deskflow bridge engine.
 * SPDX-License-Identifier: Apache-2.0 */
#ifndef DESKFLOW_BRIDGE_ANDROID_ENGINE_H
#define DESKFLOW_BRIDGE_ANDROID_ENGINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct otg_android_engine;

struct otg_android_engine *otg_android_engine_start(
    const char *host, uint16_t port, const char *name,
    int32_t width, int32_t height, int mouse_mode, int android_api,
    int transport_fd, double sensitivity, int pointer_speed, double cursor_scale,
    bool clipboard_enabled,
    const char *unlock_pin);
void otg_android_engine_update_display(struct otg_android_engine *engine,
                                       int32_t width, int32_t height, int rotation);
void otg_android_engine_set_clipboard_enabled(struct otg_android_engine *engine,
                                              bool enabled);
bool otg_android_engine_take_unlock_request(struct otg_android_engine *engine);
void otg_android_engine_set_unlock_state(struct otg_android_engine *engine,
                                         bool valid, bool locked);
int otg_android_engine_set_clipboard(struct otg_android_engine *engine,
                                     const char *text, size_t size);
char *otg_android_engine_take_clipboard(struct otg_android_engine *engine);
void otg_android_engine_stop(struct otg_android_engine *engine);
const char *otg_android_engine_status(struct otg_android_engine *engine);

#endif
