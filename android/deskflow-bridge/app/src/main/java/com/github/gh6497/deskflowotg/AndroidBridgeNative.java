/* SPDX-License-Identifier: Apache-2.0 */
package com.github.gh6497.deskflowotg;

/** JNI boundary loaded inside the Shizuku UserService process. */
final class AndroidBridgeNative {
    static {
        System.loadLibrary("deskflow_bridge_android");
    }

    private AndroidBridgeNative() {}

    static native int openTls(String host, int port, String fingerprint);
    static native long start(String host, int port, String name, int width, int height,
                             int mouseMode, int androidApi, double sensitivity, int pointerSpeed,
                             double cursorScale,
                             boolean clipboard, String unlockPin, int transportFd);
    static native void updateDisplay(long handle, int width, int height, int rotation);
    static native void setClipboardEnabled(long handle, boolean enabled);
    static native boolean takeUnlockRequest(long handle);
    static native void setUnlockState(long handle, boolean valid, boolean locked);
    static native void setClipboard(long handle, String text);
    static native String pollClipboard(long handle);
    static native void stop(long handle);
    static native String status(long handle);
}
