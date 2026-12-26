/* Android entry point for the shared Deskflow bridge engine.
 * SPDX-License-Identifier: Apache-2.0 */
#ifndef DESKFLOW_BRIDGE_ANDROID_ENGINE_H
#define DESKFLOW_BRIDGE_ANDROID_ENGINE_H

#include <stdint.h>

struct otg_android_engine;

struct otg_android_engine *otg_android_engine_start(
    const char *host, uint16_t port, const char *name,
    int32_t width, int32_t height, int mouse_mode, int android_api,
    int transport_fd);
void otg_android_engine_stop(struct otg_android_engine *engine);
const char *otg_android_engine_status(struct otg_android_engine *engine);

#endif
