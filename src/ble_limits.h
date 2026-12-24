/* SPDX-License-Identifier: Apache-2.0 */
#ifndef OTG_BLE_LIMITS_H
#define OTG_BLE_LIMITS_H

/* Software capacity of shared BLE services. The controller may support fewer links. */
#define OTG_BLE_MAX_PHONES 8

/* Diagnostic snapshot for one endpoint. Only the transport's ready flag authorizes input. */
enum {
    OTG_BLE_ALL_SUBSCRIPTIONS = 15, /* keyboard, pointer, touchscreen, wheel in report order */
    OTG_BLE_SUBSCRIPTIONS_KNOWN = 16,
    OTG_BLE_PEER_OFFLINE = 32,
    OTG_BLE_INPUT_READY = 64,
    OTG_BLE_SUBSCRIPTIONS_PENDING = 128 /* older resident services report no channel mask */
};

#endif
