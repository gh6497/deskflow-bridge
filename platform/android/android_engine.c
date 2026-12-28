/* Shared Deskflow protocol and bridge engine hosted by the Android Shizuku
 * process. The normal APK controls this object through AIDL.
 * SPDX-License-Identifier: Apache-2.0 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "android_engine.h"

#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "android_compat.h"
#include "bridge.h"
#include "clipboard.h"
#include "deskflow_client.h"
#include "uhid_local.h"

struct otg_android_engine {
    pthread_t thread;
    bool thread_started;
    volatile sig_atomic_t stop;
    pthread_mutex_t lock;
    char status[32];
    char *host;
    char *name;
    uint16_t port;
    int32_t width;
    int32_t height;
    enum otg_mouse_mode mouse_mode;
    int android_api;
    double sensitivity;
    int pointer_speed;
    double cursor_scale;
    char *unlock_pin;
    struct otg_bridge bridge;
    struct otg_android_uhid uhid;
    int transport_fd;
    bool clipboard_enabled;
    bool clipboard_applied;
    bool unlock_query_pending;
    bool unlock_state_pending;
    bool unlock_state_valid;
    bool unlock_state_locked;
    bool display_pending;
    int32_t pending_width, pending_height;
    int pending_rotation;
    df_client *client;
    char *pending_clipboard_out;
    size_t pending_clipboard_out_size;
    char *last_phone_clipboard;
    size_t last_phone_clipboard_size;
    char *pending_clipboard_in;
};

static struct otg_android_engine *active_engine;

static void set_status(struct otg_android_engine *engine, const char *status)
{
    pthread_mutex_lock(&engine->lock);
    snprintf(engine->status, sizeof(engine->status), "%s", status);
    pthread_mutex_unlock(&engine->lock);
}

static int stop_requested(void)
{
    return active_engine && active_engine->stop;
}

static void cb_connected(void *ud)
{
    set_status(ud, "connected");
}

static void cb_enter(void *ud, int16_t x, int16_t y, uint32_t seq, uint16_t mask)
{
    struct otg_android_engine *engine = ud;
    (void)seq;
    if (otg_android_uhid_wake(&engine->uhid)) {
        otg_bridge_enter(&engine->bridge, x, y, mask);
        if (engine->unlock_pin && engine->unlock_pin[0]) {
            pthread_mutex_lock(&engine->lock);
            engine->unlock_query_pending = true;
            pthread_mutex_unlock(&engine->lock);
        }
    }
}

static void cb_leave(void *ud)
{
    otg_bridge_leave(&((struct otg_android_engine *)ud)->bridge);
}

static void cb_key_down(void *ud, uint32_t keyid, uint16_t mask,
                        uint16_t button, const char *language)
{
    struct otg_android_engine *engine = ud;
    otg_bridge_key_event(&engine->bridge, keyid, button, mask,
                         language != NULL, true);
}

static void cb_key_up(void *ud, uint32_t keyid, uint16_t button)
{
    struct otg_android_engine *engine = ud;
    otg_bridge_key_event(&engine->bridge, keyid, button, 0, false, false);
}

static void cb_mouse_down(void *ud, uint8_t button)
{
    otg_bridge_mouse_button(&((struct otg_android_engine *)ud)->bridge, button, true);
}

static void cb_mouse_up(void *ud, uint8_t button)
{
    otg_bridge_mouse_button(&((struct otg_android_engine *)ud)->bridge, button, false);
}

static void cb_mouse_move(void *ud, int16_t x, int16_t y)
{
    otg_bridge_mouse_move(&((struct otg_android_engine *)ud)->bridge, x, y);
}

static void cb_mouse_rel_move(void *ud, int16_t dx, int16_t dy)
{
    otg_bridge_mouse_rel_move(&((struct otg_android_engine *)ud)->bridge, dx, dy);
}

static void cb_mouse_wheel(void *ud, int16_t x, int16_t y)
{
    otg_bridge_mouse_wheel(&((struct otg_android_engine *)ud)->bridge, x, y);
}

static void cb_clipboard(void *ud, const char *text, size_t size)
{
    struct otg_android_engine *engine = ud;
    if (!otg_clipboard_valid_text(text, size)) return;
    char *copy = malloc(size + 1);
    if (!copy) return;
    if (size) memcpy(copy, text, size);
    copy[size] = '\0';
    pthread_mutex_lock(&engine->lock);
    if (!engine->clipboard_enabled) {
        pthread_mutex_unlock(&engine->lock);
        free(copy);
        return;
    }
    free(engine->pending_clipboard_in);
    engine->pending_clipboard_in = copy;
    pthread_mutex_unlock(&engine->lock);
}

static void cb_disconnected(void *ud)
{
    struct otg_android_engine *engine = ud;
    if (!engine->stop) set_status(engine, "connecting");
}

static int cb_idle(void *ud)
{
    struct otg_android_engine *engine = ud;
    return engine->stop || !otg_bridge_check(&engine->bridge);
}

static int cb_tick(void *ud)
{
    struct otg_android_engine *engine = ud;
    bool unlock_state_pending;
    bool unlock_state_valid;
    bool unlock_state_locked;
    pthread_mutex_lock(&engine->lock);
    unlock_state_pending = engine->unlock_state_pending;
    unlock_state_valid = engine->unlock_state_valid;
    unlock_state_locked = engine->unlock_state_locked;
    engine->unlock_state_pending = false;
    pthread_mutex_unlock(&engine->lock);
    if (unlock_state_pending)
        otg_bridge_unlock_adb_state(&engine->bridge, unlock_state_valid,
                                    unlock_state_locked);
    otg_bridge_unlock_tick(&engine->bridge);
    bool clipboard_enabled;
    bool clipboard_changed = false;
    pthread_mutex_lock(&engine->lock);
    clipboard_enabled = engine->clipboard_enabled;
    if (engine->client && engine->clipboard_applied != clipboard_enabled) {
        engine->clipboard_applied = clipboard_enabled;
        clipboard_changed = true;
    }
    pthread_mutex_unlock(&engine->lock);
    if (engine->client && clipboard_changed)
        df_client_enable_clipboard(engine->client, clipboard_enabled);
    if (engine->client && clipboard_enabled && df_client_clipboard_enabled(engine->client)) {
        char *out = NULL;
        size_t out_size = 0;
        pthread_mutex_lock(&engine->lock);
        if (engine->pending_clipboard_out) {
            out = engine->pending_clipboard_out;
            out_size = engine->pending_clipboard_out_size;
            engine->pending_clipboard_out = NULL;
            engine->pending_clipboard_out_size = 0;
        }
        pthread_mutex_unlock(&engine->lock);
        if (out) {
            if (df_client_set_clipboard(engine->client, out, out_size) != 0) {
                pthread_mutex_lock(&engine->lock);
                if (!engine->pending_clipboard_out) {
                    engine->pending_clipboard_out = out;
                    engine->pending_clipboard_out_size = out_size;
                    out = NULL;
                }
                pthread_mutex_unlock(&engine->lock);
            }
            free(out);
        }
    }
    if (!engine->client) {
        return engine->stop;
    }
    pthread_mutex_lock(&engine->lock);
    const bool display_pending = engine->display_pending;
    const int32_t width = engine->pending_width;
    const int32_t height = engine->pending_height;
    const int rotation = engine->pending_rotation;
    pthread_mutex_unlock(&engine->lock);
    if (!display_pending) return engine->stop;
    otg_bridge_set_touch_rotation(&engine->bridge, (uint8_t)rotation);
    const int resized = df_client_resize(engine->client, width, height);
    if (resized < 0) return 1;
    if (resized > 0) return engine->stop;
    if (!otg_bridge_resize(&engine->bridge, width, height)) return 1;
    pthread_mutex_lock(&engine->lock);
    if (engine->pending_width == width && engine->pending_height == height &&
        engine->pending_rotation == rotation) {
        engine->display_pending = false;
    }
    pthread_mutex_unlock(&engine->lock);
    return engine->stop;
}

static void sleep_between_attempts(struct otg_android_engine *engine)
{
    for (unsigned elapsed = 0; elapsed < 2000 && !engine->stop; elapsed += 50)
        usleep(50000);
}

static void *engine_thread(void *arg)
{
    struct otg_android_engine *engine = arg;
    struct otg_android_pointer_features features;
    enum otg_android_profile profile;
    if (!otg_android_profile_resolve(OTG_ANDROID_PROFILE_AUTO, engine->android_api,
                                     &features, &profile)) {
        set_status(engine, "error");
        return NULL;
    }

    if (!otg_android_uhid_open(&engine->uhid, engine->mouse_mode, "/dev/uhid")) {
        set_status(engine, "uhid-error");
        return NULL;
    }
    /* Android 17 needs a separate CursorInputMapper device for wheel/pan.
     * Older releases can consume the absolute report's wheel fields directly.
     * Avoid registering the extra standard mouse there because it creates a
     * second cursor, initially positioned at the center of the display. */
    otg_android_uhid_set_wheel_enabled(&engine->uhid, engine->android_api >= 37);
    if (otg_bridge_open_transport_with_options(&engine->bridge,
            otg_android_uhid_ops(), &engine->uhid, engine->width, engine->height,
            engine->mouse_mode, &features) != 0) {
        otg_android_uhid_close(&engine->uhid);
        set_status(engine, "uhid-error");
        return NULL;
    }
    if (engine->mouse_mode == OTG_MOUSE_RELATIVE)
        engine->cursor_scale = otg_android_uhid_cursor_scale(&engine->uhid);
    if (!otg_bridge_set_sensitivity(&engine->bridge, engine->sensitivity)) {
        otg_android_uhid_close(&engine->uhid);
        set_status(engine, "invalid-sensitivity");
        return NULL;
    }
    if (engine->mouse_mode == OTG_MOUSE_RELATIVE) {
        const struct otg_relative_pointer_config pointer_config = {
            .enabled = true,
            .pointer_speed = engine->pointer_speed,
            .cursor_scale = engine->cursor_scale,
            .legacy_acceleration = engine->android_api > 0 && engine->android_api < 36,
        };
        (void)otg_bridge_set_relative_pointer_config(&engine->bridge, &pointer_config);
    }
    if (engine->unlock_pin[0]) {
        if (!otg_bridge_set_unlock_pin(&engine->bridge, engine->unlock_pin)) {
            otg_android_uhid_close(&engine->uhid);
            set_status(engine, "invalid-unlock-pin");
            return NULL;
        }
        otg_bridge_set_unlock_adb_gated(&engine->bridge, true);
        otg_bridge_set_unlock_with_space(&engine->bridge, true);
    }
    otg_bridge_set_middle_button_action(&engine->bridge, OTG_MIDDLE_BUTTON_HOME);
    otg_bridge_set_right_button_action(&engine->bridge, OTG_RIGHT_BUTTON_BACK);
    otg_bridge_set_side_button_action(&engine->bridge, 4, OTG_SIDE_BUTTON_SWIPE_UP);
    otg_bridge_set_side_button_action(&engine->bridge, 5, OTG_SIDE_BUTTON_SWIPE_DOWN);
    set_status(engine, "connecting");

    df_client_callbacks callbacks = {
        .on_connected = cb_connected,
        .on_enter = cb_enter,
        .on_leave = cb_leave,
        .on_key_down = cb_key_down,
        .on_key_up = cb_key_up,
        .on_key_repeat = NULL,
        .on_mouse_down = cb_mouse_down,
        .on_mouse_up = cb_mouse_up,
        .on_mouse_move = cb_mouse_move,
        .on_mouse_rel_move = cb_mouse_rel_move,
        .on_mouse_wheel = cb_mouse_wheel,
        .on_disconnected = cb_disconnected,
        .on_idle = cb_idle,
        .on_tick = cb_tick,
        .tick_interval_ms = 5,
        .on_clipboard = cb_clipboard,
    };
    df_client_tls_options tls = {0};
    active_engine = engine;
    df_client_set_stop_check(stop_requested);

    while (!engine->stop) {
        bool unavailable = false;
        df_client *client = engine->transport_fd >= 0 ?
            df_client_connect_attempt_fd(engine->transport_fd, engine->name,
                engine->width, engine->height, &callbacks, engine, &unavailable) :
            df_client_connect_attempt(engine->host, engine->port, engine->name,
                engine->width, engine->height, &callbacks, engine, &tls, &unavailable);
        if (!client) {
            set_status(engine, "connecting");
            sleep_between_attempts(engine);
            continue;
        }
        engine->client = client;
        pthread_mutex_lock(&engine->lock);
        const bool clipboard_enabled = engine->clipboard_enabled;
        engine->clipboard_applied = clipboard_enabled;
        pthread_mutex_unlock(&engine->lock);
        df_client_enable_clipboard(client, clipboard_enabled);
        const int result = df_client_run(client, &engine->stop);
        engine->client = NULL;
        df_client_disconnect(client);
        if (engine->stop) break;
        otg_bridge_reset_input(&engine->bridge);
        if (result == DF_RUN_UNKNOWN_SCREEN || result == DF_RUN_IO_ERROR ||
            result == DF_RUN_PEER_CLOSED) {
            set_status(engine, "connecting");
            sleep_between_attempts(engine);
            continue;
        }
        set_status(engine, "error");
        sleep_between_attempts(engine);
    }

    df_client_set_stop_check(NULL);
    active_engine = NULL;
    otg_bridge_close(&engine->bridge);
    if (engine->transport_fd >= 0) {
        close(engine->transport_fd);
        engine->transport_fd = -1;
    }
    pthread_mutex_lock(&engine->lock);
    free(engine->pending_clipboard_out);
    engine->pending_clipboard_out = NULL;
    free(engine->last_phone_clipboard);
    engine->last_phone_clipboard = NULL;
    free(engine->pending_clipboard_in);
    engine->pending_clipboard_in = NULL;
    engine->unlock_query_pending = false;
    engine->unlock_state_pending = false;
    pthread_mutex_unlock(&engine->lock);
    set_status(engine, "stopped");
    return NULL;
}

struct otg_android_engine *otg_android_engine_start(
    const char *host, uint16_t port, const char *name,
    int32_t width, int32_t height, int mouse_mode, int android_api,
    int transport_fd, double sensitivity, int pointer_speed, double cursor_scale,
    bool clipboard_enabled,
    const char *unlock_pin)
{
    if (!host || !*host || !name || !*name || width < 1 || height < 1 ||
        width > INT16_MAX || height > INT16_MAX || mouse_mode < OTG_MOUSE_ABSOLUTE ||
        mouse_mode > OTG_MOUSE_ABSOLUTE_TOUCH) return NULL;
    struct otg_android_engine *engine = calloc(1, sizeof(*engine));
    if (!engine) {
        if (transport_fd >= 0) close(transport_fd);
        return NULL;
    }
    engine->host = strdup(host);
    engine->name = strdup(name);
    engine->port = port;
    engine->width = width;
    engine->height = height;
    engine->mouse_mode = (enum otg_mouse_mode)mouse_mode;
    engine->android_api = android_api;
    engine->pointer_speed = pointer_speed;
    engine->cursor_scale = cursor_scale > 0.0 ? cursor_scale : 1.0;
    engine->transport_fd = transport_fd;
    engine->sensitivity = sensitivity;
    engine->clipboard_enabled = clipboard_enabled;
    engine->unlock_pin = strdup(unlock_pin ? unlock_pin : "");
    pthread_mutex_init(&engine->lock, NULL);
    set_status(engine, "starting");
    if (!engine->host || !engine->name || !engine->unlock_pin ||
        pthread_create(&engine->thread, NULL, engine_thread, engine) != 0) {
        if (engine->transport_fd >= 0) close(engine->transport_fd);
        free(engine->host);
        free(engine->name);
        free(engine->unlock_pin);
        pthread_mutex_destroy(&engine->lock);
        free(engine);
        return NULL;
    }
    engine->thread_started = true;
    return engine;
}

void otg_android_engine_set_clipboard_enabled(struct otg_android_engine *engine,
                                              bool enabled)
{
    if (!engine) return;
    pthread_mutex_lock(&engine->lock);
    engine->clipboard_enabled = enabled;
    if (!enabled) {
        free(engine->pending_clipboard_out);
        engine->pending_clipboard_out = NULL;
        engine->pending_clipboard_out_size = 0;
        free(engine->last_phone_clipboard);
        engine->last_phone_clipboard = NULL;
        engine->last_phone_clipboard_size = 0;
        free(engine->pending_clipboard_in);
        engine->pending_clipboard_in = NULL;
    }
    pthread_mutex_unlock(&engine->lock);
}

bool otg_android_engine_take_unlock_request(struct otg_android_engine *engine)
{
    if (!engine) return false;
    pthread_mutex_lock(&engine->lock);
    const bool pending = engine->unlock_query_pending;
    engine->unlock_query_pending = false;
    pthread_mutex_unlock(&engine->lock);
    return pending;
}

void otg_android_engine_set_unlock_state(struct otg_android_engine *engine,
                                         bool valid, bool locked)
{
    if (!engine) return;
    pthread_mutex_lock(&engine->lock);
    engine->unlock_state_valid = valid;
    engine->unlock_state_locked = locked;
    engine->unlock_state_pending = true;
    pthread_mutex_unlock(&engine->lock);
}

void otg_android_engine_update_display(struct otg_android_engine *engine,
                                       int32_t width, int32_t height, int rotation)
{
    if (!engine || width < 1 || height < 1 ||
        width > INT16_MAX || height > INT16_MAX || rotation < 0 || rotation > 3) return;
    pthread_mutex_lock(&engine->lock);
    engine->pending_width = width;
    engine->pending_height = height;
    engine->pending_rotation = rotation;
    engine->display_pending = true;
    pthread_mutex_unlock(&engine->lock);
}

int otg_android_engine_set_clipboard(struct otg_android_engine *engine,
                                     const char *text, size_t size)
{
    if (!engine || !otg_clipboard_valid_text(text, size)) return -1;
    pthread_mutex_lock(&engine->lock);
    if (!engine->clipboard_enabled) {
        pthread_mutex_unlock(&engine->lock);
        return 0;
    }
    const bool duplicate = engine->last_phone_clipboard_size == size &&
        engine->last_phone_clipboard && !memcmp(engine->last_phone_clipboard, text, size);
    pthread_mutex_unlock(&engine->lock);
    if (duplicate) return 0;
    char *copy = malloc(size + 1);
    if (!copy) return -1;
    char *last = malloc(size + 1);
    if (!last) {
        free(copy);
        return -1;
    }
    if (size) memcpy(copy, text, size);
    copy[size] = '\0';
    if (size) memcpy(last, text, size);
    last[size] = '\0';
    pthread_mutex_lock(&engine->lock);
    if (!engine->clipboard_enabled) {
        pthread_mutex_unlock(&engine->lock);
        free(copy);
        free(last);
        return 0;
    }
    free(engine->pending_clipboard_out);
    engine->pending_clipboard_out = copy;
    engine->pending_clipboard_out_size = size;
    free(engine->last_phone_clipboard);
    engine->last_phone_clipboard = last;
    engine->last_phone_clipboard_size = size;
    pthread_mutex_unlock(&engine->lock);
    return 0;
}

char *otg_android_engine_take_clipboard(struct otg_android_engine *engine)
{
    if (!engine) return NULL;
    pthread_mutex_lock(&engine->lock);
    char *text = engine->pending_clipboard_in;
    engine->pending_clipboard_in = NULL;
    pthread_mutex_unlock(&engine->lock);
    return text;
}

void otg_android_engine_stop(struct otg_android_engine *engine)
{
    if (!engine) return;
    engine->stop = 1;
    if (engine->thread_started) pthread_join(engine->thread, NULL);
    free(engine->host);
    free(engine->name);
    free(engine->unlock_pin);
    pthread_mutex_destroy(&engine->lock);
    free(engine);
}

const char *otg_android_engine_status(struct otg_android_engine *engine)
{
    static _Thread_local char result[32];
    if (!engine) {
        strcpy(result, "stopped");
        return result;
    }
    pthread_mutex_lock(&engine->lock);
    snprintf(result, sizeof(result), "%s", engine->status);
    pthread_mutex_unlock(&engine->lock);
    return result;
}
