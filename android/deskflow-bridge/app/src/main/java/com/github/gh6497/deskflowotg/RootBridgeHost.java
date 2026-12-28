/* SPDX-License-Identifier: Apache-2.0 */
package com.github.gh6497.deskflowotg;

import android.content.ComponentName;
import android.content.Intent;
import android.content.ServiceConnection;
import android.os.Binder;
import android.os.IBinder;

import com.topjohnwu.superuser.ipc.RootService;

/** Binds the shared bridge service inside a libsu root process. */
final class RootBridgeHost implements AndroidBridgeHost {
    private final Binder clientToken = new Binder();
    private IAndroidBridgeService service;
    private ServiceConnection connection;
    private Intent bindIntent;

    @Override
    public String displayName() { return "Root"; }

    @Override
    public boolean bind(Runnable connected, Runnable disconnected) {
        if (connection != null) return true;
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
        bindIntent = new Intent(thisIntent());
        try {
            RootService.bind(bindIntent, connection);
            return true;
        } catch (RuntimeException exception) {
            connection = null;
            bindIntent = null;
            return false;
        }
    }

    private Intent thisIntent() {
        return new Intent().setComponent(new ComponentName(
                "com.github.gh6497.deskflowotg", AndroidBridgeRootService.class.getName()));
    }

    @Override
    public void unbind(boolean destroy) {
        if (connection == null) return;
        try { RootService.unbind(connection); }
        catch (RuntimeException ignored) { }
        if (destroy && bindIntent != null) {
            try { RootService.stop(bindIntent); }
            catch (RuntimeException ignored) { }
        }
        connection = null;
        bindIntent = null;
        service = null;
    }

    @Override
    public boolean isBound() { return service != null; }

    @Override
    public boolean start(String host, int port, String name, int width, int height,
                         int mouseMode, int androidApi, double sensitivity, int pointerSpeed,
                         double cursorScale,
                         boolean clipboard, String unlockPin, boolean tls, String fingerprint) {
        try {
            return service != null && service.start(host, port, name, width, height,
                    mouseMode, androidApi, sensitivity, pointerSpeed, cursorScale,
                    clipboard, unlockPin, tls, fingerprint);
        } catch (Exception exception) {
            return false;
        }
    }

    @Override
    public void stop() {
        try { if (service != null) service.stop(); }
        catch (Exception ignored) { }
    }

    @Override
    public void updateDisplay(int width, int height, int rotation) {
        try { if (service != null) service.updateDisplay(width, height, rotation); }
        catch (Exception ignored) { }
    }

    @Override
    public void setClipboardEnabled(boolean enabled) {
        try { if (service != null) service.setClipboardEnabled(enabled); }
        catch (Exception ignored) { }
    }

    @Override
    public boolean takeUnlockRequest() {
        try { return service != null && service.takeUnlockRequest(); }
        catch (Exception ignored) { return false; }
    }

    @Override
    public void setUnlockState(boolean valid, boolean locked) {
        try { if (service != null) service.setUnlockState(valid, locked); }
        catch (Exception ignored) { }
    }

    @Override
    public void setClipboard(String text) {
        try { if (service != null) service.setClipboard(text); }
        catch (Exception ignored) { }
    }

    @Override
    public String pollClipboard() {
        try { return service == null ? null : service.pollClipboard(); }
        catch (Exception ignored) { return null; }
    }

    @Override
    public String status() {
        try { return service == null ? "unbound" : service.status(); }
        catch (Exception ignored) { return "disconnected"; }
    }
}
