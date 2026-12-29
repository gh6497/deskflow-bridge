#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check companion XML layout contracts without an Android SDK or device.

This checks resource structure/bindings, not Android inflation or UI interaction.
"""
from pathlib import Path
import re
import unittest
import xml.etree.ElementTree as ET


APP = Path(__file__).resolve().parents[1] / "android/deskflow-bridge/app/src/main"
ANDROID = "{http://schemas.android.com/apk/res/android}"
LAYOUTS = {
    "activity_bluetooth_diagnostic": {
        "ble_root": "ScrollView",
        "ble_close": "Button",
        "ble_local_status": "TextView",
        "ble_scan": "Button",
        "ble_scan_status": "TextView",
        "ble_scan_results": "LinearLayout",
        "ble_address": "EditText",
        "ble_connect": "Button",
        "ble_test_link": "Button",
        "ble_link_status": "TextView",
        "ble_open_settings": "Button",
    },
    "activity_main": {
        "main_root": "LinearLayout",
        "main_content": "FrameLayout",
        "main_navigation": "LinearLayout",
        "nav_home": "TextView",
        "nav_files": "TextView",
        "nav_settings": "TextView",
    },
    "activity_share": {
        "share_root": "LinearLayout",
        "share_status": "TextView",
        "share_progress": "ProgressBar",
        "share_cancel": "Button",
        "share_confirm": "Button",
    },
    "activity_transfer": {
        "transfer_root": "LinearLayout",
        "transfer_close": "Button",
        "transfer_status": "TextView",
        "transfer_auto_public": "Switch",
        "transfer_destination": "TextView",
        "transfer_choose_folder": "Button",
        "transfer_refresh": "Button",
        "transfer_rows": "LinearLayout",
    },
    "item_ble_diagnostic": {},
    "item_bridge_profile": {
        "profile_title": "TextView",
        "profile_subtitle": "TextView",
        "profile_delete": "Button",
    },
    "item_transfer": {
        "transfer_label": "TextView",
        "transfer_save": "Button",
        "transfer_delete": "Button",
    },
    "page_bridge_settings": {
        "bridge_settings_page": "ScrollView",
        "bridge_settings_back": "Button",
        "local_bridge_profiles": "LinearLayout",
        "local_bridge_add_profile": "Button",
        "local_bridge_profile_editor_title": "TextView",
        "local_bridge_change_help": "TextView",
        "local_bridge_host": "EditText",
        "local_bridge_name": "EditText",
        "local_bridge_sensitivity": "EditText",
        "local_bridge_mouse_mode": "Spinner",
        "local_bridge_shizuku": "Button",
        "local_bridge_root": "Button",
        "local_bridge_advanced_header": "LinearLayout",
        "local_bridge_advanced_toggle": "TextView",
        "local_bridge_advanced_content": "LinearLayout",
        "local_bridge_tls": "Switch",
        "local_bridge_fingerprint": "EditText",
        "local_bridge_clipboard": "Switch",
        "local_bridge_unlock": "Switch",
        "local_bridge_unlock_pin": "EditText",
    },
    "page_files": {
        "files_page": "ScrollView",
        "transfer_status": "TextView",
        "transfer_auto_public": "Switch",
        "transfer_destination": "TextView",
        "transfer_choose_folder": "Button",
        "transfer_refresh": "Button",
        "transfer_rows": "LinearLayout",
    },
    "page_home": {
        "home_page": "ScrollView",
        "connection_status_dot": "View",
        "connection_status": "TextView",
        "connection_transport": "TextView",
        "bluetooth_link": "TextView",
        "connection_status_hint": "TextView",
        "open_transfers": "TextView",
        "home_open_bluetooth": "TextView",
        "home_bridge_profile": "TextView",
        "home_bridge_status": "TextView",
        "home_bridge_action": "Button",
        "home_bridge_edit": "Button",
        "notification_status": "TextView",
    },
    "page_media_settings": {
        "media_settings_page": "ScrollView",
        "media_settings_back": "Button",
        "connection_notifications_enabled": "Switch",
        "connection_notification_settings": "Button",
        "autoplay_enabled": "Switch",
        "autoplay_target": "TextView",
        "autoplay_select_player": "Button",
        "media_access_status": "TextView",
        "notification_settings": "Button",
    },
    "page_settings": {
        "settings_page": "ScrollView",
        "settings_bridge_entry": "LinearLayout",
        "settings_tools_entry": "LinearLayout",
        "settings_media_entry": "LinearLayout",
    },
    "page_tools_settings": {
        "tools_settings_page": "ScrollView",
        "tools_settings_back": "Button",
        "wireless_adb_addresses": "TextView",
        "wireless_adb_settings": "Button",
        "wireless_adb_wifi_settings": "Button",
        "wireless_adb_copy_address": "Button",
        "open_bluetooth_diagnostic": "Button",
    },
    "transfer_empty": {},
}

ACTIVITY_LAYOUTS = {
    "MainActivity": {
        "source": ("activity_main", "item_bridge_profile", "item_transfer", "transfer_empty"),
        "views": ("activity_main", "page_home", "page_settings", "page_bridge_settings",
                  "page_media_settings", "page_tools_settings", "page_files",
                  "item_bridge_profile", "item_transfer", "transfer_empty"),
    },
    "BluetoothDiagnosticActivity": {
        "source": ("activity_bluetooth_diagnostic", "item_ble_diagnostic"),
        "views": ("activity_bluetooth_diagnostic", "item_ble_diagnostic"),
    },
    "TransferActivity": {
        "source": ("activity_transfer", "item_transfer", "transfer_empty"),
        "views": ("activity_transfer", "item_transfer", "transfer_empty"),
    },
    "ShareActivity": {
        "source": ("activity_share",),
        "views": ("activity_share",),
    },
}


class AndroidLayoutsTest(unittest.TestCase):
    def setUp(self):
        self.layouts = {name: ET.parse(APP / f"res/layout/{name}.xml").getroot()
                        for name in LAYOUTS}

    def view(self, layout, name):
        return next(view for view in self.layouts[layout].iter()
                    if view.get(ANDROID + "id") == f"@+id/{name}")

    def test_view_ids_types_and_dimensions(self):
        for name, root in self.layouts.items():
            ids = {}
            for view in root.iter():
                with self.subTest(layout=name, view=view.tag):
                    if view.tag == "include":
                        self.assertIsNotNone(view.get("layout"))
                    else:
                        self.assertIsNotNone(view.get(ANDROID + "layout_width"))
                        self.assertIsNotNone(view.get(ANDROID + "layout_height"))
                    identifier = view.get(ANDROID + "id")
                    if identifier:
                        self.assertTrue(identifier.startswith("@+id/"))
                        self.assertNotIn(identifier[5:], ids)
                        ids[identifier[5:]] = view.tag
                    if view.tag == "LinearLayout":
                        self.assertIn(view.get(ANDROID + "orientation"), ("vertical", "horizontal"))
                    if view.tag == "ScrollView":
                        self.assertEqual(len(view), 1)
            self.assertEqual(ids, LAYOUTS[name])

    def test_activities_load_layouts_and_bind_existing_views(self):
        for activity, layout_spec in ACTIVITY_LAYOUTS.items():
            source = (APP / f"java/com/github/gh6497/deskflowotg/{activity}.java").read_text()
            self.assertIn(f"setContentView(R.layout.{layout_spec['source'][0]})", source)
            self.assertEqual(set(re.findall(r"(?<!android\.)R\.layout\.(\w+)", source)),
                             set(layout_spec["source"]))
            expected_ids = {name for layout in layout_spec["views"] for name in LAYOUTS[layout]}
            actual_ids = set(re.findall(r"findViewById\(R\.id\.(\w+)\)", source))
            self.assertTrue(actual_ids <= expected_ids, sorted(actual_ids - expected_ids))
            self.assertNotRegex(source, r"new (?:TextView|Button|Switch|ProgressBar|LinearLayout|ScrollView)\(")

    def test_bluetooth_diagnostic_manifest(self):
        manifest = ET.parse(APP / "AndroidManifest.xml").getroot()
        activity = next(activity for activity in manifest.findall("./application/activity")
                        if activity.get(ANDROID + "name") == ".BluetoothDiagnosticActivity")
        self.assertEqual(activity.get(ANDROID + "exported"), "false")
        permissions = {item.get(ANDROID + "name"): item for item in manifest.findall("uses-permission")}
        for permission in ("BLUETOOTH", "BLUETOOTH_ADMIN", "ACCESS_FINE_LOCATION"):
            self.assertEqual(permissions[f"android.permission.{permission}"].get(ANDROID + "maxSdkVersion"), "30")
        self.assertEqual(permissions["android.permission.BLUETOOTH_SCAN"].get(ANDROID + "usesPermissionFlags"),
                         "neverForLocation")
        self.assertIn("android.permission.BLUETOOTH_CONNECT", permissions)

    def test_initial_states(self):
        self.assertEqual(self.layouts["activity_main"].tag, "LinearLayout")
        self.assertEqual(self.view("page_home", "connection_status").get(ANDROID + "text"),
                         "@string/connection_unknown")
        self.assertNotEqual(self.view("page_media_settings", "autoplay_enabled").get(ANDROID + "checked"), "true")
        self.assertNotEqual(self.view("page_bridge_settings", "local_bridge_unlock").get(ANDROID + "checked"), "true")
        self.assertEqual(self.view("item_transfer", "transfer_save").get(ANDROID + "visibility"), "gone")
        progress = self.view("activity_share", "share_progress")
        self.assertEqual(progress.get("style"), "?android:attr/progressBarStyleHorizontal")
        self.assertEqual(progress.get(ANDROID + "max"), "100")
        self.assertEqual(self.layouts["transfer_empty"].get(ANDROID + "text"), "@string/transfer_empty")

    def test_layout_text_is_localized(self):
        resources = {language: {value.get("name"): value for value in
                               ET.parse(APP / f"res/{language}/strings.xml").getroot()}
                     for language in ("values", "values-zh-rCN")}
        for root in self.layouts.values():
            for view in root.iter():
                text = view.get(ANDROID + "text")
                if text is None or text.startswith("@android:string/"):
                    continue
                self.assertTrue(text.startswith("@string/"), text)
                key = text[len("@string/"):]
                self.assertIn(key, resources["values"])
                if resources["values"][key].get("translatable") != "false":
                    self.assertIn(key, resources["values-zh-rCN"])

    def test_autoplay_switch_touch_target(self):
        switch = self.view("page_media_settings", "autoplay_enabled")
        # The switch style supplies the 52dp minimum touch target.
        self.assertEqual(switch.get(ANDROID + "layout_width"), "match_parent")
        self.assertEqual(switch.get(ANDROID + "layout_height"), "wrap_content")
        self.assertEqual(switch.get("style"), "@style/BridgeSettingsSwitch")
        styles = ET.parse(APP / "res/values/styles.xml").getroot()
        style = next(style for style in styles.findall("style")
                     if style.get("name") == "BridgeSettingsSwitch")
        minimum = next(item.text for item in style.findall("item")
                       if item.get("name") == "android:minHeight")
        self.assertTrue(minimum.endswith("dp"))
        self.assertGreaterEqual(float(minimum[:-2]), 48)

    def test_theme_uses_a_known_system_font_family(self):
        resources = ET.parse(APP / "res/values/styles.xml").getroot()
        theme = next(style for style in resources.findall("style")
                     if style.get("name") == "Theme.DeskflowBridge")
        family = next(item for item in theme.findall("item")
                      if item.get("name") == "android:fontFamily")
        # Layoutlib interprets unknown names (including "sans") as font paths.
        # A missing asset then fails in Font_Builder_Delegate during inflation.
        self.assertEqual(family.text, "sans-serif")


if __name__ == "__main__":
    unittest.main()
