/* Real main.c/control/bridge with fake BLE + Deskflow. No sockets, USB or
 * WinRT calls: verifies provider lifetime and pause barriers on Windows.
 * SPDX-License-Identifier: Apache-2.0 */
#include "ble_win.h"
#include "bridge.h"
#include "ble_reports.h"
#include "keymap.h"
#include "deskflow_client.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct otg_ble_win { unsigned registered; ULONGLONG release_at; };
static struct otg_ble_win provider;
static int (*stop_check)(void);
struct df_client { const df_client_callbacks *cbs; void *ud; };
static struct df_client client;
static ULONGLONG retry_after;
static bool retry_exercised;
static void trace(const char *text) { fprintf(stderr, "FAKE %s\n", text); fflush(stderr); }

static bool reg(void *ctx, uint16_t id, const uint8_t *desc, uint16_t size)
{
    struct otg_ble_win *b = ctx;
    if (b->registered >= BLE_BRIDGE_INPUT_COUNT || id != ble_report_id(b->registered) ||
        !ble_descriptor_body(id, desc, size)) return false;
    ++b->registered;
    return true;
}
static bool send_report(void *ctx, uint16_t id, const uint8_t *data, uint16_t size)
{
    (void)ctx;
    if (size != ble_report_size(id)) return false;
    if (id == AOA_HID_ID_KEYBOARD) {
        for (unsigned i = 2; i < size; ++i)
            if ((data[0] & HID_MOD_LGUI) && data[i] == HID_KEY_BACKSPACE) { trace("back-shortcut"); break; }
    } else if (id == AOA_HID_ID_MOUSE) {
        if (data[1] & 2) trace("right-click");
        if (data[1] & 8) trace("back-shortcut");
    }
    return true;
}
static bool poll_report(void *ctx) { (void)ctx; return true; }
static bool ready(void *ctx) { (void)ctx; return GetTickCount64() >= retry_after && !getenv("OTG_TEST_NATIVE_BLE_WAIT"); }
static const char *identity(void *ctx) { return ready(ctx) ? "AA:BB:CC:DD:EE:FF" : NULL; }
static void close_report(void *ctx) { (void)ctx; }
struct otg_ble_win *otg_ble_win_create(const char *peer)
{ (void)peer; memset(&provider, 0, sizeof(provider)); trace("provider-created"); return &provider; }
struct otg_ble_win *otg_ble_win_create_session(const char *peer, const char *token)
{ (void)token; return otg_ble_win_create(peer); }
int otg_ble_win_multi_service_run(const char *token) { (void)token; return 2; }
const char *otg_ble_win_peer_name(struct otg_ble_win *b)
{ (void)b; return "Pixel \"Test\" \\ BLE\nPhone"; }
unsigned otg_ble_win_progress(struct otg_ble_win *b) { (void)b; return 0; }
const struct otg_hid_transport_ops *otg_ble_win_ops(void)
{
    static const struct otg_hid_transport_ops ops = {reg, send_report, poll_report, ready, close_report, identity, NULL, false};
    return &ops;
}
void otg_ble_win_destroy(struct otg_ble_win *b) { (void)b; trace("provider-closed"); }
void otg_ble_win_release_inputs(struct otg_ble_win *b)
{ b->release_at = GetTickCount64() + 80; trace("release-requested"); }
bool otg_ble_win_input_idle(struct otg_ble_win *b)
{
    if (getenv("OTG_TEST_NATIVE_BLE_RELEASE_STALL")) return false;
    if (GetTickCount64() < b->release_at) return false;
    if (b->release_at) { b->release_at = 0; trace("input-released"); }
    return true;
}
void df_client_set_stop_check(int (*check)(void)) { stop_check = check; }
df_client *df_client_connect_attempt(const char *host, uint16_t port, const char *name,
                                     int32_t w, int32_t h, const df_client_callbacks *cbs,
                                     void *ud, const df_client_tls_options *tls, bool *unavailable)
{
    (void)tls;
    *unavailable = false;
    if (!retry_exercised && getenv("OTG_TEST_BLE_SERVER_RETRY")) {
        retry_exercised = true;
        retry_after = GetTickCount64();
        *unavailable = true;
        return NULL;
    }
    if (stop_check && stop_check()) return NULL;
    if (retry_after) {
        fprintf(stderr, "FAKE retry-delay-ms=%llu\n", (unsigned long long)(GetTickCount64() - retry_after));
        fflush(stderr);
    }
    fprintf(stderr, "FAKE session=%s,%u,%s,%d,%d\n", host, port, name, (int)w, (int)h); fflush(stderr);
    client.cbs = cbs; client.ud = ud;
    return &client;
}
int df_client_run(df_client *c, volatile sig_atomic_t *stop)
{
    c->cbs->on_connected(c->ud);
    if (!retry_exercised && getenv("OTG_TEST_BLE_LINK_RETRY")) {
        retry_exercised = true;
        retry_after = GetTickCount64() + 100;
        if (!stop_check || !stop_check()) return -1;
        return 0;
    }
    c->cbs->on_enter(c->ud, 100, 100, 1, 0);
    c->cbs->on_key_down(c->ud, 'a', 0, 0, NULL);
    c->cbs->on_mouse_down(c->ud, 3);
    c->cbs->on_mouse_up(c->ud, 3);
    c->cbs->on_mouse_down(c->ud, 1);
    trace("input-held");
    while (!*stop && !(stop_check && stop_check())) Sleep(2);
    return 0;
}
void df_client_disconnect(df_client *c) { (void)c; trace("tcp-closed"); }
int df_client_resize(df_client *c, int32_t w, int32_t h) { (void)c; (void)w; (void)h; return 0; }
void df_client_enable_clipboard(df_client *c, bool enabled) { (void)c; (void)enabled; }
bool df_client_clipboard_enabled(const df_client *c) { (void)c; return false; }
int df_client_set_clipboard(df_client *c, const char *text, size_t size)
{ (void)c; (void)text; (void)size; return 0; }
