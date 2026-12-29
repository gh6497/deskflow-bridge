# Deskflow Bridge user guide

[简体中文](USER_GUIDE.zh-CN.md) · [Project home](../README.md) · [Download the desktop app](https://github.com/gh6497/deskflow-bridge/releases)

**Put your phone beside your computer and use one keyboard and mouse for both.** Move the pointer across the edge of your computer screen to click, scroll and type on Android; move it back to continue working on the computer.

This guide is for people installing and using the desktop app. No compilation is needed. You still look at the phone's own display: this project does not mirror its picture or turn it into an extended monitor for computer windows.

> Screenshots show the actual Linux GUI, or Windows GUI where specified, with demo devices and files. `TEST123`, addresses, installation paths and resolutions are examples; use your own values. Appearance and options depend on the platform and package version. Screenshots are not evidence of phone compatibility.

## Contents

- [1. What you can do](#features)
- [2. Download, install and prepare](#install)
- [3. Choose a connection type](#connection)
- [4. Find your way around](#interface)
- [5. First connection: USB cable + ADB + UHID](#first-connection)
- [6. Without USB debugging: USB (AOA HID)](#aoa)
- [7. Everyday use and pointer adjustments](#daily)
- [8. Enable optional features](#extras)
- [9. Connect multiple phones](#multiple)
- [10. Bluetooth connections](#bluetooth)
- [11. Troubleshooting](#troubleshooting)
- [Further reading](#more)

<a id="features"></a>

## 1. What you can do

- **Share keyboard and mouse**: clicks, dragging, scrolling and typing go to the phone while the pointer is on its screen.
- **Navigate Android**: assign the middle button to Home, the right button to Back, and side buttons to swipe up or down.
- **Switch between devices**: save separate settings for phones and tablets, then move between them using your screen layout.
- **Copy and paste text**: enable sharing to copy on the computer and paste on the phone, or synchronize text in the other direction.
- **Listen through your computer**: Linux/macOS/Windows can forward phone audio.
- **Transfer pictures and files both ways**: use the optional phone companion app to receive phone shares on the computer or send computer files to the phone.
- **Reduce repeated setup**: keep the app in the tray and reconnect remembered AOA or wired ADB + UHID phones when plugged in.

Start with keyboard and mouse control. Clipboard, audio and file sharing require ADB as well; file sharing also requires the companion app. Each is explained below.

<a id="install"></a>

## 2. Download, install and prepare

### Install two applications on the computer

1. Install [Deskflow](https://github.com/deskflow/deskflow/releases), which captures the computer's keyboard and mouse and handles screen switching.
2. Open this project's [Releases](https://github.com/gh6497/deskflow-bridge/releases), expand **Assets**, and download a desktop package whose name begins with **`deskflow-bridge-gui-`**.

Desktop packages contain the bridge, GUI runtime and ADB, but **do not include Deskflow**. You normally do not need to install scrcpy separately. GitHub's automatically generated `Source code` archives are not installers.

If you build the Windows GUI from source, you can double-click `deskflow-bridge-gui.exe` in the build output. The build puts the Qt runtime beside the executable. Follow the [development guide](DEVELOPMENT.md#build-profiles).

### Pick a package for your computer

| Computer | File to choose | How to start |
| --- | --- | --- |
| Windows x64 | `…-windows-x86_64-setup.exe` | Run the installer, then open Deskflow Bridge from the Start menu |
| Windows portable | `…-windows-x86_64.zip` (with `gui` in the name) | Extract everything and run `bin/deskflow-bridge-gui.exe`; run `Uninstall.exe` in the same folder to remove it |
| Ubuntu / Debian / Linux Mint x86_64 | `…-linux-amd64.deb` | Install with the system package installer, then open from the application menu |
| Other Linux x86_64 desktops | `…-linux-x86_64.AppImage` | Allow execution in file properties and double-click; the system needs FUSE |
| Apple Silicon Mac | `…-macos-arm64.dmg` | Open and drag the app into Applications |
| Intel Mac | `…-macos-x86_64.dmg` | Open and drag the app into Applications |

The Windows installer and macOS image are currently unsigned/not notarized, so the system may show a first-launch prompt. Check that the download came from the project release page above. On macOS, use “System Settings → Privacy & Security → Open Anyway” if needed. See the [README package instructions](../README.md#publishing-prebuilt-packages) for Linux installation commands and running an AppImage without FUSE.

### Phone and system permissions

- An Android phone or tablet and a USB cable that supports **data transfer**; charging-only cables will not work.
- Keep the phone unlocked during initial setup so you can approve requests and see the pointer.
- For ADB + UHID, enable USB debugging and authorize the computer. Root is not required.
- On macOS, give **Deskflow** Accessibility permission. Allow Input Monitoring or USB accessory access if requested. Also allow **Deskflow Bridge** under **System Settings → Privacy & Security → Local Network**. Without local network permission, the bridge can reach the phone but cannot connect to a Deskflow server on the LAN or a direct Ethernet link.
- Linux Wayland desktops may ask you to approve keyboard/mouse sharing. USB access on Linux also needs the appropriate device permissions.

Use just one phone for your first setup.

<a id="connection"></a>

## 3. Choose a connection type

“AOA” and “UHID” are the mode names used in the interface. Choose mainly by how you want to connect and whether you want to enable debugging.

| What you want | Choose | Prepare |
| --- | --- | --- |
| A USB cable with debugging enabled, especially on Windows | **ADB + UHID (USB / wireless)** | Enable and authorize USB debugging; keep normal ADB drivers on Windows |
| Keyboard and mouse without USB debugging | **USB (AOA HID)** | USB access; Windows also needs a driver compatible with libusb |
| Control over Wi-Fi | **ADB + UHID (USB / wireless)** | A phone with wireless debugging, paired and connected |
| Bluetooth control without depending on ADB | **Bluetooth Low Energy** | Compatible Linux Bluetooth hardware/software, or a Windows package with experimental BLE |

**For your first connection, start with USB + ADB + UHID below**, particularly on Windows, where it avoids replacing USB drivers for AOA. If you do not want debugging, go to the [AOA instructions](#aoa).

Wireless ADB and Bluetooth are different connection types. macOS currently has no BLE mode. If an option is missing, check the features included in your release.

<a id="interface"></a>

## 4. Find your way around

![Device settings: device list on the left, connection and ADB settings on the right, connection actions and logs below](screenshots/device-en.png)

- **Connection summary below the menu bar** shows how many devices are connected and whether Deskflow uses an external or local server.
- **Device list on the left**: select the phone to view, configure or connect. Buttons below add devices, connect all or disconnect all.
- **Device settings** shows the connection type chosen in **Add device** and lets you edit the target, dimensions and input features. **Scroll down inside the right-hand panel** to reach the screen settings, mouse buttons and companion app.
- **Settings → Shared services…** opens a separate window for Deskflow, program paths and Bluetooth. You can keep using the main window while it is open. Closing the settings window keeps connections and services running. The **Bluetooth service** section appears in builds that support BLE.
- The **Connect**, **Disconnect**, **Copy phone screenshot** and **Manual clipboard** buttons at the bottom right apply to the selected device. **Files & sharing** opens the file transfer window.
- **Runtime logs below**: read connection errors and filter by device.
- Use **Settings → Interface language** to switch between English and Chinese. Find the version under **Help → About**. Appearance follows the system theme.

<a id="first-connection"></a>

## 5. First connection: USB cable + ADB + UHID

### Step 1: Make the phone available to the computer

1. Enable “Developer options” and “USB debugging” in the phone's settings. The location varies by brand; commonly, tap the build number repeatedly under “About phone”, then find Developer options in Settings.
2. Connect a data cable, unlock the phone, and approve this computer in the “Allow USB debugging” prompt.

For “Unauthorized”, check the phone's approval prompt, then refresh. If Windows never finds the device, check the manufacturer's ADB driver. This mode does not require replacing it with WinUSB.

### Step 2: Place the phone in Deskflow

In Deskflow, add a screen named `android` or choose your own name. Place it next to the computer screen and apply the layout. For example, place it on the right to reach the phone by crossing the computer's right edge.

### Step 3: Set up the server connection

Start the server in Deskflow. In Deskflow Bridge, open **Settings → Shared services…** and enter the server address and port. For a local server, the defaults are `127.0.0.1` and `24800`.

If your server uses TLS, enable TLS and enter its server fingerprint. If it also requires client authentication, generate a client certificate and trust that client fingerprint in Deskflow. See the [TLS notes](DEVELOPMENT.md#security-and-tls).

![Shared services window showing the address, automatic startup option, program paths and Bluetooth service settings](screenshots/server-en.png)

**Optional automatic startup.** In Deskflow, use **Export server configuration** after arranging the screens. In the bridge, check **Start local Deskflow automatically**, select the exported **Deskflow configuration file**, and enter the computer screen name used in that file. Under **Program paths**, select `deskflow-core` or `deskflow-server` if the program was not found automatically. Stop any Deskflow server already listening on the same port. The bridge starts its server on Connect, using the exported file as-is. After changing the layout, export it again and restart the connection after all devices disconnect.

### Step 4: Add and connect the device

![Add device window showing the display and screen names suggested for a USB ADB device](screenshots/add-device-en.png)

1. Click **Add device** and choose **ADB + UHID** and **USB ADB**.
2. Click **Refresh devices** and select the phone marked **Online**. If the list contains a single device and it is online, the window fills its **USB ADB serial** automatically.
3. The ADB model fills **Display name** and suggests a **Phone screen name**. For example, `Pixel Test` becomes `Pixel_Test` for Deskflow. If the suggested screen name is already in use by a saved profile, the suggestion adds a numeric suffix. You can edit both names or choose an existing screen name to reuse its layout. Use the exact same screen name in Deskflow.
4. Click **Read screen size** or enter the phone's width and height for its current orientation. Click **Connect** in the same window.
5. Wait for the window to close and the device to appear in the list. If Deskflow reports an error, correct it and retry in the window, or click **Cancel** to discard the new device.

### Step 5: Try it

1. For a right-side layout, move the mouse to the computer's right edge and keep moving right. You should see a movable pointer on the phone.
2. Click a text field on the phone and type a few characters with the computer keyboard. Try scrolling, dragging and Back.
3. If your keyboard has a numeric keypad, turn on Num Lock on the computer and type `246.8` in the same field. The app receives these digits like the number row above the letters. Turn Num Lock off and press keypad `4` or `6` to move the text cursor left or right.
4. Move out of the phone screen toward the computer to return. With the phone on the right, leave through the phone screen's left edge.

After the app says Connected, also check that the phone actually responds. If there is no pointer, see [Troubleshooting](#troubleshooting).

<a id="aoa"></a>

## 6. Without USB debugging: USB (AOA HID)

This mode can provide keyboard and mouse control with a data cable, without ADB or the phone companion app.

![USB AOA configuration with a USB serial and ADB enhancements disabled](screenshots/aoa-en.png)

1. Set the phone's position in Deskflow and configure **Settings → Shared services…** as above.
2. Click **Add device** and choose **USB (AOA HID)**.
3. Plug in the phone, click **Refresh devices** and select the matching USB device. The list shows the USB product name alongside the serial when the phone supplies a readable name. If the phone is not found, check the cable and USB permissions. You can also enter its USB serial manually.
4. Enter the phone's width and height for its current orientation, then click **Connect** in the same window. The device appears in the list after Deskflow connects.

The USB product name fills **Display name** and suggests a **Phone screen name**, even with USB debugging off. For example, `Pixel Test` becomes `Pixel_Test` for Deskflow. If the suggested screen name is already in use, the suggestion adds a numeric suffix. You can edit both names. Use the exact same screen name in Deskflow.

If the USB product name is unavailable, the list shows the serial alone. An online ADB device with that serial can still provide name suggestions.

Linux needs USB access permissions; see [Linux USB permissions](../README.md#rootless-usb-access-on-linux-udev-rule). Allow accessory access if macOS requests it. Windows AOA needs a libusb-compatible driver, which may conflict with existing ADB/file-transfer drivers. Read [Windows USB guidance](WINDOWS_USB.md) before changing drivers, or use ADB + UHID instead.

<a id="daily"></a>

## 7. Everyday use and pointer adjustments

### Click, go back and scroll

- Left-click to select; hold the left button while moving to drag.
- Use the wheel to scroll; the exact behavior depends on the phone app. On Android 17, ADB + UHID and BLE send wheel events through a separate relative mouse channel while the absolute pointer keeps its position (after upgrading on Linux, stop the old Bluetooth service and reconnect the phone so it discovers the updated HID layout). USB AOA does not use this dedicated wheel path yet, so its Android 17 scrolling compatibility still requires validation.
- Fresh GUI profiles assign the middle button to Android Home and the right button to Android Back. Back is sent as the standard HID mouse side button so Android 17 can handle it directly. Select normal button behavior under **Input and features** if preferred. Existing profiles retain their saved choices.
- Side button 1 defaults to swipe up, and side button 2 to swipe down. **Side swipe distance** defaults to `17%`. Change the direction or restore normal side buttons as needed.
- Navigation mappings do not require the companion app or ADB. Home/Back depend on your phone system supporting the corresponding shortcuts.

### Pointer too slow or too fast

![Screen and display settings with phone dimensions of 1080 × 2340](screenshots/input-en.png)

Disconnect the selected device before adjusting settings. Change one thing at a time:

- **Movement multiplier**: increasing it moves the phone pointer farther for the same computer mouse movement.
- **Bridge resolution multiplier**: increasing it makes the phone's virtual Deskflow screen smaller, also changing the movement needed to cross it. It **does not reduce the phone's actual display quality**.
- Prefer **Absolute (recommended)**. ADB + UHID and the phone-native companion UHID path compensate relative reports using Android's pointer speed and cursor scale, plus edge anchoring. The model is open-loop and some phones or ROMs may still drift. USB AOA relative mode keeps the compatibility behavior without device-specific parameter calibration.
- If the on-screen pointer interferes with finger swipes, disconnect the USB AOA or ADB + UHID session, choose **Absolute (mouse, experimental)** under **Device settings → Input and features → Mouse mode**, and reconnect. On compatible Android builds this keeps absolute positioning and uses ordinary mouse events. If the pointer is inaccurate on your phone, switch back to the recommended mode.
- If a chat field gains focus but does not open the on-screen keyboard when clicked, try **Absolute (touch clicks, experimental)** in the same menu. The left button taps or drags like a finger. Android may hide the pointer during the touch. When you release the left button, the bridge refreshes the pointer at its current position. Pointer movement and the wheel still use mouse events. With ADB + UHID, both experimental modes remove the virtual mouse when you move back to the computer.
- **Android pointer profile** controls the Android-version-dependent pointer features as one setting. **Automatic (by Android API)** queries the API through the configured ADB target before HID registration, uses **Legacy pointer (API 1–29)** with separate X/Y scaling and pen-style hover, and uses **Standard pointer (API 30+)** with common-axis scaling and mouse-style hover. Without ADB, automatic mode uses the standard profile. Select a fixed profile when a phone or ROM needs a different behavior.
- When you move back onto an ADB + UHID phone in either experimental mode, the bridge can combine rapid consecutive movements while Android recreates the virtual mouse. It keeps the latest position and preserves the order of clicks and scrolling.
- With USB AOA, both modes keep the keyboard, mouse and any virtual touchscreen connected for the whole session. This avoids the keyboard changes that can make apps such as WeChat reload when you cross the screen edge. Moving back to the computer releases held keys, buttons and touches and ends hover. On some phones the mouse pointer may stay visible until Android hides it.
- Use touch clicks in the phone's normal upright orientation when using AOA alone. With ADB enabled and an explicit online ADB target, the bridge can track the phone's rotation for touch clicks.

If the pointer reaches an edge too early, cannot reach part of the screen, or clicks land away from it on an older Android phone, disconnect that device and choose **Legacy pointer (API 1–29)** under **Device settings → Input and features → Android pointer profile**, then reconnect. The profile applies to that device's USB and Bluetooth connections and uses pen-style hover.

After rotating the phone without rotation tracking enabled, disconnect, read the dimensions again or swap width/height, then reconnect.

### Disconnect, hide and quit

- If applying a new screen layout restarts an external Deskflow server, active USB AOA and ADB + UHID sessions keep the phone connected and retry Deskflow automatically. Keep the same screen name in the new layout. Click **Disconnect** to cancel the retry. If the server stays unavailable, start it and click **Connect** again.
- **Disconnect** ends control of the selected device; **Disconnect all** ends all device sessions.
- **Closing the window** hides it when a system tray is available and keeps connections active. Click the tray icon or **Show window** to restore it.
- **Quit** from the tray menu to exit. Without a system tray, closing the window disconnects and exits.
- Complete the first connection in **Add device**. After Deskflow connects, the app saves the profile and adds it to the list. If the connection fails, you can edit the settings and retry in that window. Selecting a different saved device leaves the other connections active.

### Connect automatically when you plug in a USB cable

Select the phone's **ADB + UHID** or **USB (AOA HID)** profile. For UHID, authorize USB debugging, choose **USB ADB**, and enter its USB ADB serial if this is its first wired connection. After a successful USB ADB connection, the serial is read-only. The wireless address remains editable when disconnected. AOA does not need USB debugging.

Enable **Automatically connect this device when USB is inserted** (off by default) and connect once by hand until the status reads **Connected**. Leave the app running, optionally hidden in the tray. Next time you plug in that phone, it reconnects automatically. If UHID is waiting for authorization, approve the prompt on the phone.

After a manual disconnect or failed connection, click **Connect** to retry immediately or unplug and reinsert the cable. Quitting the app stops detection; wireless ADB is not monitored by this option.

### Recover the Windows CLI after USB removal or sleep

This section applies to the command-line `--transport uhid` path. The CLI owns one ADB/scrcpy control channel for the UHID session. If Windows removes the USB device, the channel closes and the bridge ends the input session so Deskflow returns the pointer to the computer. A short sleep may leave the process working. A long sleep can leave the ADB channel unusable, which requires starting the full command again. The CLI has no device-wait or automatic UHID rebuild mode.

The GUI's USB auto-connect setting supervises GUI sessions. It does not supervise a separately started CLI process. ADB server recovery or a new reverse forward also cannot revive the old UHID session.

For unattended CLI use, keep every option in one launcher. The launcher below waits for the fixed ADB target, starts the bridge with the same dimensions and mouse mode each time, and waits for the target again after the bridge exits. Put the launcher beside `deskflow-bridge.exe`, `adb.exe` and the matching `scrcpy-server` file, then replace only the ADB serial and any server/TLS options that belong to your working command.

```bat
@echo off
setlocal
set "ROOT=%~dp0"
set "ADB=%ROOT%adb.exe"
set "ADB_SERIAL=REPLACE_WITH_USB_ADB_SERIAL"

:wait_for_phone
"%ADB%" -s "%ADB_SERIAL%" wait-for-usb-device >nul 2>&1
if errorlevel 1 (
    timeout /t 5 /nobreak >nul
    goto wait_for_phone
)

"%ROOT%deskflow-bridge.exe" ^
  --transport uhid ^
  --adb-serial "%ADB_SERIAL%" ^
  --scrcpy-server "%ROOT%scrcpy-server" ^
  --scrcpy-version 5.0.1 ^
  --host 127.0.0.1 --port 24800 --name android ^
  --width 1080 --height 1920 --mouse-mode absolute ^
  >> "%ROOT%bridge-cli.log" 2>&1

timeout /t 5 /nobreak >nul
goto wait_for_phone
```

Keep the same `--tls`, fingerprint, button and other options you use when starting the CLI by hand. Stop the scheduled task when you want to stop the launcher. The loop is intentionally attached to the task, so the task can own one long-running instance.

Create one task in **Task Scheduler** with these settings:

1. On **General**, select the logged-in user, choose **Run only when user is logged on**, and keep **Run with least privileges**. The ADB authorization belongs to this user.
2. On **Actions**, run `C:\Windows\System32\cmd.exe` with arguments `/c ""%LOCALAPPDATA%\DeskflowBridge\bridge-launcher.cmd""`. Set **Start in** to the directory containing the launcher. Adjust that example path to the directory you use.
3. Add an **At log on** trigger with a short delay, such as 20 seconds.
4. Add an **On an event** trigger for **System → Kernel-Power → Event ID 507**, with a delay such as 10 seconds. This is the resume event observed in the report.
5. Add an **On an event** trigger for **Microsoft-Windows-Kernel-PnP/Device Management → Kernel-PnP → Event ID 1010**, with a delay such as 3 seconds. Filter the custom event query by the phone's `DeviceInstanceId`. This channel records surprise removal on Windows 11. It is separate from **Kernel-PnP/Configuration**.
6. In **Settings**, set **If the task is already running** to **Do not start a new instance** and allow the task to be run on demand.

The launcher loop handles a later USB insertion because it waits for the selected ADB target. Event 1010 records removal and Windows does not provide a matching arrival event in the default logs. The event triggers help when the task or bridge has already ended. If an old process remains alive with a stale channel, end that task instance before running it again.

Do not set a three-minute execution limit for this foreground launcher. The bridge is expected to run for as long as the task is active. A short limit would terminate a healthy session.

The event details in this issue come from one Windows 11 setup. Event availability and provider details can vary by Windows build and device driver. Check **Event Viewer** before adding a trigger, and keep the device-instance filter specific so removal of unrelated USB devices does not restart the bridge.

<a id="extras"></a>

## 8. Enable optional features

Disconnect the device you want to change, update **Device settings → ADB enhancements**, then reconnect. With AOA/BLE, enable ADB enhancements and select an authorized ADB target for **that same phone**. UHID already requires ADB. Bluetooth does not replace this ADB connection.

### Share the text clipboard

Enable **Share text clipboard**, connect, copy text on the computer, move to the phone and paste into a text field. Copying on the phone can synchronize text back to the computer. No companion app is needed.

This shares text; use **Files & sharing** below for pictures and files. Copying on a phone in the background may also update the shared clipboard.

### Transfer clipboard text manually

Select the phone on the left, then open **Manual clipboard** at the bottom of the window.

- **Copy from phone to computer** copies the latest text from the phone to the system clipboard of the computer running the GUI.
- **Send from computer to phone** copies the current text from this computer to the phone's clipboard. Paste it on the phone where you need it.

Each action transfers text once. Both work with **Share text clipboard** turned off and while Deskflow is disconnected. The selected phone must already be online and authorized in ADB. For AOA/BLE, enable **ADB enhancements**. For BLE, enter that phone's wireless ADB address.

Plain text up to 262,130 UTF-8 bytes is supported. The computer's clipboard is replaced only after a successful read. If the phone clipboard cannot be read, unlock the phone, copy some text and try again.

### Copy a phone screenshot

Select a phone on the left and click **Copy phone screenshot**. With the window hidden, choose **Copy phone screenshot → device name** in the tray. When the copy completes, press **Ctrl+V** (macOS: **⌘V**) in an app that accepts images. The screenshot goes to the clipboard of the computer running the GUI, even if the Deskflow server runs elsewhere.

The phone must already be online in ADB and have authorized the computer. For AOA/BLE, enable **ADB enhancements**; BLE requires that phone’s explicit wireless ADB address. No companion app, text sharing or active Deskflow session is needed. An offline phone, failed capture or timeout leaves the clipboard unchanged. Android may blank protected content.

### Forward phone audio

On Linux/macOS/Windows, enable **Forward audio** under **ADB enhancements** to play phone audio through the computer. This option is saved per device and is off by default. Android 11 or later and authorized ADB are required. Keep Android 11 unlocked when starting capture. Calls, protected content and apps that disallow capture may be silent.

**If the forwarded sound is too quiet:** disconnect the device, keep **Forward audio** checked, and set **Forwarded audio gain** just below it. Try `3 dB` or `6 dB` first, then reconnect and listen. The `0–12 dB` setting is saved per device; `0 dB` leaves playback unchanged. Boosting affects only sound played on the computer, does not change the phone's media volume, and cannot restore sound that was not captured. In Windows BLE mode, open **Settings → Shared services…** and click **Stop Bluetooth service** before reconnecting with a different gain.

On macOS, audio plays through the system default output (speakers or headphones), without microphone permission or an extra audio driver. If there is no sound, check the output device and volume in System Settings, then disconnect and reconnect after selecting an available output. An audio-output failure is logged and keyboard/mouse control remains available. Audio must be included in the build; older macOS packages may not show the switch.

Normal disconnection of an audio session tries to request playback pause. Unplugging or losing ADB can prevent that request; the companion below offers USB-disconnect pause.

### Follow screen rotation

Enable **Follow screen rotation** to update control dimensions as the phone rotates. UHID can do this on its own. AOA/BLE also need audio or clipboard enabled to keep an ADB session running.

### Wake the phone and unlock with a numeric PIN

UHID sends a wake action when the pointer enters the phone screen. You still need to unlock the phone normally. Optionally enable **Try automatic numeric PIN unlock on entry** and enter that phone's numeric PIN. After confirming the phone is locked through ADB, the app tries to open the PIN prompt and then sends the PIN followed by Enter.

By default the app presses Space to open the PIN prompt. If the phone's lock screen does not respond to Space, uncheck **Use Space instead of swiping** and reconnect to use an upward swipe. Swiping requires absolute mouse mode. This setting is saved per device.

This is optional. Enabling it stores the PIN in local computer settings, not runtime logs. Leave it off and unlock manually if you do not want the PIN stored on the computer.

On the OPPO R17 with Android 10, the PIN prompt stays blank when you type on a physical keyboard. Use the number row above the letters to enter the full PIN, then press the main Enter key. If you are unsure what you typed, use the phone's on-screen number pad to unlock.

### Install the optional phone companion

Keyboard/mouse, text clipboard and audio forwarding do not themselves need the companion. **File sharing, phone-side connection status and pausing media on USB disconnect** use it.

1. Confirm that the same phone is online and authorized in ADB. Scroll down to **Companion app (optional)** in device settings (USB/UHID page).
2. Desktop releases normally include the APK. Click **Install / update APK**; installation is not automatic.
3. Click **Open phone setup** and open the companion on the phone. For media pause/autoplay, manually allow notification access as prompted. File sharing alone does not need it.
4. If the phone restricts auto-start, background activity or battery use, allow the companion to run in the background without battery restrictions. Open it once after installation or an update.

To get phone notifications, open the companion's **Settings → Media and notifications**, turn on **Notify when Deskflow connects or disconnects** (off by default) and allow Android notifications for the app. It does not need the notification access used for media controls. When the desktop GUI reports changes over authorized ADB, the phone alerts once on connection and once on disconnection. With the updated desktop and companion apps, the phone can alert on unplug for a confirmed wired session, even after ADB goes offline. Plugging or unplugging USB without a Deskflow session does not trigger an alert.

The companion can request that playing media pause when a USB data connection disconnects. Brief disconnections can trigger it too, and it is not limited to Deskflow USB sessions. Autoplay is a separate phone-side option, off by default, requiring a selected player. Whether media actions take effect depends on the player and system.

### Run the bridge on the phone

The companion can host the Deskflow client and local UHID devices on the phone. This is an experimental path for phones that can open `/dev/uhid` from the Shizuku UserService used by the current APK.

1. Keep Deskflow Server running on the computer and add the phone's screen name to its layout.
2. Install and open the current companion APK. Start Shizuku through Wireless debugging.
3. On the companion's **Settings** tab, open **Deskflow bridge**, then add or select a saved server configuration. Enter the computer's reachable IP address and the exact Deskflow screen name. Choose a pointer mode and pointer multiplier, then tap **Authorize Shizuku** or **Root service** and approve the selected permission. The phone reads its display size automatically and keeps multiple server configurations.
4. Open **Advanced options** only if you need TLS, clipboard sharing or automatic numeric PIN unlock. Enter the required fingerprint or PIN there, then return to **Overview** and tap **Connect phone bridge**. The phone connects directly to Deskflow over TCP and creates a local UHID keyboard and pointer. ADB is not used for this input path. If the server configuration is incomplete, the Overview action opens the bridge settings.
5. While the bridge is running, clipboard sharing can be changed immediately and screen rotation is synchronized automatically. Changes to the server address, screen name, pointer multiplier, pointer mode, TLS or fingerprint, automatic unlock or PIN, and the permission service take effect after reconnecting. Edit the settings, return to **Overview** and tap the bridge action again. The same action stops an active bridge and starts a stopped bridge.

Enable **Use Deskflow TLS** and enter the server's SHA-256 certificate fingerprint when the Deskflow server requires TLS. The Android path pins that fingerprint with the system `SSLSocket` implementation. Client certificates are not exposed in the phone UI yet. Android ROMs can reject shell access to `/dev/uhid`, and the foreground notification and battery policy must allow the companion to remain active.

Phone rotation following is always enabled in the local bridge. The bridge updates Deskflow screen dimensions and pointer coordinates while keeping its UHID devices active.

When **Share text clipboard** is enabled, plain text copied on the phone is sent to Deskflow, and text received from Deskflow is written to the phone's system clipboard. The option is enabled by default and can be changed while the bridge is running. The bridge suppresses its own clipboard write when it observes the resulting Android clipboard callback, so the same text is not sent back in a loop. Binary clipboard formats, images and files are not synchronized by this mode.

When automatic numeric PIN unlock is enabled, the companion checks the phone's lock state after Deskflow enters the phone. If Android reports that the phone is locked, it wakes the phone, opens the PIN prompt with Space, then sends the saved numeric PIN and Enter through the local UHID keyboard. The option is off by default. The PIN is stored in the app's private settings and is never sent through ADB or Deskflow.

### Transfer pictures and files

![Files & sharing: pending phone shares, receive actions and sending computer files to the phone](screenshots/files-en.png)

**Phone → computer**

1. Select content in the phone's gallery, file manager or another app. Use Android **Share → Share to computer**.
2. Confirm **Prepare share** on the phone.
3. Select that phone in the desktop app and open **Files & sharing → Refresh phone shares**.
4. Select files, click **Receive selected**, and choose a destination folder on the computer.

**Computer → phone**

1. Click **Send files to phone** in the same window and select files, or drag local files into the window and confirm.
2. Wait for completion. Open **Files & sharing** in the phone companion, refresh, then use **Save as** to choose where to save a received file.
3. To place files in the gallery or a chosen folder automatically, enable automatic saving in the phone companion and grant access to the relevant destination.

Transfers do not overwrite or open files automatically. The per-file limit is `1 GiB`, with up to `32` files / `2 GiB` in phone staging storage. Files are supported, not whole folders. Shared text becomes a text file rather than a clipboard update. For long transfers, keep the companion foregrounded and the phone awake until finished. To transfer to another phone, close the file window, select that device and reopen it.

### Use wireless ADB

If your phone supports wireless debugging (usually Android 11+), UHID can work over Wi-Fi:

1. Put the phone and computer on the same reachable network and enable **Developer options → Wireless debugging** on the phone.
2. For a new device, open **Add device**, choose **ADB + UHID** and **Wireless ADB**, then open **Wireless ADB setup**. For a saved device, open the helper in its settings. Choose pairing with a code on the phone.
3. Select the discovered pairing address or enter the IP and port shown in the phone's pairing dialog. Enter its six-digit pairing code and pair.
4. Use the connection address and port shown on the phone's main **Wireless debugging** page. In **Add device**, entering the address or returning from a successful **Wireless ADB setup** connection fills the name suggestions once ADB can read the phone's model. You can also use **Refresh devices** to select an online phone. If the phone is offline, use the setup helper to bring it online before reading its model, or enter the names yourself.
5. Read dimensions and click **Connect**. The profile keeps both targets and remembers your last selection. Disconnect before switching. Inserting a USB cable leaves an active wireless session in place.

**Pairing and connection ports can differ.** Addresses/ports may also change after switching networks or restarting wireless debugging. Update the target if needed. The companion's wireless ADB helper opens system settings; it cannot approve authorization for you.

<a id="multiple"></a>

## 9. Connect multiple phones

![Device settings for the second phone, showing its screen name android2](screenshots/multiple-devices-en.png)

1. Add a screen in Deskflow for each phone and arrange them. If you use automatic startup, export the updated configuration from Deskflow and select it under **Settings → Shared services…**.
2. For each phone, choose **Add device**, enter a matching screen name such as `android2` or `android3`, select the target and click **Connect** in that window. Other phones can stay connected.
3. To use AOA and ADB + UHID for the same phone, create a second profile using its existing screen name. Give the profiles distinct **Display names** if helpful.
4. Reconnect saved devices individually or with **Connect all**.

Only one profile can use a Deskflow screen at a time. Only one profile for that screen can have USB auto-connect enabled. If several profiles for the same screen are ready, **Connect all** uses the one with USB auto-connect enabled, or asks you to connect one manually.

To remove a device, select it in the list and click **Remove device** after it has disconnected. Other phones can stay connected. Keep at least one device in the list. If Windows is still keeping the device's Bluetooth service running, click **Stop Bluetooth service** first. You can check service status and stop Bluetooth while connections are active. Disconnect all devices before editing shared settings.

Multiple AOA/UHID devices can connect together. Linux and Windows Bluetooth use a shared multi-device service by default and support up to eight BLE phone sessions on one adapter. Actual capacity depends on the controller. Linux has been tested with two phones; Windows multi-device input still needs hardware validation. Each phone has its own screen. Input follows the pointer.

**Connecting multiple BLE phones on Windows**

![Windows shared Bluetooth service](screenshots/server-windows-en.png)

1. Stop any existing Bluetooth service. Open **Settings → Shared services…** and click **Start Bluetooth service**. The GUI starts the shared multi-device service by default.
2. Pair or connect each phone to the PC from its Bluetooth settings. The GUI discovers each phone and gives it a separate profile and Deskflow screen name. Add those screens in Deskflow if prompted.
3. Disconnect and reconnect individual phones with their device controls. The shared service stays running; other phones and USB/UHID sessions keep working. **Stop Bluetooth service** stops all Bluetooth sessions. Exiting the GUI also stops its shared service.

Windows uses the default adapter and its existing name. A stopped device session can keep its Bluetooth slot until the service stops. Slow or disconnected phones have separate queues. This experimental path has offline regression coverage, but simultaneous input and reconnection on real phones are not yet verified.

**Connecting multiple BLE phones on Linux**

1. Multi-device Linux Bluetooth requires a BlueZ build with directed notifications (upstream 5.76+ or a verified backport). From the source directory, set `FIXED_DAEMON` to a trusted reference executable that includes the fix, then run the verification below. The helper compares it byte for byte with the running daemon. Repeat verification after restarting BlueZ. If the running BlueZ instance has not been verified, the GUI automatically falls back to single-device BLE-only mode (one phone at a time, still requesting administrator authentication to switch to BLE-only mode and automatically tune the 7.5–15 ms connection interval, restoring original Bluetooth settings when the session ends) and logs the active mode on startup.

   ```sh
   sudo sh scripts/ble-verified-instance.sh "$FIXED_DAEMON"
   ```

2. To change the adapter or enable **Keyboard and mouse compatibility for older Android**, disconnect all devices and stop the old Bluetooth service first. Choose the settings under **Settings → Shared services… → Bluetooth service**. With your settings in place, you can start the service while USB or UHID sessions are active. Administrator authentication is required to switch the selected adapter to BLE-only mode, which temporarily disconnects its Bluetooth devices.
3. From each phone's system Bluetooth settings, connect to the computer's existing Bluetooth name. The GUI creates or reuses a profile for each phone. Add its screen name to Deskflow if prompted. You can disconnect one phone without stopping the other sessions. The service continues to accept phones while there is capacity.
4. Leave the shared service running. After turning Bluetooth back on or disconnecting in the phone's Bluetooth settings, reconnect to the computer. Once the keyboard and mouse are ready, the bridge reuses the saved screen. If you clicked **Disconnect** in the GUI, the phone stays detached on the current Bluetooth link. Click **Reconnect to Deskflow** to resume now, or reconnect Bluetooth on the phone to trigger discovery again. A rediscovered phone follows its **Automatically connect discovered phones to Deskflow** setting.

If the status stays at **Bluetooth link connected. Waiting for keyboard, mouse, touchscreen and scroll wheel** after reconnection, BlueZ may have kept the phone's subscriptions without reopening their notification channels. On Ubuntu 24.04 with BlueZ `5.72-0ubuntu5.8`, the administrator can build BlueZ with the [bonded reconnect patch](../packaging/bluez/5.72-bonded-notify.patch). After the system Bluetooth service restarts, repeat the verification in step 1. If a phone still shows that message on its first connection after the upgrade, turn Bluetooth off and on **on that phone** and reconnect. If the keyboard and mouse are ready but Deskflow is still connecting, check the server address, TLS settings and screen name.

Before adding/removing devices or changing screen names, layout or the shared server, disconnect all and wait for shutdown to finish. Connected-device parameters are locked, while connection targets and dimensions for other idle devices remain editable.

<a id="bluetooth"></a>

## 10. Bluetooth connections

BLE lets the phone treat the computer as a Bluetooth keyboard/mouse without USB debugging for basic input. Adapter and phone compatibility matter, so try wired control first to learn the basics.

**BLE on Linux and Windows uses Absolute (touch clicks, experimental) for every phone.** Move the pointer with all buttons released and use the wheel to scroll. Left-clicking a text field or dragging works like tapping or dragging with one finger. Moving back to the computer lifts the finger and ends hover. With Bluetooth alone, use the phone in its natural orientation (usually portrait). Absolute mouse positioning on older Android versions depends on the device.

- On **Linux**, open **Settings → Shared services…**, set the adapter (usually `hci0`), and click **Start Bluetooth service**. When the running BlueZ instance is verified, the service starts in multi-device BLE-only mode; otherwise it automatically falls back to single-device BLE-only mode (with automatic interval tuning) and logs which mode is used. Pair or connect to the adapter's existing Bluetooth name from the phone.
- On **Windows**, open **Settings → Shared services…** and click **Start Bluetooth service** in a build with experimental BLE, then pair or connect to the PC from the phone. Windows uses the default adapter.
- **macOS**: no BLE backend currently; consider wireless ADB + UHID for wireless control.

You can also choose **Add device → Add via Bluetooth…** while a USB or UHID phone is connected. This opens **Shared services** and starts or reuses Bluetooth discovery. Under **Bluetooth service**, check which step is waiting. If the phone has not subscribed to all four channels yet (for example, missing the touchscreen or scroll wheel), the window shows **Waiting for subscriptions to …**. If Deskflow still needs a screen, the window shows the screen name to add.

**If the phone cannot find a Windows computer**, check **Device Manager → Bluetooth**. If the adapter shows up as **Generic Bluetooth Adapter**, look for the driver matching your adapter from the computer manufacturer or Windows Update. After updating, restart the bridge's Bluetooth service and scan again with the companion app. If the phone is already paired but the bridge keeps waiting for keyboard and mouse input, try connecting from the companion app's BLE scan result. If the phone keeps reconnecting over classic Bluetooth, you can remove this pairing on both devices and pair again from the BLE scan result. [Windows Bluetooth driver case study](WINDOWS_BLE.md#windows-ble-driver)

The phone appears in the device list once it subscribes to keyboard, mouse, touchscreen and scroll wheel input. For a newly discovered phone, the app uses its Bluetooth name as the display name and suggests a Deskflow screen name based on it. For example, `Pixel 8` becomes `Pixel_8`. Matching screen names get a number, such as `Pixel_8-2`. If the system has no phone name, the app uses the Bluetooth address. If the name cannot be converted to a usable Deskflow screen name, the device list still shows the Bluetooth name and the screen name uses the address. Add the screen name shown by the app to Deskflow if prompted.

On later connections, the app reuses the saved screen name, dimensions, button mappings and pointer sensitivity. Automatic connections also apply the phone's saved **ADB enhancements**, such as audio forwarding, text clipboard sharing and PIN unlock, using its configured ADB target. After a brief Bluetooth loss, the bridge retries Deskflow as soon as the phone's inputs are ready. When an older profile is rediscovered, its default address-based display name is replaced if the phone name is available. If **Automatically connect discovered phones to Deskflow** is off, select the ready phone and click **Connect to Deskflow** for this connection only. See the [Linux BLE notes](LINUX_BLE_HANDOVER.md) and [Windows Bluetooth guide](WINDOWS_BLE.md).

After a manual disconnect, the device shows **Bluetooth ready · Awaiting Deskflow** as long as the Bluetooth service still has the phone's keyboard, mouse, touchscreen and scroll wheel ready. Select the phone and click **Reconnect to Deskflow** to use it again. If the phone loses Bluetooth, the status clears and the button is disabled until the phone is ready again.

On Windows, the bridge uses the phone's fixed Bluetooth address when Windows supplies it, so the profile can be reused after a new pairing. If that address is unavailable, the bridge uses the device association from Windows or the current BLE address. Older profiles are updated when the bridge can identify them. If an unused entry remains, select it and click **Remove device**. A phone configured for both Bluetooth and ADB + UHID has a separate profile for each connection method.

If the phone reconnects with a different address while the Windows service is running, the bridge can reuse its identified profile once the old Bluetooth connection ends. Other phones can still join while there are free slots.

To change a connected phone's screen dimensions or mouse buttons, select it in the device list, click **Disconnect** and wait for disconnection to finish. After editing, click **Reconnect to Deskflow** for the selected phone. This button also works with automatic connection turned off. If the phone has lost its Bluetooth link, reconnect to the computer in the phone's Bluetooth settings.

Open **Settings → Shared services…** and click **Stop Bluetooth service** to end discovery and disconnect the app's Bluetooth sessions. USB and ADB + UHID connections remain active. On Linux, the app also stops the resident service once it is idle. On Windows, use this button before reconnecting with changed TLS or ADB settings. Phones may need to reconnect through their Bluetooth settings after a service restart.

If an older Android phone pairs on Linux but its keyboard and mouse stay unavailable, open **Settings → Shared services…** and click **Stop Bluetooth service**. Enable **Keyboard and mouse compatibility for older Android** and reconnect. This setting applies to every phone using the shared adapter. If the phone still uses cached Bluetooth settings, turn its Bluetooth off and on. If necessary, remove the pairing on both devices and pair again. The shared service uses BLE-only mode on its selected adapter.

When you upgrade from an older version on Linux, the shared Bluetooth settings start with those of the first saved Bluetooth device. If your old device settings differed, check the new shared values under **Settings → Shared services…**.

On Windows 11, the app automatically requests a faster Bluetooth connection for each verified phone, aiming for about 15 ms between connection events. The request stays active while the app keeps that phone's Bluetooth session, including when Deskflow is paused, and is renewed after Bluetooth reconnects. The app checks the actual interval once per second. If an accepted request leaves it above 15 ms for three seconds, including a later slowdown, the app releases that phone's parameter request and submits it again after one second, up to three retries per Bluetooth connection. A 15 ms or faster connection is kept as-is. Retries keep keyboard/mouse sessions running; sending follows the actual interval. If the log reports that retries are exhausted and movement is still choppy, disconnect and reconnect Bluetooth on that phone to try again. An unreadable interval, unsupported API or rejected request does not trigger repeated requests. The phone and Windows decide the actual interval. Faster connections can use more power and reduce how many devices the adapter can handle at once.

On Linux, both the shared multi-device service and the single-device BLE-only fallback wait briefly (~250 ms) after link encryption settles, then request 7.5–15 ms for each verified peripheral link when the controller supports it. Transient HCI/LE collision or timeout statuses (`0x0c`, `0x23`, `0x28`, `0x2a`), confirmation timeouts, or later interval rollbacks are retried after a one-second backoff up to three times; non-retryable rejections stop immediately instead of spinning. If an unprivileged CLI `--ble-service` is already running, automatic HCI tuning is inactive, though the service still passively observes controller interval events when permitted and paces pointer reports accordingly. To enable 7.5–15 ms tuning in single-device mode without isolating classic Bluetooth, start the resident service first with `sudo deskflow-bridge --ble-service --adapter hci0 --ble-tune`, then connect from the GUI.

**If the pointer moves in steps**, on Linux check **Settings → Shared services… → Bluetooth service** for the observed interval and whether **no auto interval tuning** is shown, or check the connection interval in the log. A longer interval gives the phone fewer opportunities to receive new positions. On Windows, look for `BLE negotiated connection interval` (`15000us` means 15 ms); the line includes the phone's address. A message saying the low latency request was accepted only confirms Windows received it; check the negotiated interval too. On Linux, look for `BLE actual interval` and include that line when reporting the problem. Say whether you see the steps when moving, dragging, or both.

**If clicks work but the pointer moves only while you hold the left button, or an Android pointer profile change has no effect**, the phone may still be using an older Bluetooth device description. When all phones can disconnect, open **Settings → Shared services…**, stop the old Bluetooth service, start the updated service, and reconnect from the phone. If the problem persists or the phone keeps waiting for the touchscreen subscription, turn Bluetooth off and on on the phone. If it still uses the cached device description, remove this pairing on both devices and pair again.

### Find the computer with the companion app

1. Start the phone’s BLE session in the desktop GUI. On the phone, open **Bluetooth connection** from the Overview quick action or **Settings → Connection tools**, then tap **Scan for BLE devices**. Allow Nearby devices on Android 12 or later. On Android 10 and 11, grant Location permission and turn on Location for the scan.
2. Tap the computer in the scan results to fill in its address. If the list is empty, you can try the adapter’s public Bluetooth address with **Test LE connection**. Some Windows adapters advertise with a Bluetooth address that changes over time, so the public address may time out. If it does, check the computer's Bluetooth service and driver, then scan again.
3. Tap **Connect to computer**. Confirm any system pairing prompts. The app remembers the computer address and shows the Bluetooth link status and type when Android reports them. Check the desktop connection status and try the keyboard and mouse.

The phone can open and check the Bluetooth link without ADB. Its home screen shows the Deskflow connection status and method (AOA HID, ADB + UHID, or BLE HID) when the updated desktop GUI reports them over authorized ADB. See the [Android companion app documentation](ANDROID_COMPANION.md#ble-diagnostics).

<a id="troubleshooting"></a>

## 11. Troubleshooting

| What you see | What to check first |
| --- | --- |
| Connection rejected with a configuration error | The status and runtime log identify the first invalid field and its requirement (for example, port 1–65535, width/height 1–32767, missing ADB target or conflicting TLS fingerprint settings). Correct that field and connect again; any remaining error is shown on the next attempt. PIN values are never included in these messages |
| No phone after refreshing | Try a data-capable cable/USB port. UHID: debugging authorization and ADB driver. AOA: USB permissions and driver |
| Unauthorized or Offline | Unlock and approve the computer, then refresh. For wireless, check the current IP, connection port and network |
| Deskflow not found | Install Deskflow and select `deskflow-core` / `deskflow-server` under **Settings → Shared services…** |
| Automatic startup asks for a Deskflow configuration file | Arrange the screens in Deskflow, export the server configuration and select it under **Settings → Shared services…**. You can also turn off automatic startup and start the server in Deskflow |
| Port already in use | Check for a manually started Deskflow server. Use existing-server mode or another free port for automatic startup |
| Linux Bluetooth service unavailable | Open **Settings → Shared services…** and check **Service status** for the selected adapter. If starting the service fails, open the service log at the path shown in the runtime log |
| Windows multi-phone log says `verify multi subscriber: timed out` | Use the updated desktop build: identity checks wait and retry automatically while keeping the Bluetooth service. Input for that phone may pause while its identity is checked; other phones keep their own sessions. If the bridge still exits, save the complete log from startup to the error. |
| Deskflow asks to add the phone screen on first connection | Accept the prompt on the server, place the screen in its layout, and apply the changes. The bridge retries automatically for USB AOA, ADB + UHID and Bluetooth. If it keeps waiting, check that the screen name shown in the bridge matches the server layout exactly. Click **Disconnect** to cancel. |
| Connected, but cannot move onto the phone | Check the screen name and layout in Deskflow. If using automatic startup, make sure it uses the latest export. Also check Deskflow's input-capture/Accessibility permissions and any screen-switch lock |
| No phone pointer or no response to clicks | Check logs for UHID unavailable or USB errors. Start with absolute mode; try relative mode after disconnecting for an incompatible device |
| Wrong orientation or strange movement range | Disconnect and read current dimensions or swap width/height; reset both multipliers to 1 first |
| Some symbols type incorrectly | Set the phone's physical keyboard to English (US). Deskflow protocol 1.8 with per-key language information can correct common symbols and digits such as `@`, `#`, and `1` from other host layouts. The bridge does not switch the phone's layout or correct accented letters and dead keys. |
| Clipboard, audio or files fail | Check that this phone's ADB target is online and authorized. Files also need an updated, opened companion; audio needs a supported platform and Android version |
| Sent files do not appear in the phone gallery | Refresh Files & sharing in the companion and Save as, or enable the relevant automatic saving; files first use private companion storage |
| Control continues after closing the window | Closing hides to the tray when available; use Disconnect or Quit from its menu |

The app's own runtime messages use the selected interface language. External output under labels such as `[ADB output]` and `[Deskflow output]` is left untranslated for troubleshooting. Switching languages affects new entries, not the ones already displayed.

**To report a problem**, check the version under **Help → About**, note the computer OS, phone model/Android version, connection type and steps, and include relevant runtime logs or screenshots in [project Issues](https://github.com/gh6497/deskflow-bridge/issues). Remove device identifiers or paths you do not want public, and do not attach a PIN or private-key file.

<a id="more"></a>

## Further reading

The guide above is enough for everyday use. These references cover detailed setup and troubleshooting; most feature-specific technical documents are currently in Chinese:

- [ADB + UHID device requirements](UHID.md)
- [Windows USB drivers and discovery](WINDOWS_USB.md)
- [Audio forwarding](AUDIO.md) · [Text clipboard](CLIPBOARD.md)
- [Android companion app](ANDROID_COMPANION.md) · [File sharing](FILE_SHARING.md)
- [Windows BLE](WINDOWS_BLE.md) · [Linux BLE compatibility records](LINUX_BLE_HANDOVER.md)
- [Technical overview, CLI and building from source](../README.md)
