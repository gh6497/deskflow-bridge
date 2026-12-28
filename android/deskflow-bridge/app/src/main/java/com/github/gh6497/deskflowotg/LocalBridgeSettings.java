/* SPDX-License-Identifier: Apache-2.0 */
package com.github.gh6497.deskflowotg;

import android.content.Context;

/** Preferences shared by the local bridge setup screen and its foreground service. */
final class LocalBridgeSettings {
    private static final String PREFS = "local_bridge_settings";
    private static final String CLIPBOARD_ENABLED = "clipboard_enabled";
    private static final String UNLOCK_ENABLED = "unlock_enabled";
    private static final String UNLOCK_PIN = "unlock_pin";

    private LocalBridgeSettings() {}

    static boolean clipboardEnabled(Context context) {
        return context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
                .getBoolean(CLIPBOARD_ENABLED, true);
    }

    static void setClipboardEnabled(Context context, boolean enabled) {
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
                .edit().putBoolean(CLIPBOARD_ENABLED, enabled).apply();
    }

    static boolean unlockEnabled(Context context) {
        return context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
                .getBoolean(UNLOCK_ENABLED, false);
    }

    static String unlockPin(Context context) {
        return context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
                .getString(UNLOCK_PIN, "");
    }

    static void setUnlockSettings(Context context, boolean enabled, String pin) {
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
                .edit().putBoolean(UNLOCK_ENABLED, enabled)
                .putString(UNLOCK_PIN, pin == null ? "" : pin).apply();
    }
}
