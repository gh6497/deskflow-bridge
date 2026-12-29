/* SPDX-License-Identifier: Apache-2.0 */
package com.github.gh6497.deskflowotg;

public final class MainActivityBridgeButtonTest {
    public static void main(String[] args) {
        for (String state : new String[]{"starting", "connecting", "connected", "error", "uhid-error"}) {
            if (!MainActivity.isLocalBridgeActive(state)) throw new AssertionError(state);
        }
        if (MainActivity.isLocalBridgeActive("stopped")) throw new AssertionError();
        if (MainActivity.isLocalBridgeActive("unbound")) throw new AssertionError();
        if (MainActivity.isLocalBridgeActive("disconnected")) throw new AssertionError();
        System.out.println("PASS: local bridge start button is locked while the bridge is active");
    }
}
