/* SPDX-License-Identifier: Apache-2.0 */
package com.github.gh6497.deskflowotg;

/** JNI boundary loaded inside the Shizuku UserService process. */
final class AndroidBridgeNative {
    static {
        System.loadLibrary("deskflow_bridge_android");
    }

    private AndroidBridgeNative() {}

    static native long start(String host, int port, String name, int width, int height,
                             int mouseMode, int androidApi);
    static native void stop(long handle);
    static native String status(long handle);
}
