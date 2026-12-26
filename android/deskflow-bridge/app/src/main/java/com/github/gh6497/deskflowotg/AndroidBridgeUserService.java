/* SPDX-License-Identifier: Apache-2.0 */
package com.github.gh6497.deskflowotg;

/** Shizuku UserService that owns the native engine and /dev/uhid file. */
public final class AndroidBridgeUserService extends IAndroidBridgeService.Stub {
    private long handle;
    private android.os.IBinder clientToken;
    private android.os.IBinder.DeathRecipient clientDeath;

    @Override
    public synchronized void attachClient(android.os.IBinder token) {
        if (token == null) return;
        if (clientToken != null && clientDeath != null) {
            try { clientToken.unlinkToDeath(clientDeath, 0); }
            catch (RuntimeException ignored) { }
        }
        clientToken = token;
        clientDeath = () -> {
            synchronized (AndroidBridgeUserService.this) {
                if (clientToken == token) {
                    clientToken = null;
                    clientDeath = null;
                    stop();
                }
            }
        };
        try {
            token.linkToDeath(clientDeath, 0);
        } catch (android.os.RemoteException exception) {
            clientToken = null;
            clientDeath = null;
            stop();
        }
    }

    @Override
    public synchronized boolean start(String host, int port, String name, int width, int height,
                                      int mouseMode, int androidApi) {
        if (handle != 0) return true;
        handle = AndroidBridgeNative.start(host, port, name, width, height, mouseMode, androidApi);
        return handle != 0;
    }

    @Override
    public synchronized void stop() {
        if (handle != 0) {
            AndroidBridgeNative.stop(handle);
            handle = 0;
        }
    }

    @Override
    public synchronized String status() {
        return handle == 0 ? "stopped" : AndroidBridgeNative.status(handle);
    }
}
