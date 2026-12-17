// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "session.h"
#include <QMap>

class ConnectionManager : public QObject {
    Q_OBJECT
public:
    explicit ConnectionManager(QObject *parent = nullptr);
    ~ConnectionManager() override;
    Session *addDevice(const QString &id);
    bool canRemoveDevice(const QString &id) const;
    bool removeDevice(const QString &id);
    Session *session(const QString &id) const;
    Session::State state(const QString &id) const;
    QString activeUhidTarget(const QString &id) const;
    QString status(const QString &id) const;
    bool hasFailure(const QString &id) const;
    bool busy() const;
    bool settled() const;
    bool hasBleProvider() const;
    int activeBleSessions() const;
    int reservedBleSessions() const;
    bool hasSingleDeviceBle() const;
    bool canAttachBle(const QString &id) const;
    QStringList startingBleSessions() const;
    const char *bleProviderStatusId() const;
    DeskflowServer::State serverState() const { return m_server.state(); }
    bool start(const QString &id, const ConnectionOptions &options);
    bool attachBle(const QString &id, const ConnectionOptions &options);
    bool bindBleDiscovery(const QString &sourceId, const QString &deviceId);
    void stop(const QString &id);
    void stopAll();
    void stopBle();
    void shutdown();
signals:
    void changed(const QString &id);
    void log(const QString &id, const QString &message);
    void usbAttached(const QString &id, const QString &serial);
    void displaySizeChanged(const QString &id, const QSize &size);
    void bleIdentityDetected(const QString &id, const QString &identity, const QString &name);
private:
    struct Entry {
        Session *session = nullptr;
        ConnectionOptions options;
        bool pending = false;
        bool waitingForBleAttach = false;
        QString errorId, errorDetail;
    };
    void launchPending();
    void configureWaitingBle();
    void connectSession(Session *session, const QString &id);
    void update(const QString &id);
    void finishWindowsBleStop();
    bool reject(const QString &id, const char *message);
    QMap<QString, Entry> m_devices;
    std::shared_ptr<BleStartupCoordinator> m_bleStartup = std::make_shared<BleStartupCoordinator>();
    DeskflowServer m_server;
    ConnectionOptions m_shared;
    bool m_shutdown = false;
    QProcess m_windowsBleService;
    QTimer m_windowsBleDeadline;
    QString m_windowsBleToken, m_windowsBleProgram;
    QByteArray m_windowsBleEvents;
    bool m_windowsBleReady = false, m_windowsBleStopping = false;
};
