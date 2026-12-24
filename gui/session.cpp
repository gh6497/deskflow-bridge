// SPDX-License-Identifier: Apache-2.0
#include "session.h"
#include "android_compat.h"
#include "audio_gain.h"
#include "device_info.h"
#include "process_utils.h"
#include "i18n.h"

#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QRegularExpression>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QTcpServer>
#include <cmath>
#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

struct SharedBleLaunch {
    ~SharedBleLaunch()
    {
#ifdef Q_OS_LINUX
        if (writer >= 0) close(writer);
#endif
    }
    QString adapter, detail;
    QByteArray error;
    QElapsedTimer elapsed;
    int writer = -1;
};

Session::Session(QObject *parent, std::shared_ptr<BleStartupCoordinator> bleStartup) : QObject(parent),
    m_bleStartup(bleStartup ? std::move(bleStartup) : std::make_shared<BleStartupCoordinator>())
{
    m_deadline.setSingleShot(true);
    m_killBridge.setSingleShot(true);
    m_killBle.setSingleShot(true);
    connect(&m_killBle, &QTimer::timeout, this, [this] {
        if (!m_shutdown && !m_stoppingBleProvider) {
            m_failureId = "otg.ble.pause_failed";
            emit log(qtTrId("otg.ble.pause_failed"));
        }
        m_bleProvider.kill(); // Only this GUI's provider, never another CLI.
    });
    connect(&m_bleProvider, &QProcess::started, this, [this] {
        emit bleProviderChanged();
        if (m_shutdown || m_stoppingBleProvider) endBleProvider();
        else if (m_state == State::Stopping) m_bleProvider.write("pause\n");
    });
    connect(&m_bleProvider, &QProcess::readyReadStandardOutput, this, &Session::readBleEvents);
    connect(&m_bleProvider, &QProcess::readyReadStandardError, this, [this] {
        emit log(withProcessOutput({}, qtTrId("otg.log.bridge_source"), QString::fromUtf8(m_bleProvider.readAllStandardError())));
    });
    connect(&m_bleProvider, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            m_bleActive = false;
            fail("otg.error.bridge_start", m_bleProvider.errorString());
            stopServer();
            emit bleProviderChanged();
        }
    });
    connect(&m_bleProvider, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        m_killBle.stop();
        readBleEvents();
        const bool wasActive = m_bleActive;
        m_bleActive = false;
        m_blePeer.clear();
        if (wasActive && m_state != State::Stopping) fail("otg.error.bridge_exited", QString::number(code));
        if (wasActive || m_state == State::Stopping) stopServer();
        else if (!m_stoppingBleProvider) emit log(qtTrId("otg.ble.provider_ended"));
        m_stoppingBleProvider = false;
        emit bleProviderChanged();
    });
    connect(&m_deadline, &QTimer::timeout, this, [this] {
        fail("otg.error.connection_timeout");
    });
    connect(&m_killBridge, &QTimer::timeout, this, [this] {
        // The bridge child is unprivileged. The shared supervisor owns adapter recovery.
        emit log(qtTrId("otg.log.bridge_killed"));
        m_bridge.kill();
    });
    connect(&m_server, &DeskflowServer::ready, this, [this] {
        if (m_state == State::Starting) launchBridge();
    });
    connect(&m_server, &DeskflowServer::log, this, &Session::log);
    connect(&m_server, &DeskflowServer::failed, this, [this](const QString &id, const QString &detail) {
        fail(id.toLatin1().constData(), detail);
    });
    connect(&m_server, &DeskflowServer::stopped, this, &Session::finishStop);
    connect(&m_bridge, &QProcess::started, this, [this] {
        if (m_state == State::Stopping) {
            m_bridge.write("stop\n");
            m_bridge.closeWriteChannel();
        }
    });
    connect(&m_bridge, &QProcess::readyReadStandardOutput, this, &Session::readBridgeEvents);
    connect(&m_bridge, &QProcess::readyReadStandardError, this, [this] {
        const auto output = QString::fromUtf8(m_bridge.readAllStandardError());
        emit log(withProcessOutput({}, qtTrId("otg.log.bridge_source"), output));
    });
    connect(&m_bridge, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            fail("otg.error.bridge_start", m_bridge.errorString());
            stopServer();
        }
    });
    connect(&m_bridge, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        m_killBridge.stop();
        readBridgeEvents();
        if (m_state != State::Stopping)
            fail("otg.error.bridge_exited", QString::number(code));
        stopServer();
    });
}

QString Session::statusMessage() const
{
    if (m_statusId.isEmpty())
        return {};
    const auto message = qtTrId(m_statusId.constData());
    if (m_statusId == "otg.ble.missing_inputs") {
        const int mask = m_statusDetail.toInt();
        QStringList missing;
        if (!(mask & 1)) missing << qtTrId("otg.ble.keyboard");
        if (!(mask & 2)) missing << qtTrId("otg.ble.mouse");
        if (!(mask & 4)) missing << qtTrId("otg.ble.touchscreen");
        if (!(mask & 8)) missing << qtTrId("otg.ble.wheel");
        return message.arg(missing.join(QStringLiteral(" / ")));
    }
    return message.contains("%1") ? message.arg(m_statusDetail) : message;
}

Session::~Session()
{
    m_bridge.disconnect(this);
    m_bleProvider.disconnect(this);
    m_server.disconnect(this);
}

bool Session::windowsBle() const
{
#if defined(Q_OS_WIN) && defined(OTG_GUI_HAVE_BLE_WIN)
    return m_options.transport == "ble";
#else
    return false;
#endif
}

void Session::setState(State state, const char *id, const QString &detail)
{
    const bool transition = m_state != state;
    m_state = state;
    m_statusId = id;
    m_statusDetail = detail;
    if (transition) syncCompanionStatus();
    emit changed(state, statusMessage());
}

void Session::syncCompanionStatus()
{
    if (!m_options.adbEnabled) {
        m_companionStatus.update({}, {}, QStringLiteral("disconnected"), true);
        return;
    }
    // BLE has no implicit ADB identity. Never use its MAC as an ADB target.
    const auto target = !m_options.adbSerial.isEmpty() ? m_options.adbSerial :
        m_options.transport == "usb" ? m_options.serial : QString();
    const auto status = m_state == State::Connected ? "connected" :
        m_state == State::Starting ? "connecting" :
        m_state == State::Stopping ? "disconnecting" : "disconnected";
    using UsbDependency = CompanionStatusSync::UsbDependency;
    const auto usb = m_options.transport == "usb" ? UsbDependency::Required :
        m_options.transport == "uhid" ? UsbDependency::FromAdb : UsbDependency::None;
    m_companionStatus.update(m_options.adb, target, QString::fromLatin1(status),
                              !m_options.audio || m_audioReady, usb, m_options.transport);
}

static bool isWirelessAdbTarget(const QString &target)
{
    static const QRegularExpression pattern("^(?:\\[[^\\]]+\\]|[^:]+):[0-9]+$");
    return pattern.match(target).hasMatch();
}

static bool adbDeviceState(const QString &output)
{
    return output.trimmed() == QStringLiteral("device");
}

static bool adbTargetMayAppear(const QString &output)
{
    const auto text = output.toLower();
    return text.contains(QStringLiteral("device")) &&
        (text.contains(QStringLiteral("not found")) ||
         text.contains(QStringLiteral("offline")) ||
         text.contains(QStringLiteral("unauthorized")) ||
         text.contains(QStringLiteral("no devices")));
}

/* AOA/BLE input is independent; UHID and the optional features require ADB. */
static bool adbRequested(const ConnectionOptions &options)
{
    return options.transport == "uhid" || options.audio || options.clipboard || options.unlockAdb;
}

static QString adbTarget(const ConnectionOptions &options)
{
    if (!options.adbSerial.trimmed().isEmpty()) return options.adbSerial.trimmed();
#ifdef Q_OS_WIN
    return {};
#else
    return options.transport == "usb" ? options.serial.trimmed() : QString();
#endif
}

static bool androidApiQueryRequested(const ConnectionOptions &options)
{
    const bool implicitUsbTarget = options.androidApiDetection && options.transport == "usb" &&
        !options.serial.trimmed().isEmpty();
    return options.androidApiDetection && options.androidProfile == OTG_ANDROID_PROFILE_AUTO &&
        options.adbEnabled &&
        !options.adb.isEmpty() &&
        (!options.adbSerial.trimmed().isEmpty() || implicitUsbTarget);
}

static bool adbRequired(const ConnectionOptions &options)
{
    return options.adbEnabled && adbRequested(options);
}

static QStringList fixedBleSettings(const ConnectionOptions &options)
{
    QStringList settings;
    if (!options.windowsBleToken.isEmpty()) settings << "multi" << options.windowsBleToken;
    if (options.tls)
        settings << "tls" << options.tlsCertificate << options.tlsFingerprint << options.tlsFingerprintFile;
    if (!adbRequired(options) && !androidApiQueryRequested(options)) return settings;
    /* Windows BLE keeps the provider alive between sessions.  Every value
     * consumed by the bridge's ADB path must therefore invalidate a retained
     * provider; otherwise a later session silently reuses the old target. */
    return settings + QStringList{options.adb, adbTarget(options), options.scrcpyServer, options.scrcpyVersion,
            options.audio ? QStringLiteral("audio") : QStringLiteral("no-audio"),
            options.audio ? QString::number(options.audioGainDb) : QString(),
            options.clipboard ? QStringLiteral("clipboard") : QStringLiteral("no-clipboard"),
            options.unlockAdb ? QStringLiteral("unlock") : QStringLiteral("no-unlock"),
            options.unlockPin,
            options.unlockAdb && options.unlockWithSpace ? QStringLiteral("space") : QString()};
}

static const char *adbOptionsError(const ConnectionOptions &options)
{
    if (adbRequested(options) && !options.adbEnabled) return "otg.error.adb_disabled";
    if ((options.transport == "uhid" || options.audio || options.clipboard) &&
        (options.scrcpyServer.isEmpty() || options.scrcpyVersion.isEmpty()))
        return "otg.error.scrcpy_runtime";
    return nullptr;
}

// Keep the ID, not translated text, so a failed session follows language changes.
// Never include option values here: in particular, the PIN must not reach logs.
static const char *connectionOptionsError(const ConnectionOptions &options)
{
    const bool ble = options.transport == "ble";
    const bool uhid = options.transport == "uhid";
    if (options.transport != "usb" && !ble && !uhid)
        return "otg.error.transport";
    if (options.transport == "usb" && options.serial.isEmpty())
        return "otg.error.usb_serial_required";
    if (options.audio && (options.audioGainDb < 0 || options.audioGainDb > OTG_AUDIO_GAIN_MAX_DB))
        return "otg.error.audio_gain_range";
    if (adbRequired(options) && options.adb.isEmpty())
        return "otg.error.adb_program_required";
    if ((uhid && options.adbSerial.trimmed().isEmpty()) ||
        (adbRequired(options) && adbTarget(options).isEmpty()))
        return "otg.error.adb_target_required";
    static const QRegularExpression peerPattern("^[0-9A-Fa-f]{2}(:[0-9A-Fa-f]{2}){5}$");
    if (ble && !options.blePeer.isEmpty() && !peerPattern.match(options.blePeer).hasMatch())
        return "otg.error.ble_peer";
    if (options.mouseMode != "absolute" && options.mouseMode != "relative" &&
        options.mouseMode != "absolute-mouse" && options.mouseMode != "absolute-touch")
        return "otg.error.mouse_mode";
    if (ble && options.mouseMode != "absolute" && options.mouseMode != "absolute-touch")
        return "otg.error.ble_mouse_mode";
    if (options.androidProfile != OTG_ANDROID_PROFILE_AUTO &&
        options.androidProfile != OTG_ANDROID_PROFILE_LEGACY_POINTER &&
        options.androidProfile != OTG_ANDROID_PROFILE_STANDARD_POINTER)
        return "otg.error.android_profile";
    if (options.middleButtonAction != "normal" && options.middleButtonAction != "home")
        return "otg.error.middle_button_action";
    if (options.rightButtonAction != "normal" && options.rightButtonAction != "back")
        return "otg.error.right_button_action";
    if (options.sideButton1Action != "normal" && options.sideButton1Action != "swipe-up" &&
        options.sideButton1Action != "swipe-down")
        return "otg.error.side_button1_action";
    if (options.sideButton2Action != "normal" && options.sideButton2Action != "swipe-up" &&
        options.sideButton2Action != "swipe-down")
        return "otg.error.side_button2_action";
    if (options.sideSwipeDistancePercent < 1 || options.sideSwipeDistancePercent > 100)
        return "otg.error.swipe_distance";
    if (!options.unlockPin.isEmpty() && (options.unlockPin.size() < 4 || options.unlockPin.size() > 32 ||
        !options.unlockPin.contains(QRegularExpression("^[0-9]+$"))))
        return "otg.error.unlock_pin";
    if (options.tls && options.tlsFingerprint.isEmpty() && options.tlsFingerprintFile.isEmpty())
        return "otg.error.tls_fingerprint_required";
    if (options.tls && !options.tlsFingerprint.isEmpty() && !options.tlsFingerprintFile.isEmpty())
        return "otg.error.tls_fingerprint_conflict";
    if (!validScreenName(options.phone) || options.phone.toUtf8().size() > 255)
        return "otg.error.phone_screen_name";
    if (options.host.trimmed().isEmpty())
        return "otg.error.host_required";
    if (options.host.contains(QRegularExpression("[\\x00-\\x20\\x7f]")))
        return "otg.error.host_characters";
    if (options.host.toUtf8().size() > 1024)
        return "otg.error.host_length";
    if (options.port < 1 || options.port > 65535)
        return "otg.error.port_range";
    if (!std::isfinite(options.motionMultiplier) || options.motionMultiplier < 1.0 || options.motionMultiplier > 10.0)
        return "otg.error.motion_multiplier";
    if (options.mouseMode == "relative" && options.motionMultiplier != 1.0)
        return "otg.error.relative_multiplier";
    if (options.width < 1 || options.width > 32767)
        return "otg.error.width_range";
    if (options.height < 1 || options.height > 32767)
        return "otg.error.height_range";
    return nullptr;
}

void Session::start(const ConnectionOptions &options)
{
    if (m_state != State::Idle)
        return;
    m_shutdown = false;
    m_options = options;
    m_bleDiscovery = options.bleDiscovery;
    m_bleAttachPending = false;
    m_bleIdentified = false;
    if (!hasBleProvider()) m_bleReady = m_blePeerOffline = false;
    m_audioReady = false;
    m_directedBle = false;
    m_bleMode = BleMode::Unknown;
    m_adbServerStarted = false;
    m_adbTargetPrepared = false;
    m_adbTargetAttempts = 0;
    m_clipboardStatusId = options.clipboard ? "otg.clipboard.waiting" : "otg.clipboard.off";
    emit clipboardChanged();
    m_failureId.clear();
    m_failureDetail.clear();
    m_events.clear();
    ++m_generation;
    setState(State::Starting, "otg.status.connecting");
    const bool ble = options.transport == "ble";
#ifndef OTG_GUI_HAVE_UHID
    if (options.transport == "uhid") { fail("otg.uhid.unsupported"); return; }
#endif
    if (const auto error = adbOptionsError(options)) {
        fail(error);
        return;
    }
    if (const auto error = connectionOptionsError(options)) {
        fail(error);
        return;
    }
    if (options.unlockAdb && options.transport == "ble") {
        /* pkexec deliberately drops arbitrary environment variables. Keep
         * the PIN out of argv and hand it to the unprivileged child through
         * a private temporary file whose path survives the supervisor. */
        if (!m_unlockPinFile.fileName().isEmpty()) m_unlockPinFile.remove();
        m_unlockPinFile.setFileTemplate(QDir::tempPath() + "/deskflow-bridge-unlock-XXXXXX");
        const auto pin = options.unlockPin.toUtf8();
        if (!m_unlockPinFile.open() || m_unlockPinFile.write(pin) != pin.size() ||
            !m_unlockPinFile.flush() ||
            !m_unlockPinFile.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
            fail("otg.error.bridge_start", m_unlockPinFile.errorString());
            return;
        }
        m_unlockPinFile.close();
    }
#if defined(Q_OS_LINUX)
    static const QRegularExpression adapterPattern("^hci[0-9]{1,5}$");
    if (ble && (!adapterPattern.match(options.adapter).hasMatch() ||
                options.adapter.mid(3).toUInt() >= 65535)) {
        fail("otg.error.ble_adapter");
        return;
    }
#elif defined(Q_OS_WIN) && defined(OTG_GUI_HAVE_BLE_WIN)
    if (ble && !options.adapter.isEmpty()) {
        fail("otg.error.ble_adapter_windows");
        return;
    }
#else
    if (ble) {
        fail("otg.ble.unsupported");
        return;
    }
#endif
    if (windowsBle() && hasBleProvider() &&
        (m_blePeer.compare(options.blePeer, Qt::CaseInsensitive) != 0 || m_bleProgram != options.bridge ||
         m_bleFixedSettings != fixedBleSettings(options))) {
        fail("otg.ble.provider_target");
        return;
    }
#ifdef Q_OS_LINUX
    if (ble) {
        prepareBle();
        return;
    }
#endif
    if (ble && options.bleDiscovery) launchBridge();
    else startConnection();
}

void Session::prepareBle(bool started, int attempts)
{
    const auto generation = m_generation;
    runCommand(this, m_options.bridge, {"--ble-status", "--adapter", m_options.adapter},
               [this, generation, started, attempts](bool ok, const QString &output) {
        if (generation != m_generation || m_state != State::Starting) return;
        const auto status = QJsonDocument::fromJson(output.toUtf8()).object();
        const auto token = status.value("verifiedInstance").toString();
        if (ok && status.value("version").toInt() == 2 && status.value("available").toBool()) {
            m_directedBle = status.value("directed").toBool();
            m_bleMode = m_directedBle ? BleMode::MultiDevice : BleMode::SingleDevice;
            if (!m_directedBle) {
                if (m_options.requireDirectedBle) {
                    fail(token.isEmpty() ? "otg.ble.verify_directed" : "otg.multi.stop_single_service");
                    return;
                }
                if (m_options.preferDirectedBle && !token.isEmpty()) {
                    fail("otg.multi.stop_single_service");
                    return;
                }
            }
            if (m_directedBle && (m_options.blePeer.isEmpty() && !m_options.bleDiscovery)) {
                fail("otg.multi.directed_required");
                return;
            }
            if (m_directedBle && !status.value("bleOnly").toBool()) {
                fail("otg.ble.stop_unisolated_service");
                return;
            }
            if (m_directedBle && m_options.bleDiscovery && m_options.blePeer.isEmpty() &&
                !status.value("discovery").toBool()) {
                fail("otg.ble.discovery_unsupported");
                return;
            }
            if (!m_directedBle && !status.value("idle").toBool()) {
                fail("otg.ble.busy");
                return;
            }
            if (status.value("legacyHandles").toBool() != m_options.bleLegacyHandles) {
                fail("otg.ble.handle_layout_mismatch");
                return;
            }
            if (!status.value("wheelMouse").toBool()) {
                fail("otg.ble.touch_service_required");
                return;
            }
            if (!m_bleLaunch) {
                auto pending = m_bleStartup->pending.lock();
                if (pending && pending->adapter == m_options.adapter) m_bleLaunch = std::move(pending);
            }
            if (m_directedBle) {
                emit log(qtTrId("otg.ble.mode_multi").arg(m_options.adapter));
            } else {
                if (!started && m_options.preferDirectedBle && token.isEmpty() && !m_bleLaunch)
                    emit log(qtTrId("otg.ble.fallback_single_service").arg(m_options.adapter));
                emit log(qtTrId(status.value("bleOnly").toBool() ? "otg.ble.mode_single_ble_only" : "otg.ble.mode_single").arg(m_options.adapter));
            }
            if (status.value("intervalTuning").isBool() && !status.value("intervalTuning").toBool())
                emit log(qtTrId("otg.ble.tuning_inactive").arg(m_options.adapter));
            emit bleProviderChanged();
            if (m_options.bleDiscovery) launchBridge();
            else startConnection();
            return;
        }
        const auto dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        const auto logPath = QDir(dir).filePath("ble-" + m_options.adapter + ".log");
#ifdef Q_OS_LINUX
        const bool startDirected = m_options.preferDirectedBle || m_options.requireDirectedBle;
        if (startDirected) {
            if (token.isEmpty() && m_options.requireDirectedBle) {
                fail("otg.ble.verify_directed");
                return;
            }
            if (!m_bleLaunch) {
                m_bleLaunch = m_bleStartup->pending.lock();
                if (m_bleLaunch && m_bleLaunch->adapter != m_options.adapter) {
                    fail("otg.multi.directed_required");
                    return;
                }
                if (!m_bleLaunch) {
                    if (token.isEmpty())
                        emit log(qtTrId("otg.ble.fallback_single_service").arg(m_options.adapter));
                    launchIsolatedBle(token, logPath);
                    if (generation != m_generation || m_state != State::Starting) return;
                }
            }
            if (!m_bleLaunch->error.isEmpty()) {
                fail(m_bleLaunch->error.constData(), m_bleLaunch->detail);
                return;
            }
            struct pollfd startup{m_bleLaunch->writer, 0, 0};
            if (poll(&startup, 1, 0) > 0 || m_bleLaunch->elapsed.hasExpired(120000)) {
                fail("otg.ble.service_unreachable", QDir::toNativeSeparators(logPath));
                return;
            }
            QTimer::singleShot(200, this, [this, generation] {
                if (generation == m_generation && m_state == State::Starting) prepareBle();
            });
            return;
        }
#endif
        if (started) {
            if (attempts >= 20) {
                fail("otg.ble.service_unreachable", QDir::toNativeSeparators(logPath));
                return;
            }
            QTimer::singleShot(100, this, [this, generation, attempts] {
                if (generation == m_generation && m_state == State::Starting)
                    prepareBle(true, attempts + 1);
            });
            return;
        }
        // Detached, ordinary-user process. No PID-based stop/kill: another GUI
        // or a CLI may reuse it. Its existing private adapter lock wins races.
        if (dir.isEmpty() || !QDir().mkpath(dir)) {
            fail("otg.ble.service_failed", dir);
            return;
        }
        QProcess service;
        service.setProgram(m_options.bridge);
        QStringList args{"--ble-service", "--adapter", m_options.adapter};
        if (m_options.bleLegacyHandles) args << "--ble-legacy-handles";
        service.setArguments(args);
        service.setStandardInputFile(QProcess::nullDevice());
        service.setStandardOutputFile(QProcess::nullDevice());
        service.setStandardErrorFile(logPath, QIODevice::Append);
        if (!service.startDetached()) {
            fail("otg.ble.service_failed", service.errorString());
            return;
        }
        if (m_options.preferDirectedBle && token.isEmpty())
            emit log(qtTrId("otg.ble.fallback_single_service").arg(m_options.adapter));
        emit log(qtTrId("otg.ble.service_retained"));
        prepareBle(true);
    });
}

#ifdef Q_OS_LINUX
void Session::launchIsolatedBle(const QString &token, const QString &logPath)
{
    auto launch = std::make_shared<SharedBleLaunch>();
    launch->adapter = m_options.adapter;
    launch->elapsed.start();
    m_bleStartup->pending = launch;
    m_bleLaunch = launch;
    const auto generation = m_generation;
    const auto confirm = m_options.confirmSharedBleService;
    if (confirm && !confirm(launch->adapter)) {
        launch->error = "otg.ble.shared_service_cancelled";
        return;
    }
    if (generation != m_generation || m_state != State::Starting) {
        launch->error = "otg.ble.shared_service_cancelled";
        return;
    }

    // A detached supervisor can restore the adapter after GUI exit. Its stdin
    // sees EOF if every waiting session cancels before the first attachment.
    QTemporaryDir startup;
    const auto pipe = startup.filePath("start");
    const auto nativePath = QFile::encodeName(pipe);
    int reader = -1;
    if (startup.isValid() && QDir().mkpath(QFileInfo(logPath).absolutePath()) &&
        mkfifo(nativePath.constData(), 0600) == 0) {
        reader = open(nativePath.constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        if (reader >= 0) launch->writer = open(nativePath.constData(), O_WRONLY | O_CLOEXEC | O_NONBLOCK);
    }
    if (launch->writer < 0) {
        if (reader >= 0) close(reader);
        launch->error = "otg.ble.service_failed";
        launch->detail = logPath;
        return;
    }

    QProcess service;
    // pkexec needs a live parent for PolicyKit to identify the calling session.
    // Keep this detached shell waiting until the privileged supervisor exits.
    service.setProgram("/bin/sh");
    QStringList args{"-c", "\"$@\"; exit $?", "deskflow-ble-launch", m_options.blePrivilegeProgram,
                     m_options.bridge, "--ble-service", "--adapter", launch->adapter};
    if (!token.isEmpty()) args << "--ble-multi" << token;
    args << "--ble-isolate" << "--gui";
    if (m_options.bleLegacyHandles) args << "--ble-legacy-handles";
    service.setArguments(args);
    service.setStandardInputFile(pipe);
    service.setStandardOutputFile(QProcess::nullDevice());
    service.setStandardErrorFile(logPath, QIODevice::Append);
    const bool started = service.startDetached();
    close(reader);
    if (!started) {
        launch->error = "otg.ble.service_failed";
        launch->detail = service.errorString();
        return;
    }
    emit log(qtTrId("otg.ble.starting_shared_service").arg(launch->adapter));
}
#endif

void Session::startConnection()
{
    const bool needsAdb = adbRequired(m_options);
    if (needsAdb && !m_adbServerStarted) {
        m_adbServerStarted = true;
        const auto generation = m_generation;
        emit log(qtTrId("otg.log.adb.server_starting").arg(m_options.adb));
        runCommand(this, m_options.adb, {"start-server"},
                   [this, generation](bool ok, const QString &output) {
            if (generation != m_generation || m_state != State::Starting) return;
            emit log(withProcessOutput(qtTrId(ok ? "otg.log.adb.server_ready" : "otg.log.adb.server_start_failed"),
                                       "ADB", output));
            if (!ok) {
                fail("otg.error.bridge_start", output.trimmed());
                return;
            }
            startConnection();
        });
        return;
    }
    const auto target = adbTarget(m_options);
    if (needsAdb && !m_adbTargetPrepared) {
        ++m_adbTargetAttempts;
        const auto generation = m_generation;
        emit log(qtTrId("otg.log.adb.checking_target").arg(target));
        runCommand(this, m_options.adb, {"-s", target, "get-state"},
                   [this, generation, target](bool ok, const QString &output) {
            if (generation != m_generation || m_state != State::Starting) return;
            const bool ready = ok && adbDeviceState(output);
            if (ready) {
                m_adbTargetPrepared = true;
                emit log(withProcessOutput(qtTrId("otg.log.adb.target_ready").arg(target), "ADB", output));
                startConnection();
                return;
            }
            // AOA hotplug is reported as soon as libusb sees the physical
            // device, while Android may need another few seconds to publish
            // its ADB USB transport. Do not turn that insertion race into a
            // failed automatic connection. Keep wireless ADB's connect-on-
            // demand path unchanged and fail promptly for other errors.
            if (m_options.transport == "usb" && m_adbTargetAttempts < 20 &&
                adbTargetMayAppear(output)) {
                QTimer::singleShot(500, this, [this, generation] {
                    if (generation == m_generation && m_state == State::Starting)
                        startConnection();
                });
                return;
            }
            emit log(withProcessOutput(qtTrId("otg.log.adb.target_unavailable").arg(target),
                                       "ADB", output));
            if (!isWirelessAdbTarget(target)) {
                fail("otg.error.bridge_start",
                     qtTrId("otg.log.adb.target_unavailable").arg(target));
                return;
            }
            emit log(qtTrId("otg.log.adb.connecting").arg(target));
            runCommand(this, m_options.adb, {"connect", target},
                       [this, generation, target](bool connected, const QString &connectOutput) {
                if (generation != m_generation || m_state != State::Starting) return;
                emit log(withProcessOutput(qtTrId(connected ? "otg.log.adb.connect_requested" : "otg.log.adb.connect_failed").arg(target),
                                           "ADB", connectOutput));
                if (!connected) {
                    fail("otg.error.bridge_start", connectOutput.trimmed());
                    return;
                }
                emit log(qtTrId("otg.log.adb.checking_target").arg(target));
                runCommand(this, m_options.adb, {"-s", target, "get-state"},
                    [this, generation, target](bool ok, const QString &stateOutput) {
                        if (generation != m_generation || m_state != State::Starting) return;
                        const bool ready = ok && adbDeviceState(stateOutput);
                        emit log(withProcessOutput(qtTrId(ready ? "otg.log.adb.target_ready" : "otg.log.adb.target_unavailable").arg(target),
                                                   "ADB", stateOutput));
                        if (!ready) {
                            fail("otg.error.bridge_start",
                                 qtTrId("otg.log.adb.target_unavailable").arg(target));
                            return;
                        }
                        m_adbTargetPrepared = true;
                        startConnection();
                    });
            });
        });
        return;
    }
    if (m_bleAttachPending) {
        finishBleAttach();
        return;
    }
    m_deadline.start(30000);
    if (!m_options.manageServer) {
        launchBridge();
        return;
    }
    m_server.start({m_options.deskflow, m_options.computer, m_options.deskflowConfig, m_options.port,
                    m_options.tls, m_options.tlsCertificate});
}

static QByteArray bleSettingsCommand(const QString &command, const ConnectionOptions &options,
                                    bool sendAdbSettings = false)
{
    QStringList fields{command, options.manageServer ? QStringLiteral("127.0.0.1") : options.host,
        QString::number(options.port), options.phone, QString::number(options.width), QString::number(options.height),
        options.middleButtonAction, options.rightButtonAction, options.sideButton1Action, options.sideButton2Action,
        QString::number(options.sideSwipeDistancePercent), QString::number(qRound(options.motionMultiplier * 100)),
        options.androidProfile};
    if (sendAdbSettings) {
        const bool needsAdb = adbRequired(options) || androidApiQueryRequested(options);
        const bool usesScrcpy = options.audio || options.clipboard;
        const auto hex = [](const QString &value) { return QString::fromLatin1(value.toUtf8().toHex()); };
        fields << (options.audio ? QString::number(options.audioGainDb) : QStringLiteral("off"))
               << (options.clipboard ? QStringLiteral("1") : QStringLiteral("0"))
               << (needsAdb ? hex(options.adb) : QString()) << (needsAdb ? hex(adbTarget(options)) : QString())
               << (usesScrcpy ? hex(options.scrcpyServer) : QString())
               << (usesScrcpy ? hex(options.scrcpyVersion) : QString())
               << (options.unlockAdb ? options.unlockPin : QString())
               << (options.unlockWithSpace ? QStringLiteral("space") : QStringLiteral("swipe"));
    }
    return (fields.join('\t') + '\n').toUtf8();
}

void Session::launchBridge()
{
    if (!windowsBle() && m_bridge.state() != QProcess::NotRunning)
        return;
    const bool ble = m_options.transport == "ble";
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.remove("OTG_UNLOCK_PIN");
    environment.remove("OTG_UNLOCK_ADB_GATE");
    if (!m_options.unlockPin.isEmpty())
        environment.insert("OTG_UNLOCK_PIN", m_options.unlockPin);
    if (m_options.unlockAdb)
        environment.insert("OTG_UNLOCK_ADB_GATE", "1");
    m_bridge.setProcessEnvironment(environment);
    emit log(qtTrId(ble ? "otg.ble.waiting" : m_options.transport == "uhid" ?
                   "otg.uhid.initializing" : "otg.log.usb_initializing"));
    QStringList args = {"--gui", "--host", m_options.manageServer ? "127.0.0.1" : m_options.host,
                    "--port", QString::number(m_options.port), "--name", m_options.phone,
                     "--width", QString::number(m_options.width),
                      "--height", QString::number(m_options.height), "--mouse-mode", ble ? "absolute-touch" : m_options.mouseMode,
                      "--android-profile", m_options.androidProfile,
                      "--sensitivity", QString::number(m_options.motionMultiplier, 'f', 2),
                     "--middle-button-action", m_options.middleButtonAction,
                      "--right-button-action", m_options.rightButtonAction,
                      "--side-button-1-action", m_options.sideButton1Action,
                     "--side-button-2-action", m_options.sideButton2Action,
                      "--side-swipe-distance", QString::number(m_options.sideSwipeDistancePercent)};
    if (m_options.bleDiscovery) args << "--gui-ble-auto";
    if (!m_options.unlockPin.isEmpty() && !m_options.unlockWithSpace)
        args << "--unlock-with-swipe";
    if (adbRequired(m_options) || androidApiQueryRequested(m_options)) {
        if (m_options.audio) {
            args << "--audio";
            if (m_options.audioGainDb) args << "--audio-gain-db" << QString::number(m_options.audioGainDb);
        }
        if (m_options.clipboard) args << "--clipboard";
        args << "--adb" << m_options.adb;
        if (m_options.transport == "uhid" || m_options.audio || m_options.clipboard) {
            args << "--scrcpy-server" << m_options.scrcpyServer
                 << "--scrcpy-version" << m_options.scrcpyVersion;
        }
        if (!m_options.adbSerial.isEmpty()) args << "--adb-serial" << m_options.adbSerial;
        if (m_options.autoRotate) args << "--auto-rotate";
        if (m_options.adbSerial.isEmpty()) args << "--adb-serial" << m_options.serial;
    }
    if (ble && m_options.unlockAdb)
        args << "--unlock-pin-file" << m_unlockPinFile.fileName();
    if (m_options.tls) {
        args << "--tls";
        if (!m_options.tlsCertificate.isEmpty()) args << "--tls-cert" << m_options.tlsCertificate;
        if (!m_options.tlsFingerprint.isEmpty()) args << "--tls-fingerprint" << m_options.tlsFingerprint;
        else args << "--tls-fingerprint-file" << m_options.tlsFingerprintFile;
    }
    if (ble) {
        m_deadline.stop(); // Pairing and desktop authentication are user paced.
        args << "--transport" << "ble";
        if (!m_options.blePeer.isEmpty()) args << "--ble-peer" << m_options.blePeer;
        setState(State::Starting, "otg.ble.waiting");
#ifdef Q_OS_LINUX
        args << "--ble-session" << "--adapter" << m_options.adapter;
        if (m_directedBle) args << "--ble-directed-session";
        if (m_options.bleLegacyHandles) args << "--ble-legacy-handles";
#endif
    } else if (m_options.transport == "uhid") {
        args << "--transport" << "uhid";
    } else {
        args << "--serial" << m_options.serial;
    }
    if (windowsBle()) {
        const bool multi = !m_options.windowsBleToken.isEmpty();
        m_bleMode = multi ? BleMode::MultiDevice : BleMode::SingleDevice;
        emit log(qtTrId(multi ? "otg.ble.mode_multi_default" : "otg.ble.mode_single_default"));
        if (multi) args << "--ble-win-session" << m_options.windowsBleToken;
        m_bleProvider.setProcessEnvironment(environment);
        m_bleActive = true;
        if (hasBleProvider()) {
            const auto command = m_options.bleDiscovery ? QStringLiteral("discover") : QStringLiteral("resume");
            m_bleProvider.write(bleSettingsCommand(command, m_options));
            emit bleProviderChanged();
            emit log(qtTrId("otg.ble.provider_reused"));
        } else {
            m_bleEvents.clear();
            m_blePeer = m_options.blePeer;
            m_bleProgram = m_options.bridge;
            m_bleFixedSettings = fixedBleSettings(m_options);
            args << "--gui-ble-control";
            m_bleProvider.start(m_options.bridge, args);
        }
        return;
    }
    m_bridge.start(m_options.bridge, args);
}

void Session::readBridgeEvents()
{
    m_events += m_bridge.readAllStandardOutput();
    if (m_events.size() > 65536) {
        fail("otg.error.bridge_output");
        m_events.clear();
        return;
    }
    int end;
    while ((end = m_events.indexOf('\n')) >= 0) {
        const auto line = m_events.left(end);
        m_events.remove(0, end + 1);
        handleBridgeEvent(QJsonDocument::fromJson(line).object());
    }
}

void Session::readBleEvents()
{
    m_bleEvents += m_bleProvider.readAllStandardOutput();
    if (m_bleEvents.size() > 65536) {
        m_bleEvents.clear();
        fail("otg.error.bridge_output");
        endBleProvider();
        return;
    }
    int end;
    while ((end = m_bleEvents.indexOf('\n')) >= 0) {
        const auto object = QJsonDocument::fromJson(m_bleEvents.left(end)).object();
        m_bleEvents.remove(0, end + 1);
        if (object.value("event") == "ble-idle") {
            m_bleActive = false;
            if (!m_shutdown && !m_stoppingBleProvider) {
                m_killBle.stop();
                emit log(qtTrId("otg.ble.provider_retained"));
                if (m_state == State::Stopping) stopServer();
            }
        } else if ((m_bleActive && windowsBle()) || object.value("event") == "ble-progress") {
            handleBridgeEvent(object);
        }
    }
}

void Session::handleBridgeEvent(const QJsonObject &object)
{
    const auto event = object.value("event").toString();
    if (event == "ble-progress") {
        m_bleReady = object.value("ready").toBool();
        m_blePeerOffline = !m_bleReady && object.value("offline").toBool();
        if (m_state != State::Starting || m_options.transport != "ble") {
            emit bleProviderChanged();
            return;
        }
        const int mask = object.value("subscriptions").toInt(-1);
        if (m_bleReady) {
            if (canAttachBle()) setState(State::Starting, "otg.ble.ready_attach");
            else emit bleProviderChanged();
        } else if (mask >= 0 && mask < 15) {
            // Keep translation IDs so a live language switch also updates the channel names.
            setState(State::Starting, "otg.ble.missing_inputs", QString::number(mask));
        } else if (mask == 15) setState(State::Starting, "otg.ble.verifying_phone");
        else setState(State::Starting, mask == -2 ? "otg.ble.waiting_subscriptions" : "otg.ble.waiting");
        return;
    }
    if (m_state == State::Starting && m_options.transport == "ble") {
        if (event == "ble-waiting-for-subscriptions") {
            setState(State::Starting, "otg.ble.waiting_subscriptions");
            return;
        }
        if (event == "ble-waiting-for-phone") {
            setState(State::Starting, "otg.ble.waiting");
            return;
        }
        if (event == "ble-connecting-deskflow") {
            setState(State::Starting, "otg.ble.connecting_deskflow");
            return;
        }
    }
    if (event == "waiting-for-screen" && m_state == State::Starting) {
        // Each EUNK confirms that the server is reachable and still needs the
        // user to add the screen. Keep the normal timeout for a stalled handshake.
        if (m_deadline.isActive()) m_deadline.start();
        setState(State::Starting, "otg.status.waiting_for_screen", m_options.phone);
        return;
    }
    if (event == "ble-device" && m_bleDiscovery && m_state == State::Starting) {
        const auto identity = object.value("identity").toString().trimmed().toUpper();
        if (!identity.isEmpty()) {
            m_bleIdentified = m_bleReady = true;
            m_blePeerOffline = false;
            if (windowsBle()) m_blePeer = identity;
            setState(State::Starting, "otg.ble.ready_attach");
            emit bleIdentityDetected(identity, object.value("name").toString());
        }
        return;
    }
    if (m_options.audio && (event == "audio-ready" || event == "audio-unavailable") &&
        (m_state == State::Starting || m_state == State::Connected)) {
        const bool ready = event == "audio-ready";
        if (m_audioReady != ready) {
            m_audioReady = ready;
            syncCompanionStatus();
        }
        return;
    }
    if (event == "display-size" && m_state == State::Connected && m_options.autoRotate) {
        const int width = object.value("width").toInt(), height = object.value("height").toInt();
        const int vw = object.value("virtual-width").toInt(), vh = object.value("virtual-height").toInt();
        if (width > 0 && width <= 32767 && height > 0 && height <= 32767 &&
            vw > 0 && vw <= 32767 && vh > 0 && vh <= 32767) {
            m_options.width = vw; m_options.height = vh;
            emit displaySizeChanged(QSize(width, height));
        }
        return;
    }
    if (m_options.clipboard && (event == "clipboard-ready" || event == "clipboard-unavailable" ||
                               event == "clipboard-disabled")) {
        m_clipboardStatusId = event == "clipboard-ready" ? "otg.clipboard.ready" :
            event == "clipboard-disabled" ? "otg.clipboard.disabled" : "otg.clipboard.unavailable";
        emit clipboardChanged();
        return;
    }
    if (event == "connected" && m_state == State::Starting) {
        if (m_options.transport == "ble") m_bleReady = true;
        m_deadline.stop();
        setState(State::Connected, "otg.status.connected");
    } else if (event == "deskflow-reconnecting" && m_state == State::Connected) {
        m_deadline.start(30000);
        setState(State::Starting, "otg.status.deskflow_reconnecting");
    } else if (event == "disconnected" && m_options.transport == "ble" &&
               m_state == State::Connected) {
        m_audioReady = false;
        setState(State::Starting, "otg.ble.reconnecting");
    } else if (event == "uhid-ready") {
        emit log(qtTrId("otg.uhid.ready"));
    } else if (event == "usb-ready") {
        const auto id = object.value("usb-id").toString();
        if (!id.isEmpty())
            emit usbAttached(id, m_options.serial);
        emit log(qtTrId("otg.log.usb_ready"));
    }
}

bool Session::configureBle(const ConnectionOptions &options)
{
    if (m_state != State::Starting || !m_bleDiscovery || options.transport != "ble") return false;
    m_bleAttachPending = true;
    if (const auto error = adbOptionsError(options)) { fail(error); return false; }
    if (const auto error = connectionOptionsError(options)) { fail(error); return false; }
    const auto token = m_options.windowsBleToken;
    m_options = options;
    m_options.windowsBleToken = token;
    m_options.bleDiscovery = false;
    m_bleDiscovery = false;
    m_clipboardStatusId = options.clipboard ? "otg.clipboard.waiting" : "otg.clipboard.off";
    emit clipboardChanged();
    setState(State::Starting, "otg.ble.connecting_deskflow");
    if (m_state == State::Starting) startConnection();
    return m_state == State::Starting;
}

void Session::finishBleAttach()
{
    auto &process = windowsBle() ? m_bleProvider : m_bridge;
    // A retained Windows worker can discover again with its previous ADB settings.
    const auto fixedSettings = fixedBleSettings(m_options);
    const bool sendAdb = adbRequired(m_options) || (windowsBle() && fixedSettings != m_bleFixedSettings);
    const auto command = bleSettingsCommand(QStringLiteral("attach"), m_options, sendAdb);
    if (process.state() == QProcess::NotRunning || process.write(command) != command.size()) {
        fail("otg.error.bridge_start", process.errorString());
        return;
    }
    m_bleAttachPending = false;
    if (windowsBle()) m_bleFixedSettings = fixedSettings;
}

void Session::fail(const char *id, const QString &detail)
{
    if (m_failureId.isEmpty()) {
        m_failureId = id;
        m_failureDetail = detail;
    }
    const auto text = qtTrId(id);
    emit log(text.contains("%1") ? text.arg(detail) : text);
    stop();
}

void Session::stop()
{
    if (m_state == State::Idle || m_state == State::Stopping)
        return;
    ++m_generation;
    m_bleLaunch.reset();
    m_deadline.stop();
    setState(State::Stopping, "otg.status.disconnecting");
    if (m_bleAttachPending && hasBleProvider()) m_stoppingBleProvider = true;
    if (m_shutdown || m_stoppingBleProvider) endBleProvider();
    if (windowsBle() && m_bleActive && hasBleProvider()) {
        if (!m_shutdown && !m_stoppingBleProvider) {
            m_bleProvider.write("pause\n");
            m_killBle.start(8000);
        }
        return;
    }
    if (m_bridge.state() != QProcess::NotRunning) {
        m_bridge.write("stop\n");
        m_bridge.closeWriteChannel();
        m_killBridge.start(8000);
    } else {
        stopServer();
    }
}

void Session::endBleProvider()
{
    if (!hasBleProvider()) return;
    m_bleProvider.write("stop\n");
    m_bleProvider.closeWriteChannel();
    m_killBle.start(8000);
}

const char *Session::bleProviderStatusId() const
{
    if (!hasBleProvider()) return nullptr;
    if (m_shutdown || m_stoppingBleProvider) return "otg.ble.status_stopping";
    if (m_bleProvider.state() == QProcess::Starting) return "otg.ble.status_starting";
    if (!m_bleActive) return "otg.ble.status_idle";
    return m_state == State::Connected ? "otg.ble.status_connected" : "otg.ble.status_in_use";
}

void Session::stopBleProvider()
{
    if (!hasBleProvider() || m_stoppingBleProvider) return;
    m_stoppingBleProvider = true;
    if (windowsBle()) {
        if (m_state == State::Idle) {
            m_failureId.clear();
            m_failureDetail.clear();
            setState(State::Stopping, "otg.status.disconnecting");
        } else if (m_state != State::Stopping) {
            stop();
            return;
        }
    }
    endBleProvider();
    emit bleProviderChanged();
}

void Session::shutdown()
{
    m_shutdown = true;
    if (m_state == State::Idle && hasBleProvider()) {
        setState(State::Stopping, "otg.status.disconnecting");
        endBleProvider();
    } else if (m_state == State::Stopping) {
        endBleProvider();
    } else {
        stop();
    }
}

void Session::stopServer()
{
    if (m_server.state() != DeskflowServer::State::Idle) {
        m_server.stop();
    } else {
        finishStop();
    }
}

void Session::finishStop()
{
    if (m_bridge.state() != QProcess::NotRunning || m_server.state() != DeskflowServer::State::Idle ||
        m_bleActive || ((m_shutdown || m_stoppingBleProvider) && hasBleProvider()))
        return;
    m_killBridge.stop();
    m_stoppingBleProvider = false;
    if (!m_unlockPinFile.fileName().isEmpty()) m_unlockPinFile.remove();
    m_clipboardStatusId = m_options.clipboard ? "otg.clipboard.disconnected" : "otg.clipboard.off";
    emit clipboardChanged();
    setState(State::Idle, m_failureId.isEmpty() ? "otg.status.disconnected" : m_failureId.constData(), m_failureDetail);
}

QString Session::clipboardStatusMessage() const
{
    return qtTrId(m_clipboardStatusId.constData());
}
