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
import android.content.res.ColorStateList;
import android.content.pm.PackageManager;
import android.media.session.MediaController;
import android.media.session.MediaSessionManager;
import android.net.ConnectivityManager;
import android.net.LinkAddress;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.Uri;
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
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.Spinner;
import android.widget.TextView;
import android.widget.Switch;
import android.widget.Toast;
import rikka.shizuku.Shizuku;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.Inet4Address;
import java.net.NetworkInterface;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Enumeration;
import java.util.List;
import java.util.LinkedHashSet;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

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
    private static final int PAGE_HOME = 0;
    private static final int PAGE_SETTINGS = 1;
    private static final int PAGE_BRIDGE_SETTINGS = 2;
    private static final int PAGE_MEDIA_SETTINGS = 3;
    private static final int PAGE_TOOLS_SETTINGS = 4;
    private static final int PAGE_FILES = 5;

    private static final int REQUEST_CONNECTION_NOTIFICATIONS = 1;
    private static final int REQUEST_TRANSFER_SAVE = 2;
    private static final int REQUEST_TRANSFER_FOLDER = 3;
    private static final int REQUEST_SHIZUKU_PERMISSION = 100;
    private TextView status;
    private TextView connectionStatus;
    private TextView connectionTransport;
    private TextView bluetoothLink;
    private View connectionStatusDot;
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
    private TextView localBridgeProfileEditorTitle;
    private TextView mediaAccessStatus;
    private View localBridgeAdvancedContent;
    private TextView localBridgeAdvancedToggle;
    private LinearLayout localBridgeProfiles;
    private final ArrayList<LocalBridgeSettings.Profile> bridgeProfiles = new ArrayList<>();
    private String selectedBridgeProfileId;
    private View homePage;
    private View settingsPage;
    private View bridgeSettingsPage;
    private View mediaSettingsPage;
    private View toolsSettingsPage;
    private View filesPage;
    private TextView navHome;
    private TextView navFiles;
    private TextView navSettings;
    private TextView homeBridgeProfile;
    private TextView homeBridgeStatus;
    private Button homeBridgeAction;
    private Button homeBridgeEdit;
    private int visiblePage = PAGE_HOME;
    private TextView transferStatus;
    private TextView transferDestination;
    private LinearLayout transferRows;
    private Switch transferAutoPublic;
    private String transferSavingId;
    private boolean transferBusy;
    private boolean enablePublicAfterFolder;
    private Runnable pendingShizukuAction;
    private boolean waitingForShizukuPermission;
    private final ExecutorService transferWorker = Executors.newSingleThreadExecutor();
    private final Shizuku.OnRequestPermissionResultListener shizukuPermissionListener =
            (requestCode, grantResult) -> {
                if (requestCode != REQUEST_SHIZUKU_PERMISSION) return;
                waitingForShizukuPermission = false;
                Runnable action = pendingShizukuAction;
                if (grantResult != PackageManager.PERMISSION_GRANTED) {
                    pendingShizukuAction = null;
                    Toast.makeText(this, R.string.local_bridge_shizuku_permission_denied,
                            Toast.LENGTH_LONG).show();
                    return;
                }
                requestShizuku(action);
            };
    private AndroidBridgeHost bridgeHost = BridgeRuntime.host();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable refreshConnection = new Runnable() {
        @Override
        public void run() {
            ConnectionStatusReceiver.Report report = ConnectionStatusReceiver.report(MainActivity.this);
            String desktopState = report.state();
            String bridgeState = bridgeHost.status();
            boolean phoneBridge = isLocalBridgeActive(bridgeState);
            String state = phoneBridge ? bridgeState : desktopState;
            int text = R.string.connection_unknown;
            if ("starting".equals(state) || "connecting".equals(state)) text = R.string.connection_connecting;
            else if ("connected".equals(state)) text = R.string.connection_connected;
            else if ("disconnecting".equals(state)) text = R.string.connection_disconnecting;
            else if ("disconnected".equals(state)) text = R.string.connection_disconnected;
            else if (phoneBridge) text = R.string.connection_bridge_error;
            connectionStatus.setText(text);
            int dotColor = "connected".equals(state) ? R.color.status_dot
                    : "starting".equals(state) || "connecting".equals(state) || "disconnecting".equals(state)
                    ? R.color.status_dot_pending
                    : "disconnected".equals(state) || phoneBridge ? R.color.status_dot_disconnected
                    : R.color.status_dot_unknown;
            if (connectionStatusDot != null)
                connectionStatusDot.setBackgroundTintList(ColorStateList.valueOf(getColor(dotColor)));
            int method = phoneBridge ? R.string.connection_transport_phone_uhid : switch (report.transport()) {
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
            updateLocalBridgeOverview(bridgeHost.status());
            handler.postDelayed(this, 500);
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);
        Shizuku.addRequestPermissionResultListener(shizukuPermissionListener);
        SystemBars.apply(findViewById(R.id.main_root));
        homePage = findViewById(R.id.home_page);
        settingsPage = findViewById(R.id.settings_page);
        bridgeSettingsPage = findViewById(R.id.bridge_settings_page);
        mediaSettingsPage = findViewById(R.id.media_settings_page);
        toolsSettingsPage = findViewById(R.id.tools_settings_page);
        filesPage = findViewById(R.id.files_page);
        navHome = findViewById(R.id.nav_home);
        navFiles = findViewById(R.id.nav_files);
        navSettings = findViewById(R.id.nav_settings);
        homeBridgeProfile = findViewById(R.id.home_bridge_profile);
        homeBridgeStatus = findViewById(R.id.home_bridge_status);
        homeBridgeAction = findViewById(R.id.home_bridge_action);
        homeBridgeEdit = findViewById(R.id.home_bridge_edit);
        navFiles.setOnClickListener(view -> showFilesPage());
        navHome.setOnClickListener(view -> showPage(false));
        navSettings.setOnClickListener(view -> showPage(true));
        findViewById(R.id.settings_bridge_entry).setOnClickListener(
                view -> showSettingsSection(PAGE_BRIDGE_SETTINGS));
        findViewById(R.id.settings_media_entry).setOnClickListener(
                view -> showSettingsSection(PAGE_MEDIA_SETTINGS));
        findViewById(R.id.settings_tools_entry).setOnClickListener(
                view -> showSettingsSection(PAGE_TOOLS_SETTINGS));
        findViewById(R.id.bridge_settings_back).setOnClickListener(view -> showPage(true));
        findViewById(R.id.media_settings_back).setOnClickListener(view -> showPage(true));
        findViewById(R.id.tools_settings_back).setOnClickListener(view -> showPage(true));
        showPage(false);
        status = findViewById(R.id.notification_status);
        connectionStatus = findViewById(R.id.connection_status);
        connectionTransport = findViewById(R.id.connection_transport);
        bluetoothLink = findViewById(R.id.bluetooth_link);
        connectionStatusDot = findViewById(R.id.connection_status_dot);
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
        mediaAccessStatus = findViewById(R.id.media_access_status);
        localBridgeAdvancedContent = findViewById(R.id.local_bridge_advanced_content);
        localBridgeAdvancedToggle = findViewById(R.id.local_bridge_advanced_toggle);
        transferStatus = findViewById(R.id.transfer_status);
        transferDestination = findViewById(R.id.transfer_destination);
        transferRows = findViewById(R.id.transfer_rows);
        transferAutoPublic = findViewById(R.id.transfer_auto_public);
        localBridgeMouseMode.setAdapter(new ArrayAdapter<>(this,
                android.R.layout.simple_spinner_dropdown_item,
                getResources().getStringArray(R.array.local_bridge_mouse_modes)));
        localBridgeProfiles = findViewById(R.id.local_bridge_profiles);
        localBridgeProfileEditorTitle = findViewById(R.id.local_bridge_profile_editor_title);
        initializeBridgeProfiles();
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
        findViewById(R.id.local_bridge_advanced_header).setOnClickListener(view ->
                toggleAdvancedBridgeSettings());
        initializeTransferPage();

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
        View openBluetooth = findViewById(R.id.open_bluetooth_diagnostic);
        openBluetooth.setOnClickListener(view -> openBluetoothDiagnostic());
        findViewById(R.id.home_open_bluetooth).setOnClickListener(view -> openBluetoothDiagnostic());

        findViewById(R.id.notification_settings).setOnClickListener(view -> {
            startActivity(new Intent("android.settings.ACTION_NOTIFICATION_LISTENER_SETTINGS"));
        });
        Switch autoplay = findViewById(R.id.autoplay_enabled);
        autoplay.setChecked(AutoplaySettings.enabled(this));
        autoplay.setOnCheckedChangeListener((button, checked) ->
                AutoplaySettings.prefs(this).edit().putBoolean("enabled", checked).apply());
        updateAutoplayTarget();
        findViewById(R.id.autoplay_select_player).setOnClickListener(view -> selectAutoplayPlayer());
        findViewById(R.id.open_transfers).setOnClickListener(view -> showFilesPage());
        homeBridgeAction.setOnClickListener(view -> onHomeBridgeAction());
        homeBridgeEdit.setOnClickListener(view -> showSettingsSection(PAGE_BRIDGE_SETTINGS));
        findViewById(R.id.local_bridge_add_profile).setOnClickListener(view -> addBridgeProfile());
        findViewById(R.id.local_bridge_shizuku).setOnClickListener(view -> requestShizuku());
        findViewById(R.id.local_bridge_root).setOnClickListener(view -> requestRoot());
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (pendingShizukuAction != null && !waitingForShizukuPermission) {
            try {
                if (Shizuku.pingBinder()) requestShizuku(pendingShizukuAction);
            } catch (RuntimeException ignored) {
                // Shizuku may still be starting when the app returns to the foreground.
            }
        }
        handler.removeCallbacks(refreshConnection);
        refreshConnection.run();
        if (status != null) {
            status.setText(notificationListenerEnabled()
                    ? R.string.status_access_enabled
                    : R.string.status_access_required);
        }
        updateMediaAccessStatus();
        updateWirelessAdbAddresses();
        handler.removeCallbacks(refreshLocalBridge);
        refreshLocalBridge.run();
        if (visiblePage == PAGE_FILES) refreshTransferPage();
    }

    @Override
    protected void onPause() {
        saveCurrentBridgeProfile();
        handler.removeCallbacks(refreshConnection);
        handler.removeCallbacks(refreshLocalBridge);
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        Shizuku.removeRequestPermissionResultListener(shizukuPermissionListener);
        transferWorker.shutdownNow();
        super.onDestroy();
    }

    private void requestShizuku() {
        requestShizuku(null);
    }

    private void requestShizuku(Runnable afterReady) {
        pendingShizukuAction = afterReady;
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
                waitingForShizukuPermission = true;
                Shizuku.requestPermission(REQUEST_SHIZUKU_PERMISSION);
                Toast.makeText(this, R.string.local_bridge_shizuku_permission,
                        Toast.LENGTH_LONG).show();
                return;
            }
            if (bridgeHost.isBound()) {
                Runnable action = pendingShizukuAction;
                pendingShizukuAction = null;
                if (action != null) action.run();
                return;
            }
            if (!bridgeHost.bind(
                    () -> {
                        Toast.makeText(this, R.string.local_bridge_shizuku_ready,
                                Toast.LENGTH_SHORT).show();
                        Runnable action = pendingShizukuAction;
                        pendingShizukuAction = null;
                        if (action != null) action.run();
                    },
                    () -> Toast.makeText(this, R.string.local_bridge_shizuku_disconnected,
                            Toast.LENGTH_SHORT).show())) {
                pendingShizukuAction = null;
                Toast.makeText(this, R.string.local_bridge_shizuku_bind_failed,
                        Toast.LENGTH_LONG).show();
            }
        } catch (RuntimeException exception) {
            waitingForShizukuPermission = false;
            pendingShizukuAction = null;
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
        startLocalBridge(false);
    }

    private void startLocalBridge(boolean reconnect) {
        if (!reconnect && isLocalBridgeActive(bridgeHost.status())) return;
        if (!bridgeHost.isBound()) {
            requestShizuku(() -> startLocalBridge(false));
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
        if (reconnect && isLocalBridgeActive(bridgeHost.status())) bridgeHost.stop();
        saveCurrentBridgeProfile();
        LocalBridgeSettings.setClipboardEnabled(this, clipboard);
        LocalBridgeSettings.setUnlockSettings(this, unlock, unlockPin);
        Intent service = new Intent(this, BridgeForegroundService.class);
        if (Build.VERSION.SDK_INT >= 26) startForegroundService(service);
        else startService(service);
        int mode = localBridgeMouseMode.getSelectedItemPosition();
        int mouseMode = mode == 1 ? 1 : mode == 2 ? 2 : mode == 3 ? 3 : 0;
        DisplayMetrics metrics = new DisplayMetrics();
        getWindowManager().getDefaultDisplay().getRealMetrics(metrics);
        updateLocalBridgeOverview("connecting");
        if (!bridgeHost.start(host, 24800, name, metrics.widthPixels, metrics.heightPixels,
                mouseMode, Build.VERSION.SDK_INT, sensitivity, readPointerSpeed(), 1.0,
                clipboard,
                unlock ? unlockPin : "", tls, fingerprint)) {
            stopService(service);
            Toast.makeText(this, R.string.local_bridge_start_failed,
                    Toast.LENGTH_LONG).show();
            updateLocalBridgeOverview(bridgeHost.status());
            return;
        }
        bridgeHost.updateDisplay(metrics.widthPixels, metrics.heightPixels,
                getWindowManager().getDefaultDisplay().getRotation());
    }

    private void stopLocalBridge() {
        bridgeHost.stop();
        stopService(new Intent(this, BridgeForegroundService.class));
        updateLocalBridgeOverview(bridgeHost.status());
    }

    private void reconnectLocalBridge() {
        if (!bridgeHost.isBound()) {
            requestShizuku();
            return;
        }
        startLocalBridge(true);
    }

    static boolean isLocalBridgeActive(String state) {
        return state != null && !state.isEmpty() &&
                !"stopped".equals(state) && !"unbound".equals(state) &&
                !"disconnected".equals(state);
    }

    private void updateLocalBridgeOverview(String state) {
        if (homeBridgeAction == null || homeBridgeProfile == null
                || homeBridgeStatus == null || homeBridgeEdit == null) return;
        LocalBridgeSettings.Profile profile = selectedBridgeProfile();
        boolean configured = hasUsableBridgeConfiguration(profile);
        if (configured) {
            String name = profile.name.trim();
            String host = profile.host.trim();
            homeBridgeProfile.setText(getString(R.string.home_bridge_profile, name, host));
            homeBridgeEdit.setVisibility(View.VISIBLE);
        } else {
            homeBridgeProfile.setText(R.string.home_bridge_not_configured);
            homeBridgeEdit.setVisibility(View.GONE);
        }
        homeBridgeStatus.setText(getString(R.string.home_bridge_status,
                getString(localBridgeStatusText(state))));
        boolean active = isLocalBridgeActive(state);
        if (!configured) {
            homeBridgeAction.setText(R.string.home_configure_bridge);
            homeBridgeAction.setEnabled(true);
        } else if (active) {
            homeBridgeAction.setText(R.string.local_bridge_stop);
            homeBridgeAction.setEnabled(true);
        } else {
            homeBridgeAction.setText(R.string.home_connect_bridge);
            homeBridgeAction.setEnabled(true);
        }
    }

    private void onHomeBridgeAction() {
        saveCurrentBridgeProfile();
        LocalBridgeSettings.Profile profile = selectedBridgeProfile();
        if (!hasUsableBridgeConfiguration(profile)) {
            showSettingsSection(PAGE_BRIDGE_SETTINGS);
            return;
        }
        if (isLocalBridgeActive(bridgeHost.status())) stopLocalBridge();
        else startLocalBridge();
    }

    private boolean hasUsableBridgeConfiguration(LocalBridgeSettings.Profile profile) {
        if (profile == null || profile.host.trim().isEmpty() || profile.name.trim().isEmpty()
                || parseSensitivity(profile.sensitivity) <= 0) return false;
        if (profile.tls && profile.fingerprint.trim().isEmpty()) return false;
        return !LocalBridgeSettings.unlockEnabled(this)
                || validUnlockPin(LocalBridgeSettings.unlockPin(this));
    }

    private int localBridgeStatusText(String state) {
        if ("starting".equals(state)) return R.string.local_bridge_status_starting;
        if ("connecting".equals(state)) return R.string.local_bridge_status_connecting;
        if ("connected".equals(state)) return R.string.local_bridge_status_connected;
        if ("disconnecting".equals(state)) return R.string.local_bridge_status_disconnecting;
        if ("disconnected".equals(state)) return R.string.local_bridge_status_disconnected;
        if (state == null || state.isEmpty() || "stopped".equals(state) || "unbound".equals(state))
            return R.string.local_bridge_status_stopped;
        return R.string.local_bridge_status_error;
    }

    private void initializeBridgeProfiles() {
        bridgeProfiles.clear();
        bridgeProfiles.addAll(LocalBridgeSettings.profiles(this));
        if (bridgeProfiles.isEmpty()) {
            LocalBridgeSettings.Profile profile = new LocalBridgeSettings.Profile();
            profile.host = getPreferences(MODE_PRIVATE).getString("bridge_host", "");
            profile.name = getPreferences(MODE_PRIVATE).getString("bridge_name", "android");
            profile.sensitivity = getPreferences(MODE_PRIVATE)
                    .getString("bridge_sensitivity", "1.0");
            profile.tls = getPreferences(MODE_PRIVATE).getBoolean("bridge_tls", false);
            profile.fingerprint = getPreferences(MODE_PRIVATE)
                    .getString("bridge_fingerprint", "");
            bridgeProfiles.add(profile);
            LocalBridgeSettings.saveProfiles(this, bridgeProfiles);
        }
        selectedBridgeProfileId = LocalBridgeSettings.selectedProfile(this);
        if (findBridgeProfile(selectedBridgeProfileId) == null)
            selectedBridgeProfileId = bridgeProfiles.get(0).id;
        LocalBridgeSettings.setSelectedProfile(this, selectedBridgeProfileId);
        loadSelectedBridgeProfile();
        renderBridgeProfiles();
    }

    private LocalBridgeSettings.Profile findBridgeProfile(String id) {
        for (LocalBridgeSettings.Profile profile : bridgeProfiles)
            if (profile.id.equals(id)) return profile;
        return null;
    }

    private LocalBridgeSettings.Profile selectedBridgeProfile() {
        return findBridgeProfile(selectedBridgeProfileId);
    }

    private void loadSelectedBridgeProfile() {
        LocalBridgeSettings.Profile profile = selectedBridgeProfile();
        if (profile == null) return;
        localBridgeHost.setText(profile.host);
        localBridgeName.setText(profile.name);
        localBridgeSensitivity.setText(profile.sensitivity);
        localBridgeMouseMode.setSelection(Math.max(0, Math.min(3, profile.mouseMode)));
        localBridgeTls.setChecked(profile.tls);
        localBridgeFingerprint.setText(profile.fingerprint);
        localBridgeFingerprint.setEnabled(profile.tls);
        String title = profile.name.trim().isEmpty()
                ? getString(R.string.local_bridge_profile_unnamed) : profile.name.trim();
        localBridgeProfileEditorTitle.setText(getString(R.string.local_bridge_profile_editing, title));
    }

    private void saveCurrentBridgeProfile() {
        LocalBridgeSettings.Profile profile = selectedBridgeProfile();
        if (profile == null || localBridgeHost == null) return;
        profile.host = localBridgeHost.getText().toString().trim();
        profile.name = localBridgeName.getText().toString().trim();
        profile.sensitivity = localBridgeSensitivity.getText().toString().trim();
        profile.mouseMode = localBridgeMouseMode.getSelectedItemPosition();
        profile.tls = localBridgeTls.isChecked();
        profile.fingerprint = localBridgeFingerprint.getText().toString().trim();
        LocalBridgeSettings.saveProfiles(this, bridgeProfiles);
        LocalBridgeSettings.setSelectedProfile(this, selectedBridgeProfileId);
    }

    private void renderBridgeProfiles() {
        if (localBridgeProfiles == null) return;
        localBridgeProfiles.removeAllViews();
        for (LocalBridgeSettings.Profile profile : bridgeProfiles) {
            View row = getLayoutInflater().inflate(R.layout.item_bridge_profile,
                    localBridgeProfiles, false);
            row.setActivated(profile.id.equals(selectedBridgeProfileId));
            TextView title = row.findViewById(R.id.profile_title);
            TextView subtitle = row.findViewById(R.id.profile_subtitle);
            String name = profile.name.trim().isEmpty()
                    ? getString(R.string.local_bridge_profile_unnamed) : profile.name.trim();
            String host = profile.host.trim().isEmpty()
                    ? getString(R.string.local_bridge_profile_no_host) : profile.host.trim();
            title.setText(name);
            subtitle.setText(profile.tls ? host + " · "
                    + getString(R.string.local_bridge_profile_tls) : host);
            row.setOnClickListener(view -> selectBridgeProfile(profile.id));
            Button delete = row.findViewById(R.id.profile_delete);
            delete.setEnabled(bridgeProfiles.size() > 1);
            delete.setOnClickListener(view -> confirmDeleteBridgeProfile(profile));
            localBridgeProfiles.addView(row);
        }
    }

    private void selectBridgeProfile(String id) {
        if (id.equals(selectedBridgeProfileId)) return;
        saveCurrentBridgeProfile();
        selectedBridgeProfileId = id;
        LocalBridgeSettings.setSelectedProfile(this, id);
        loadSelectedBridgeProfile();
        renderBridgeProfiles();
    }

    private void addBridgeProfile() {
        saveCurrentBridgeProfile();
        LocalBridgeSettings.Profile profile = new LocalBridgeSettings.Profile();
        bridgeProfiles.add(profile);
        selectedBridgeProfileId = profile.id;
        LocalBridgeSettings.saveProfiles(this, bridgeProfiles);
        LocalBridgeSettings.setSelectedProfile(this, selectedBridgeProfileId);
        loadSelectedBridgeProfile();
        renderBridgeProfiles();
        localBridgeHost.requestFocus();
    }

    private void confirmDeleteBridgeProfile(LocalBridgeSettings.Profile profile) {
        if (bridgeProfiles.size() <= 1) {
            Toast.makeText(this, R.string.local_bridge_profile_keep_one,
                    Toast.LENGTH_SHORT).show();
            return;
        }
        String name = profile.name.trim().isEmpty()
                ? getString(R.string.local_bridge_profile_unnamed) : profile.name.trim();
        new AlertDialog.Builder(this)
                .setMessage(getString(R.string.local_bridge_profile_delete_confirm, name))
                .setPositiveButton(android.R.string.ok, (dialog, which) -> {
                    bridgeProfiles.remove(profile);
                    if (profile.id.equals(selectedBridgeProfileId))
                        selectedBridgeProfileId = bridgeProfiles.get(0).id;
                    LocalBridgeSettings.saveProfiles(this, bridgeProfiles);
                    LocalBridgeSettings.setSelectedProfile(this, selectedBridgeProfileId);
                    loadSelectedBridgeProfile();
                    renderBridgeProfiles();
                })
                .setNegativeButton(android.R.string.cancel, null)
                .show();
    }

    private void openBluetoothDiagnostic() {
        startActivity(new Intent(this, BluetoothDiagnosticActivity.class));
    }

    private void showFilesPage() {
        showPageInternal(PAGE_FILES);
        refreshTransferPage();
    }

    private void showPage(boolean settings) {
        showPageInternal(settings ? PAGE_SETTINGS : PAGE_HOME);
    }

    private void showSettingsSection(int page) {
        if (page < PAGE_SETTINGS || page > PAGE_TOOLS_SETTINGS) return;
        showPageInternal(page);
    }

    private void showPageInternal(int page) {
        if (homePage == null || settingsPage == null || bridgeSettingsPage == null
                || mediaSettingsPage == null || toolsSettingsPage == null || filesPage == null) return;
        if (visiblePage == PAGE_BRIDGE_SETTINGS && page != PAGE_BRIDGE_SETTINGS
                && localBridgeHost != null) {
            saveCurrentBridgeProfile();
            renderBridgeProfiles();
        }
        homePage.setVisibility(page == PAGE_HOME ? View.VISIBLE : View.GONE);
        settingsPage.setVisibility(page == PAGE_SETTINGS ? View.VISIBLE : View.GONE);
        bridgeSettingsPage.setVisibility(page == PAGE_BRIDGE_SETTINGS ? View.VISIBLE : View.GONE);
        mediaSettingsPage.setVisibility(page == PAGE_MEDIA_SETTINGS ? View.VISIBLE : View.GONE);
        toolsSettingsPage.setVisibility(page == PAGE_TOOLS_SETTINGS ? View.VISIBLE : View.GONE);
        filesPage.setVisibility(page == PAGE_FILES ? View.VISIBLE : View.GONE);
        if (navHome != null) navHome.setSelected(page == PAGE_HOME);
        if (navFiles != null) navFiles.setSelected(page == PAGE_FILES);
        if (navSettings != null) navSettings.setSelected(page >= PAGE_SETTINGS
                && page <= PAGE_TOOLS_SETTINGS);
        visiblePage = page;
    }

    private void initializeTransferPage() {
        if (transferAutoPublic == null) return;
        if (TransferSettings.autoPublic(this)
                && !TransferSettings.hasTreePermission(this))
            TransferSettings.setAutoPublic(this, false);
        if (!TransferSettings.treeUri(this).isEmpty()
                && !TransferSettings.hasTreePermission(this))
            TransferSettings.setTreeUri(this, "");
        transferAutoPublic.setChecked(TransferSettings.autoPublic(this));
        transferAutoPublic.setOnCheckedChangeListener((button, checked) -> {
            if (checked && TransferSettings.treeUri(this).isEmpty()) {
                enablePublicAfterFolder = true;
                button.setChecked(false);
                showTransferStatus(R.string.transfer_choose_folder_first);
                chooseTransferFolder();
                return;
            }
            TransferSettings.setAutoPublic(this, checked);
            updateTransferDestination();
        });
        findViewById(R.id.transfer_choose_folder).setOnClickListener(view -> chooseTransferFolder());
        findViewById(R.id.transfer_refresh).setOnClickListener(view -> refreshTransferPage());
        updateTransferDestination();
        refreshTransferPage();
    }

    private void refreshTransferPage() {
        if (transferBusy || transferRows == null) return;
        transferRows.removeAllViews();
        try {
            List<TransferStore.Entry> entries = TransferProvider.store(this).list(null);
            if (entries.isEmpty())
                getLayoutInflater().inflate(R.layout.transfer_empty, transferRows, true);
            for (TransferStore.Entry entry : entries) {
                View row = getLayoutInflater().inflate(R.layout.item_transfer, transferRows, false);
                transferRows.addView(row);
                TextView label = row.findViewById(R.id.transfer_label);
                int labelId = "in".equals(entry.direction)
                        ? R.string.transfer_incoming : R.string.transfer_outgoing;
                String labelText = getString(labelId, entry.name, entry.size);
                if ("published".equals(entry.publicState))
                    labelText += " · " + getString(R.string.transfer_public_saved);
                else if ("publishing".equals(entry.publicState))
                    labelText += " · " + getString(R.string.transfer_public_saving);
                else if ("failed".equals(entry.publicState))
                    labelText += " · " + getString(R.string.transfer_public_failed);
                label.setText(labelText);
                if ("in".equals(entry.direction)) {
                    Button save = row.findViewById(R.id.transfer_save);
                    save.setVisibility("published".equals(entry.publicState)
                            || "publishing".equals(entry.publicState) ? View.GONE : View.VISIBLE);
                    save.setOnClickListener(view -> {
                        if (transferBusy) return;
                        transferSavingId = entry.id;
                        Intent picker = new Intent(Intent.ACTION_CREATE_DOCUMENT);
                        picker.addCategory(Intent.CATEGORY_OPENABLE);
                        picker.setType("application/octet-stream");
                        picker.putExtra(Intent.EXTRA_TITLE, entry.name);
                        startActivityForResult(picker, REQUEST_TRANSFER_SAVE);
                    });
                }
                row.findViewById(R.id.transfer_delete).setOnClickListener(view -> {
                    if (transferBusy) return;
                    new AlertDialog.Builder(this)
                            .setMessage(R.string.transfer_delete_confirm)
                            .setPositiveButton(android.R.string.ok, (dialog, which) -> {
                                try {
                                    TransferProvider.store(this).delete(entry.id, entry.direction);
                                    refreshTransferPage();
                                } catch (IOException exception) {
                                    showTransferStatus(R.string.transfer_failed);
                                }
                            })
                            .setNegativeButton(android.R.string.cancel, null)
                            .show();
                });
            }
        } catch (IOException exception) {
            showTransferStatus(R.string.transfer_failed);
        }
    }

    private void chooseTransferFolder() {
        if (transferBusy) return;
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        picker.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION
                | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(picker, REQUEST_TRANSFER_FOLDER);
    }

    private void updateTransferDestination() {
        if (transferDestination == null) return;
        String tree = TransferSettings.treeUri(this);
        if (!TransferSettings.autoPublic(this)) {
            transferDestination.setText(R.string.transfer_destination_private);
        } else if (tree.isEmpty()) {
            transferDestination.setText(R.string.transfer_destination_media_only);
        } else {
            transferDestination.setText(R.string.transfer_destination_folder);
        }
    }

    private void showTransferStatus(int message) {
        if (transferStatus == null) return;
        transferStatus.setVisibility(View.VISIBLE);
        transferStatus.setText(message);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQUEST_TRANSFER_FOLDER) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                Uri uri = data.getData();
                try {
                    int flags = Intent.FLAG_GRANT_READ_URI_PERMISSION
                            | Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
                    getContentResolver().takePersistableUriPermission(uri, flags);
                    TransferSettings.setTreeUri(this, uri.toString());
                    if (enablePublicAfterFolder) {
                        enablePublicAfterFolder = false;
                        TransferSettings.setAutoPublic(this, true);
                        transferAutoPublic.setChecked(true);
                    }
                    updateTransferDestination();
                } catch (SecurityException exception) {
                    enablePublicAfterFolder = false;
                    showTransferStatus(R.string.transfer_folder_failed);
                }
            } else {
                enablePublicAfterFolder = false;
            }
            return;
        }
        if (requestCode != REQUEST_TRANSFER_SAVE || resultCode != RESULT_OK
                || data == null || data.getData() == null || transferSavingId == null) return;
        String id = transferSavingId;
        transferSavingId = null;
        transferBusy = true;
        showTransferStatus(R.string.transfer_saving);
        transferWorker.execute(() -> {
            boolean success = false;
            try {
                try (InputStream input = new FileInputStream(
                        TransferProvider.store(this).file(id, "in"));
                     OutputStream output = getContentResolver().openOutputStream(data.getData(), "w")) {
                    if (output == null) throw new IOException();
                    TransferWire.copy(input, output,
                            TransferProvider.store(this).get(id).size, null);
                    output.flush();
                }
                success = true;
            } catch (IOException | RuntimeException ignored) {
                // The private copy remains available when saving fails.
            }
            boolean saved = success;
            runOnUiThread(() -> {
                transferBusy = false;
                if (!isDestroyed()) {
                    showTransferStatus(saved ? R.string.transfer_saved : R.string.transfer_failed);
                    refreshTransferPage();
                }
            });
        });
    }

    private void updateMediaAccessStatus() {
        if (mediaAccessStatus != null) {
            mediaAccessStatus.setText(notificationListenerEnabled()
                    ? R.string.status_access_enabled : R.string.status_access_required);
        }
    }

    private void toggleAdvancedBridgeSettings() {
        if (localBridgeAdvancedContent == null || localBridgeAdvancedToggle == null) return;
        boolean expanded = localBridgeAdvancedContent.getVisibility() != View.VISIBLE;
        localBridgeAdvancedContent.setVisibility(expanded ? View.VISIBLE : View.GONE);
        localBridgeAdvancedToggle.setText(expanded ? R.string.local_bridge_advanced_open
                : R.string.local_bridge_advanced_closed);
    }

    @Override
    public void onBackPressed() {
        if (visiblePage == PAGE_BRIDGE_SETTINGS || visiblePage == PAGE_MEDIA_SETTINGS
                || visiblePage == PAGE_TOOLS_SETTINGS) {
            showPage(true);
        } else if (visiblePage == PAGE_SETTINGS) {
            showPage(false);
        } else if (visiblePage == PAGE_FILES) {
            showPage(false);
        } else {
            super.onBackPressed();
        }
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
