/* SPDX-License-Identifier: Apache-2.0 */
package com.github.gh6497.deskflowotg;

/** Process-wide holder so rotating the setup screen does not stop the bridge. */
final class BridgeRuntime {
    private static final ShizukuBridgeHost HOST = new ShizukuBridgeHost();

    private BridgeRuntime() {}

    static ShizukuBridgeHost host() { return HOST; }
}
