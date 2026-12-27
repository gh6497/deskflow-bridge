/* SPDX-License-Identifier: Apache-2.0 */
package com.github.gh6497.deskflowotg;

/** Process-wide holder so rotating the setup screen does not stop the bridge. */
final class BridgeRuntime {
    private static final ShizukuBridgeHost SHIZUKU = new ShizukuBridgeHost();
    private static final RootBridgeHost ROOT = new RootBridgeHost();
    private static AndroidBridgeHost active = SHIZUKU;

    private BridgeRuntime() {}

    static synchronized AndroidBridgeHost host() { return active; }
    static synchronized AndroidBridgeHost useShizuku() { active = SHIZUKU; return active; }
    static synchronized AndroidBridgeHost useRoot() { active = ROOT; return active; }
}
