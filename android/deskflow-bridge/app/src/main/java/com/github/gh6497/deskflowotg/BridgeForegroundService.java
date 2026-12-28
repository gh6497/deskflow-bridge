/* SPDX-License-Identifier: Apache-2.0 */
package com.github.gh6497.deskflowotg;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.Service;
import android.app.KeyguardManager;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.content.Context;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.os.IBinder;
import android.os.SystemClock;
import android.util.DisplayMetrics;
import android.view.Display;

/** Keeps the user-visible bridge session alive while the setup Activity is closed. */
public final class BridgeForegroundService extends Service {
    private static final String CHANNEL = "local_bridge";
    private static final int NOTIFICATION_ID = 24800;
    private DisplayManager displayManager;
    private DisplayManager.DisplayListener displayListener;
    private KeyguardManager keyguardManager;
    private ClipboardManager clipboardManager;
    private ClipboardManager.OnPrimaryClipChangedListener clipboardListener;
    private boolean clipboardEnabled;
    private String suppressClipboard;
    private long suppressClipboardUntil;
    private final android.os.Handler clipboardHandler = new android.os.Handler(android.os.Looper.getMainLooper());
    private final Runnable pollClipboard = new Runnable() {
        @Override public void run() {
            setClipboardEnabled(LocalBridgeSettings.clipboardEnabled(BridgeForegroundService.this));
            if (BridgeRuntime.host().takeUnlockRequest()) {
                boolean valid = keyguardManager != null;
                boolean locked = false;
                if (valid) {
                    try {
                        locked = keyguardManager.isDeviceLocked();
                    } catch (RuntimeException exception) {
                        valid = false;
                    }
                }
                BridgeRuntime.host().setUnlockState(valid, locked);
            }
            if (!clipboardEnabled) {
                clipboardHandler.postDelayed(this, 200L);
                return;
            }
            String text = BridgeRuntime.host().pollClipboard();
            if (text != null) {
                String current = currentClipboardText();
                suppressClipboard = text;
                suppressClipboardUntil = SystemClock.uptimeMillis() + 1000L;
                if (clipboardManager != null && !text.equals(current)) {
                    clipboardManager.setPrimaryClip(ClipData.newPlainText("Deskflow", text));
                }
            }
            clipboardHandler.postDelayed(this, 200L);
        }
    };

    @Override
    public void onCreate() {
        super.onCreate();
        if (Build.VERSION.SDK_INT >= 26) {
            NotificationChannel channel = new NotificationChannel(CHANNEL,
                    getString(R.string.local_bridge_title), NotificationManager.IMPORTANCE_LOW);
            getSystemService(NotificationManager.class).createNotificationChannel(channel);
        }
        Notification.Builder builder = Build.VERSION.SDK_INT >= 26
                ? new Notification.Builder(this, CHANNEL)
                : new Notification.Builder(this);
        builder.setSmallIcon(R.drawable.ic_launcher_monochrome)
                .setContentTitle(getString(R.string.local_bridge_title))
                .setContentText(getString(R.string.local_bridge_running))
                .setOngoing(true);
        startForeground(NOTIFICATION_ID, builder.build());
        displayManager = getSystemService(DisplayManager.class);
        displayListener = new DisplayManager.DisplayListener() {
            @Override public void onDisplayAdded(int displayId) { }
            @Override public void onDisplayRemoved(int displayId) { }
            @Override public void onDisplayChanged(int displayId) {
                if (displayId == Display.DEFAULT_DISPLAY) updateDisplay();
            }
        };
        if (displayManager != null) {
            displayManager.registerDisplayListener(displayListener, null);
            updateDisplay();
        }
        keyguardManager = getSystemService(KeyguardManager.class);
        clipboardManager = (ClipboardManager)getSystemService(Context.CLIPBOARD_SERVICE);
        clipboardListener = () -> {
            if (clipboardManager == null || !clipboardManager.hasPrimaryClip()) return;
            ClipData data = clipboardManager.getPrimaryClip();
            if (data == null || data.getItemCount() == 0) return;
            CharSequence text = data.getItemAt(0).coerceToText(this);
            if (text == null) return;
            String value = text.toString();
            if (value.equals(suppressClipboard) &&
                    SystemClock.uptimeMillis() < suppressClipboardUntil) {
                return;
            }
            if (SystemClock.uptimeMillis() >= suppressClipboardUntil) suppressClipboard = null;
            if (clipboardEnabled) {
                BridgeRuntime.host().setClipboard(value);
            }
        };
        setClipboardEnabled(LocalBridgeSettings.clipboardEnabled(this));
        if (clipboardManager != null) {
            clipboardHandler.post(pollClipboard);
        }
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        return START_STICKY;
    }

    @Override
    public void onDestroy() {
        if (displayManager != null && displayListener != null) {
            displayManager.unregisterDisplayListener(displayListener);
        }
        clipboardHandler.removeCallbacks(pollClipboard);
        if (clipboardManager != null && clipboardListener != null) {
            clipboardManager.removePrimaryClipChangedListener(clipboardListener);
        }
        BridgeRuntime.host().stop();
        super.onDestroy();
    }

    private void updateDisplay() {
        if (displayManager == null) return;
        Display display = displayManager.getDisplay(Display.DEFAULT_DISPLAY);
        if (display == null) return;
        DisplayMetrics metrics = new DisplayMetrics();
        display.getRealMetrics(metrics);
        BridgeRuntime.host().updateDisplay(metrics.widthPixels, metrics.heightPixels,
                display.getRotation());
    }

    private String currentClipboardText() {
        if (clipboardManager == null || !clipboardManager.hasPrimaryClip()) return null;
        ClipData data = clipboardManager.getPrimaryClip();
        if (data == null || data.getItemCount() == 0) return null;
        CharSequence text = data.getItemAt(0).coerceToText(this);
        return text == null ? null : text.toString();
    }

    private void setClipboardEnabled(boolean enabled) {
        if (clipboardEnabled == enabled) return;
        clipboardEnabled = enabled;
        if (clipboardManager == null) return;
        if (enabled) {
            clipboardManager.addPrimaryClipChangedListener(clipboardListener);
        } else {
            clipboardManager.removePrimaryClipChangedListener(clipboardListener);
            suppressClipboard = null;
            suppressClipboardUntil = 0;
        }
    }

    @Override
    public IBinder onBind(Intent intent) { return null; }
}
