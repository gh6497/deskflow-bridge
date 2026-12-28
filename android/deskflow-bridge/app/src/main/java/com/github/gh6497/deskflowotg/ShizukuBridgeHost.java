/* SPDX-License-Identifier: Apache-2.0 */
package com.github.gh6497.deskflowotg;

import android.content.ComponentName;
import android.content.ServiceConnection;
import android.os.IBinder;
import android.os.Binder;
import rikka.shizuku.Shizuku;

/** Binds the normal APK to the privileged native bridge process. */
final class ShizukuBridgeHost implements AndroidBridgeHost {
    private static final int SERVICE_VERSION = 4;
    private IAndroidBridgeService service;
    private ServiceConnection connection;
    private final Binder clientToken = new Binder();
    private Shizuku.UserServiceArgs serviceArgs;

    boolean available() {
        try {
            return Shizuku.pingBinder() && Shizuku.checkSelfPermission() ==
                    android.content.pm.PackageManager.PERMISSION_GRANTED;
        } catch (RuntimeException ignored) {
            return false;
        }
    }

    @Override
    public String displayName() { return "Shizuku"; }

    @Override
    public boolean bind(Runnable connected, Runnable disconnected) {
        if (!available()) return false;
        connection = new ServiceConnection() {
            @Override
            public void onServiceConnected(ComponentName name, IBinder binder) {
                service = IAndroidBridgeService.Stub.asInterface(binder);
                try { service.attachClient(clientToken); }
                catch (Exception ignored) { }
                if (connected != null) connected.run();
            }

            @Override
            public void onServiceDisconnected(ComponentName name) {
                service = null;
                if (disconnected != null) disconnected.run();
            }
        };
        try {
            serviceArgs = new Shizuku.UserServiceArgs(
                    new ComponentName("com.github.gh6497.deskflowotg",
                            AndroidBridgeUserService.class.getName()))
                    .daemon(false).processNameSuffix("android_bridge").version(SERVICE_VERSION);
            Shizuku.bindUserService(serviceArgs, connection);
            return true;
        } catch (RuntimeException exception) {
            connection = null;
            serviceArgs = null;
            return false;
        }
    }

    @Override
    public void unbind(boolean destroy) {
        if (connection == null) return;
        try {
            if (serviceArgs != null) Shizuku.unbindUserService(serviceArgs, connection, destroy);
        } catch (RuntimeException ignored) {
            // Shizuku may already have reaped the service after the phone app died.
        }
        connection = null;
        serviceArgs = null;
        service = null;
    }

    @Override
    public boolean isBound() { return service != null; }

    @Override
    public boolean start(String host, int port, String name, int width, int height,
                  int mouseMode, int androidApi, double sensitivity, int pointerSpeed,
                  double cursorScale, boolean clipboard,
                  String unlockPin, boolean tls, String fingerprint) {
        try {
            return service != null && service.start(host, port, name, width, height,
                    mouseMode, androidApi, sensitivity, pointerSpeed, cursorScale,
                    clipboard, unlockPin, tls, fingerprint);
        } catch (Exception exception) {
            return false;
        }
    }

    @Override
    public void updateDisplay(int width, int height, int rotation) {
        try {
            if (service != null) service.updateDisplay(width, height, rotation);
        } catch (Exception ignored) {
        }
    }

    @Override
    public void setClipboardEnabled(boolean enabled) {
        try {
            if (service != null) service.setClipboardEnabled(enabled);
        } catch (Exception ignored) {
        }
    }

    @Override
    public boolean takeUnlockRequest() {
        try {
            return service != null && service.takeUnlockRequest();
        } catch (Exception ignored) {
            return false;
        }
    }

    @Override
    public void setUnlockState(boolean valid, boolean locked) {
        try {
            if (service != null) service.setUnlockState(valid, locked);
        } catch (Exception ignored) {
        }
    }

    @Override
    public void setClipboard(String text) {
        try {
            if (service != null) service.setClipboard(text);
        } catch (Exception ignored) {
        }
    }

    @Override
    public String pollClipboard() {
        try {
            return service == null ? null : service.pollClipboard();
        } catch (Exception ignored) {
            return null;
        }
    }

    @Override
    public void stop() {
        try {
            if (service != null) service.stop();
        } catch (Exception ignored) {
        }
    }

    @Override
    public String status() {
        try {
            return service == null ? "unbound" : service.status();
        } catch (Exception exception) {
            return "disconnected";
        }
    }
}
