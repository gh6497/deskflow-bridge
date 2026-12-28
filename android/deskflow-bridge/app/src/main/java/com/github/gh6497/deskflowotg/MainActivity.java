/*
 * deskflow-bridge - Android companion application.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
package com.github.gh6497.deskflowotg;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.app.NotificationManager;
import android.content.ComponentName;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.content.Context;
import android.content.ActivityNotFoundException;
import android.content.pm.PackageManager;
import android.media.session.MediaController;
import android.media.session.MediaSessionManager;
import android.net.ConnectivityManager;
import android.net.LinkAddress;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.os.Build;
import android.provider.Settings;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.text.TextUtils;
import android.util.DisplayMetrics;
import android.view.View;
import android.widget.ArrayAdapter;
import android.widget.EditText;
import android.widget.Spinner;
import android.widget.TextView;
import android.widget.Switch;
import android.widget.Toast;
import rikka.shizuku.Shizuku;
import java.net.Inet4Address;
import java.net.NetworkInterface;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Enumeration;
import java.util.List;
import java.util.LinkedHashSet;
import java.util.Set;

/**
 * Setup and leased Deskflow connection-status screen.
 *
 * The notification-listener permission is required because a normal Android
 * application cannot call the shell-only media_session command. Once the
 * permission is enabled, Android binds DeskflowNotificationListenerService
 * automatically. The service handles USB removal and optional, user-selected
 * player resume on a fresh Deskflow connection event.
 */
public final class MainActivity extends Activity {
    private static final int REQUEST_CONNECTION_NOTIFICATIONS = 1;
    private TextView status;
    private TextView connectionStatus;
    private TextView connectionTransport;
    private TextView bluetoothLink;
    private BluetoothLinkStatus bluetooth;
    private TextView autoplayTarget;
    private TextView wirelessAdbAddresses;
    private View connectionNotificationSettings;
    private EditText localBridgeHost;
    private EditText localBridgeName;
    private EditText localBridgeSensitivity;
    private EditText localBridgeFingerprint;
    private EditText localBridgeUnlockPin;
    private Switch localBridgeTls;
    private Switch localBridgeClipboard;
    private Switch localBridgeUnlock;
    private Spinner localBridgeMouseMode;
    private TextView localBridgeStatus;
    private AndroidBridgeHost bridgeHost = BridgeRuntime.host();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable refreshConnection = new Runnable() {
        @Override
        public void run() {
            ConnectionStatusReceiver.Report report = ConnectionStatusReceiver.report(MainActivity.this);
            String state = report.state();
            int text = R.string.connection_unknown;
            if ("connecting".equals(state)) text = R.string.connection_connecting;
            else if ("connected".equals(state)) text = R.string.connection_connected;
            else if ("disconnecting".equals(state)) text = R.string.connection_disconnecting;
            else if ("disconnected".equals(state)) text = R.string.connection_disconnected;
            connectionStatus.setText(text);
            int method = switch (report.transport()) {
                case "usb" -> R.string.connection_transport_aoa;
                case "uhid" -> R.string.connection_transport_uhid;
                case "ble" -> R.string.connection_transport_ble;
                default -> R.string.connection_transport_unknown;
            };
            connectionTransport.setText(method);
            String local = bluetooth.display();
            bluetoothLink.setText(local);
            bluetoothLink.setVisibility(local.isEmpty() ? View.GONE : View.VISIBLE);
            handler.postDelayed(this, 1000);
        }
    };
    private final Runnable refreshLocalBridge = new Runnable() {
        @Override
        public void run() {
            if (localBridgeStatus != null) {
                localBridgeStatus.setText(getString(R.string.local_bridge_status,
                        bridgeHost.status()));
            }
            handler.postDelayed(this, 500);
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);
        status = findViewById(R.id.notification_status);
        connectionStatus = findViewById(R.id.connection_status);
        connectionTransport = findViewById(R.id.connection_transport);
        bluetoothLink = findViewById(R.id.bluetooth_link);
        bluetooth = BluetoothLinkStatus.get(this);
        autoplayTarget = findViewById(R.id.autoplay_target);
        wirelessAdbAddresses = findViewById(R.id.wireless_adb_addresses);
        localBridgeHost = findViewById(R.id.local_bridge_host);
        localBridgeName = findViewById(R.id.local_bridge_name);
        localBridgeSensitivity = findViewById(R.id.local_bridge_sensitivity);
        localBridgeFingerprint = findViewById(R.id.local_bridge_fingerprint);
        localBridgeUnlockPin = findViewById(R.id.local_bridge_unlock_pin);
        localBridgeTls = findViewById(R.id.local_bridge_tls);
        localBridgeClipboard = findViewById(R.id.local_bridge_clipboard);
        localBridgeUnlock = findViewById(R.id.local_bridge_unlock);
        localBridgeMouseMode = findViewById(R.id.local_bridge_mouse_mode);
        localBridgeStatus = findViewById(R.id.local_bridge_status);
        localBridgeMouseMode.setAdapter(new ArrayAdapter<>(this,
                android.R.layout.simple_spinner_dropdown_item,
                getResources().getStringArray(R.array.local_bridge_mouse_modes)));
        localBridgeHost.setText(getPreferences(MODE_PRIVATE).getString("bridge_host", ""));
        localBridgeName.setText(getPreferences(MODE_PRIVATE).getString("bridge_name", "android"));
        localBridgeSensitivity.setText(getPreferences(MODE_PRIVATE)
                .getString("bridge_sensitivity", "1.0"));
        localBridgeTls.setChecked(getPreferences(MODE_PRIVATE).getBoolean("bridge_tls", false));
        localBridgeFingerprint.setText(getPreferences(MODE_PRIVATE)
                .getString("bridge_fingerprint", ""));
        localBridgeFingerprint.setEnabled(localBridgeTls.isChecked());
        localBridgeTls.setOnCheckedChangeListener((button, checked) ->
                localBridgeFingerprint.setEnabled(checked));
        localBridgeClipboard.setChecked(LocalBridgeSettings.clipboardEnabled(this));
        localBridgeClipboard.setOnCheckedChangeListener((button, checked) -> {
            LocalBridgeSettings.setClipboardEnabled(this, checked);
            bridgeHost.setClipboardEnabled(checked);
        });
        localBridgeUnlock.setChecked(LocalBridgeSettings.unlockEnabled(this));
        localBridgeUnlockPin.setText(LocalBridgeSettings.unlockPin(this));

        Switch connectionNotifications = findViewById(R.id.connection_notifications_enabled);
        connectionNotifications.setChecked(ConnectionNotifications.enabled(this));
        connectionNotificationSettings = findViewById(R.id.connection_notification_settings);
        connectionNotificationSettings.setOnClickListener(view -> openConnectionNotificationSettings());
        connectionNotificationSettings.setVisibility(connectionNotifications.isChecked() ? View.VISIBLE : View.GONE);
        connectionNotifications.setOnCheckedChangeListener((button, checked) -> {
            ConnectionNotifications.setEnabled(this, checked);
            connectionNotificationSettings.setVisibility(checked ? View.VISIBLE : View.GONE);
            if (checked) {
                ConnectionNotifications.createChannel(this);
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU &&
                        checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
                    requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS},
                            REQUEST_CONNECTION_NOTIFICATIONS);
                }
            }
        });

        findViewById(R.id.wireless_adb_settings).setOnClickListener(view -> openWirelessAdbSettings());
        findViewById(R.id.wireless_adb_wifi_settings).setOnClickListener(view ->
                startActivity(new Intent(Settings.ACTION_WIFI_SETTINGS)));
        findViewById(R.id.wireless_adb_copy_address).setOnClickListener(view -> copyWirelessAdbAddress());
        findViewById(R.id.open_bluetooth_diagnostic).setOnClickListener(view ->
                startActivity(new Intent(this, BluetoothDiagnosticActivity.class)));

        findViewById(R.id.notification_settings).setOnClickListener(view -> {
            startActivity(new Intent("android.settings.ACTION_NOTIFICATION_LISTENER_SETTINGS"));
        });
        Switch autoplay = findViewById(R.id.autoplay_enabled);
        autoplay.setChecked(AutoplaySettings.enabled(this));
        autoplay.setOnCheckedChangeListener((button, checked) ->
                AutoplaySettings.prefs(this).edit().putBoolean("enabled", checked).apply());
        updateAutoplayTarget();
        findViewById(R.id.autoplay_select_player).setOnClickListener(view -> selectAutoplayPlayer());
        findViewById(R.id.open_transfers).setOnClickListener(view ->
                startActivity(new Intent(this, TransferActivity.class)));
        findViewById(R.id.local_bridge_shizuku).setOnClickListener(view -> requestShizuku());
        findViewById(R.id.local_bridge_root).setOnClickListener(view -> requestRoot());
        findViewById(R.id.local_bridge_start).setOnClickListener(view -> startLocalBridge());
        findViewById(R.id.local_bridge_stop).setOnClickListener(view -> stopLocalBridge());
    }

    @Override
    protected void onResume() {
        super.onResume();
        handler.removeCallbacks(refreshConnection);
        refreshConnection.run();
        if (status != null) {
            status.setText(notificationListenerEnabled()
                    ? R.string.status_access_enabled
                    : R.string.status_access_required);
        }
        updateWirelessAdbAddresses();
        handler.removeCallbacks(refreshLocalBridge);
        refreshLocalBridge.run();
    }

    @Override
    protected void onPause() {
        handler.removeCallbacks(refreshConnection);
        handler.removeCallbacks(refreshLocalBridge);
        super.onPause();
    }

    private void requestShizuku() {
        if (!(bridgeHost instanceof ShizukuBridgeHost)) {
            bridgeHost.unbind(true);
            bridgeHost = BridgeRuntime.useShizuku();
        }
        try {
            if (!Shizuku.pingBinder()) {
                Toast.makeText(this, R.string.local_bridge_shizuku_unavailable,
                        Toast.LENGTH_LONG).show();
                Intent intent = getPackageManager().getLaunchIntentForPackage(
                        "moe.shizuku.privileged.api");
                if (intent != null) startActivity(intent);
                return;
            }
            if (Shizuku.checkSelfPermission() != PackageManager.PERMISSION_GRANTED) {
                Shizuku.requestPermission(100);
                Toast.makeText(this, R.string.local_bridge_shizuku_permission,
                        Toast.LENGTH_LONG).show();
                return;
            }
            if (!bridgeHost.isBound() && !bridgeHost.bind(
                    () -> Toast.makeText(this, R.string.local_bridge_shizuku_ready,
                            Toast.LENGTH_SHORT).show(),
                    () -> Toast.makeText(this, R.string.local_bridge_shizuku_disconnected,
                            Toast.LENGTH_SHORT).show())) {
                Toast.makeText(this, R.string.local_bridge_shizuku_bind_failed,
                        Toast.LENGTH_LONG).show();
            }
        } catch (RuntimeException exception) {
            Toast.makeText(this, R.string.local_bridge_shizuku_bind_failed,
                    Toast.LENGTH_LONG).show();
        }
    }

    private void requestRoot() {
        if (!(bridgeHost instanceof RootBridgeHost)) {
            bridgeHost.unbind(true);
            bridgeHost = BridgeRuntime.useRoot();
        }
        if (bridgeHost.isBound()) {
            Toast.makeText(this, R.string.local_bridge_root_ready, Toast.LENGTH_SHORT).show();
            return;
        }
        if (!bridgeHost.bind(
                () -> Toast.makeText(this, R.string.local_bridge_root_ready,
                        Toast.LENGTH_SHORT).show(),
                () -> Toast.makeText(this, R.string.local_bridge_root_disconnected,
                        Toast.LENGTH_SHORT).show())) {
            Toast.makeText(this, R.string.local_bridge_root_bind_failed,
                    Toast.LENGTH_LONG).show();
        }
    }

    private void startLocalBridge() {
        if (!bridgeHost.isBound()) {
            requestShizuku();
            return;
        }
        String host = localBridgeHost.getText().toString().trim();
        String name = localBridgeName.getText().toString().trim();
        double sensitivity = parseSensitivity(localBridgeSensitivity.getText().toString());
        boolean clipboard = localBridgeClipboard.isChecked();
        boolean unlock = localBridgeUnlock.isChecked();
        String unlockPin = localBridgeUnlockPin.getText().toString().trim();
        boolean tls = localBridgeTls.isChecked();
        String fingerprint = localBridgeFingerprint.getText().toString().trim();
        if (host.isEmpty() || name.isEmpty() || sensitivity <= 0) {
            Toast.makeText(this, R.string.local_bridge_invalid_config,
                    Toast.LENGTH_LONG).show();
            return;
        }
        if (tls && fingerprint.isEmpty()) {
            Toast.makeText(this, R.string.local_bridge_tls_fingerprint_required,
                    Toast.LENGTH_LONG).show();
            return;
        }
        if (unlock && !validUnlockPin(unlockPin)) {
            Toast.makeText(this, R.string.local_bridge_unlock_invalid,
                    Toast.LENGTH_LONG).show();
            return;
        }
        getPreferences(MODE_PRIVATE).edit()
                .putString("bridge_host", host)
                .putString("bridge_name", name)
                .putString("bridge_sensitivity", Double.toString(sensitivity))
                .putBoolean("bridge_tls", tls)
                .putString("bridge_fingerprint", fingerprint)
                .apply();
        LocalBridgeSettings.setClipboardEnabled(this, clipboard);
        LocalBridgeSettings.setUnlockSettings(this, unlock, unlockPin);
        Intent service = new Intent(this, BridgeForegroundService.class);
        if (Build.VERSION.SDK_INT >= 26) startForegroundService(service);
        else startService(service);
        String mode = (String)localBridgeMouseMode.getSelectedItem();
        int mouseMode = "relative".equals(mode) ? 1 : "absolute-mouse".equals(mode) ? 2 :
                "absolute-touch".equals(mode) ? 3 : 0;
        DisplayMetrics metrics = new DisplayMetrics();
        getWindowManager().getDefaultDisplay().getRealMetrics(metrics);
        if (!bridgeHost.start(host, 24800, name, metrics.widthPixels, metrics.heightPixels,
                mouseMode, Build.VERSION.SDK_INT, sensitivity, readPointerSpeed(), 1.0,
                clipboard,
                unlock ? unlockPin : "", tls, fingerprint)) {
            stopService(service);
            Toast.makeText(this, R.string.local_bridge_start_failed,
                    Toast.LENGTH_LONG).show();
            return;
        }
        bridgeHost.updateDisplay(metrics.widthPixels, metrics.heightPixels,
                getWindowManager().getDefaultDisplay().getRotation());
    }

    private void stopLocalBridge() {
        bridgeHost.stop();
        stopService(new Intent(this, BridgeForegroundService.class));
    }

    private static double parseSensitivity(String value) {
        try {
            double parsed = Double.parseDouble(value.trim());
            return parsed >= 1.0 && parsed <= 10.0 ? parsed : 0.0;
        } catch (NumberFormatException ignored) {
            return 0.0;
        }
    }

    private int readPointerSpeed() {
        try {
            return Settings.System.getInt(getContentResolver(), "pointer_speed", 0);
        } catch (RuntimeException ignored) {
            return 0;
        }
    }

    private static boolean validUnlockPin(String value) {
        return value.length() >= 4 && value.length() <= 32 &&
                value.matches("[0-9]+");
    }

    private void openConnectionNotificationSettings() {
        ConnectionNotifications.createChannel(this);
        NotificationManager manager = getSystemService(NotificationManager.class);
        Intent intent = new Intent(Settings.ACTION_APP_NOTIFICATION_SETTINGS);
        if (manager != null && manager.areNotificationsEnabled()) {
            intent.setAction(Settings.ACTION_CHANNEL_NOTIFICATION_SETTINGS);
            intent.putExtra(Settings.EXTRA_CHANNEL_ID, ConnectionNotifications.CHANNEL_ID);
        }
        startActivity(intent.putExtra(Settings.EXTRA_APP_PACKAGE, getPackageName()));
    }

    private String playerLabel(String target) {
        try {
            PackageManager manager = getPackageManager();
            return manager.getApplicationLabel(manager.getApplicationInfo(target, 0))
                    + " (" + target + ")";
        } catch (PackageManager.NameNotFoundException exception) {
            return target;
        }
    }

    private void updateAutoplayTarget() {
        String target = AutoplaySettings.target(this);
        autoplayTarget.setText(target.isEmpty() ? getString(R.string.autoplay_no_target)
                : getString(R.string.autoplay_target, playerLabel(target)));
    }

    private void selectAutoplayPlayer() {
        if (!notificationListenerEnabled()) {
            Toast.makeText(this, R.string.status_access_required, Toast.LENGTH_LONG).show();
            return;
        }
        MediaSessionManager manager = (MediaSessionManager) getSystemService(Context.MEDIA_SESSION_SERVICE);
        if (manager == null) return;
        Set<String> packages = new LinkedHashSet<>();
        try {
            for (MediaController controller : manager.getActiveSessions(
                    new ComponentName(this, DeskflowNotificationListenerService.class))) {
                packages.add(controller.getPackageName());
            }
        } catch (RuntimeException exception) {
            Toast.makeText(this, R.string.autoplay_unavailable, Toast.LENGTH_LONG).show();
            return;
        }
        if (packages.isEmpty()) {
            Toast.makeText(this, R.string.autoplay_no_sessions, Toast.LENGTH_LONG).show();
            return;
        }
        String[] targets = packages.toArray(new String[0]);
        String[] labels = new String[targets.length];
        for (int i = 0; i < targets.length; ++i) labels[i] = playerLabel(targets[i]);
        new AlertDialog.Builder(this).setTitle(R.string.autoplay_select_player)
                .setItems(labels, (dialog, index) -> {
                    AutoplaySettings.prefs(this).edit().putString("target", targets[index]).apply();
                    updateAutoplayTarget();
                }).setNegativeButton(android.R.string.cancel, null).show();
    }

    private boolean notificationListenerEnabled() {
        String enabled = Settings.Secure.getString(
                getContentResolver(), "enabled_notification_listeners");
        if (TextUtils.isEmpty(enabled)) return false;
        ComponentName component = new ComponentName(this,
                DeskflowNotificationListenerService.class);
        for (String value : enabled.split(":")) {
            if (component.equals(ComponentName.unflattenFromString(value))) return true;
        }
        return false;
    }

    private void openWirelessAdbSettings() {
        try {
            startActivity(new Intent("android.settings.WIRELESS_DEBUGGING_SETTINGS"));
        } catch (ActivityNotFoundException exception) {
            try {
                startActivity(new Intent(Settings.ACTION_APPLICATION_DEVELOPMENT_SETTINGS));
            } catch (ActivityNotFoundException ignored) {
                startActivity(new Intent(Settings.ACTION_SETTINGS));
            }
        }
    }

    private List<String> wirelessIpv4Addresses() {
        LinkedHashSet<String> addresses = new LinkedHashSet<>();
        ConnectivityManager manager = (ConnectivityManager) getSystemService(Context.CONNECTIVITY_SERVICE);
        if (manager != null) {
            Network network = manager.getActiveNetwork();
            NetworkCapabilities capabilities = network == null ? null : manager.getNetworkCapabilities(network);
            LinkProperties properties = network == null ? null : manager.getLinkProperties(network);
            if (capabilities != null && properties != null &&
                    (capabilities.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) ||
                     capabilities.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET))) {
                for (LinkAddress link : properties.getLinkAddresses()) {
                    if (link.getAddress() instanceof Inet4Address)
                        addresses.add(link.getAddress().getHostAddress());
                }
            }
        }
        if (addresses.isEmpty()) {
            try {
                Enumeration<NetworkInterface> interfaces = NetworkInterface.getNetworkInterfaces();
                while (interfaces != null && interfaces.hasMoreElements()) {
                    NetworkInterface networkInterface = interfaces.nextElement();
                    if (!networkInterface.isUp() || networkInterface.isLoopback()) continue;
                    Enumeration<java.net.InetAddress> values = networkInterface.getInetAddresses();
                    while (values.hasMoreElements()) {
                        java.net.InetAddress address = values.nextElement();
                        if (address instanceof Inet4Address && !address.isLoopbackAddress())
                            addresses.add(address.getHostAddress());
                    }
                }
            } catch (Exception ignored) {
                // The active-network path is sufficient on normal Android builds.
            }
        }
        List<String> result = new ArrayList<>(addresses);
        Collections.sort(result);
        return result;
    }

    private void updateWirelessAdbAddresses() {
        if (wirelessAdbAddresses == null) return;
        List<String> addresses = wirelessIpv4Addresses();
        wirelessAdbAddresses.setText(addresses.isEmpty()
                ? getString(R.string.wireless_adb_no_address)
                : getString(R.string.wireless_adb_addresses, TextUtils.join(", ", addresses)));
    }

    private void copyWirelessAdbAddress() {
        List<String> addresses = wirelessIpv4Addresses();
        if (addresses.isEmpty()) {
            Toast.makeText(this, R.string.wireless_adb_wifi_required, Toast.LENGTH_LONG).show();
            return;
        }
        ClipboardManager clipboard = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
        if (clipboard != null) {
            clipboard.setPrimaryClip(ClipData.newPlainText("Wireless ADB address", addresses.get(0)));
            Toast.makeText(this, R.string.wireless_adb_address_copied, Toast.LENGTH_SHORT).show();
        }
    }

}
