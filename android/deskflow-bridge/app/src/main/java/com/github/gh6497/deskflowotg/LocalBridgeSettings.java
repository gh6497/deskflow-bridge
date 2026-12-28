/* SPDX-License-Identifier: Apache-2.0 */
package com.github.gh6497.deskflowotg;

import android.content.Context;
import android.content.SharedPreferences;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import java.util.ArrayList;
import java.util.List;
import java.util.UUID;

/** Preferences shared by the local bridge setup screen and its foreground service. */
final class LocalBridgeSettings {
    private static final String PREFS = "local_bridge_settings";
    private static final String CLIPBOARD_ENABLED = "clipboard_enabled";
    private static final String UNLOCK_ENABLED = "unlock_enabled";
    private static final String UNLOCK_PIN = "unlock_pin";
    private static final String PROFILES = "profiles";
    private static final String SELECTED_PROFILE = "selected_profile";

    private LocalBridgeSettings() {}

    static final class Profile {
        final String id;
        String host = "";
        String name = "android";
        String sensitivity = "1.0";
        int mouseMode;
        boolean tls;
        String fingerprint = "";

        Profile() {
            id = UUID.randomUUID().toString();
        }

        Profile(JSONObject value) throws JSONException {
            id = value.getString("id");
            host = value.optString("host", "");
            name = value.optString("name", "android");
            sensitivity = value.optString("sensitivity", "1.0");
            mouseMode = Math.max(0, Math.min(3, value.optInt("mouseMode", 0)));
            tls = value.optBoolean("tls", false);
            fingerprint = value.optString("fingerprint", "");
        }

        JSONObject json() {
            JSONObject value = new JSONObject();
            try {
                value.put("id", id);
                value.put("host", host);
                value.put("name", name);
                value.put("sensitivity", sensitivity);
                value.put("mouseMode", mouseMode);
                value.put("tls", tls);
                value.put("fingerprint", fingerprint);
            } catch (JSONException ignored) {
                // JSONObject.put only fails for invalid names, which are constants here.
            }
            return value;
        }
    }

    private static SharedPreferences preferences(Context context) {
        return context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }

    static List<Profile> profiles(Context context) {
        ArrayList<Profile> result = new ArrayList<>();
        String text = preferences(context).getString(PROFILES, "");
        if (text.isEmpty()) return result;
        try {
            JSONArray values = new JSONArray(text);
            for (int i = 0; i < values.length(); ++i) {
                try {
                    result.add(new Profile(values.getJSONObject(i)));
                } catch (JSONException ignored) {
                    // Skip a damaged entry while keeping the remaining configurations.
                }
            }
        } catch (JSONException ignored) {
            // Treat a damaged profile store as empty so the user can create a new entry.
        }
        return result;
    }

    static void saveProfiles(Context context, List<Profile> profiles) {
        JSONArray values = new JSONArray();
        for (Profile profile : profiles) values.put(profile.json());
        preferences(context).edit().putString(PROFILES, values.toString()).apply();
    }

    static String selectedProfile(Context context) {
        return preferences(context).getString(SELECTED_PROFILE, "");
    }

    static void setSelectedProfile(Context context, String id) {
        preferences(context).edit().putString(SELECTED_PROFILE, id == null ? "" : id).apply();
    }

    static boolean clipboardEnabled(Context context) {
        return preferences(context).getBoolean(CLIPBOARD_ENABLED, true);
    }

    static void setClipboardEnabled(Context context, boolean enabled) {
        preferences(context)
                .edit().putBoolean(CLIPBOARD_ENABLED, enabled).apply();
    }

    static boolean unlockEnabled(Context context) {
        return preferences(context).getBoolean(UNLOCK_ENABLED, false);
    }

    static String unlockPin(Context context) {
        return preferences(context).getString(UNLOCK_PIN, "");
    }

    static void setUnlockSettings(Context context, boolean enabled, String pin) {
        preferences(context)
                .edit().putBoolean(UNLOCK_ENABLED, enabled)
                .putString(UNLOCK_PIN, pin == null ? "" : pin).apply();
    }
}
