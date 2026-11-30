/* Windows BLE HID transport (C ABI over C++/WinRT). SPDX-License-Identifier: Apache-2.0 */
#ifndef OTG_BLE_WIN_H
#define OTG_BLE_WIN_H
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif
struct otg_ble_win;
struct otg_hid_transport_ops;

/* peer optionally selects the paired phone reported by Windows. NULL selects
 * the first paired phone that connects and subscribes to all three HID inputs. */
struct otg_ble_win *otg_ble_win_create(const char *peer);
/* GUI-owned shared provider; the private pipe accepts only the current user. */
struct otg_ble_win *otg_ble_win_create_session(const char *peer, const char *token);
int otg_ble_win_multi_service_run(const char *token);
const struct otg_hid_transport_ops *otg_ble_win_ops(void);
void otg_ble_win_destroy(struct otg_ble_win *ble);
const char *otg_ble_win_identity(struct otg_ble_win *ble);
const char *otg_ble_win_peer_name(struct otg_ble_win *ble);
unsigned otg_ble_win_progress(struct otg_ble_win *ble);
/* Discard unsent actions and queue releases AFTER any in-flight report.
 * The main thread must stop Deskflow input before calling this. GATT and CCCs
 * remain registered. Idle means drained or link lost, not guaranteed delivery. */
void otg_ble_win_release_inputs(struct otg_ble_win *ble);
bool otg_ble_win_input_idle(struct otg_ble_win *ble);

#ifdef __cplusplus
}
#endif
#endif
