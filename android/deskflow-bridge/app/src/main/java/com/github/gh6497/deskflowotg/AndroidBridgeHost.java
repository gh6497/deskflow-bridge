/* SPDX-License-Identifier: Apache-2.0 */
package com.github.gh6497.deskflowotg;

interface AndroidBridgeHost {
    String displayName();
    boolean bind(Runnable connected, Runnable disconnected);
    boolean isBound();
    boolean start(String host, int port, String name, int width, int height,
                   int mouseMode, int androidApi, double sensitivity, int pointerSpeed,
                   double cursorScale,
                  boolean clipboard, String unlockPin, boolean tls, String fingerprint);
    void stop();
    void updateDisplay(int width, int height, int rotation);
    void setClipboardEnabled(boolean enabled);
    boolean takeUnlockRequest();
    void setUnlockState(boolean valid, boolean locked);
    void setClipboard(String text);
    String pollClipboard();
    String status();
    void unbind(boolean destroy);
}
