#pragma once
#include "toolcommand.h"
#include <QVector>
class QTcpSocket;

// One instance per accepted scan. Cancel disconnects all producers before the
// session is retired. The view never retains a socket or a process.
class LanSession : public QObject
{
    Q_OBJECT
public:
    explicit LanSession(QObject *parent);
    void start(quint32 net, int prefix, quint16 port, int concurrency, int timeoutMs);
    void cancel();

signals:
    void candidate(const QString &addr, const QString &name, const QString &source, bool pairing);
    void progress(int checked, int total, int rechecks);
    void warning(const QString &error);
    void finished();

private:
    struct ScanLane : QObject
    {
        explicit ScanLane(QObject *parent = nullptr) : QObject(parent) {}
        QTcpSocket *socket = nullptr;
        QTimer *timer = nullptr;
        QString current; // ip currently being probed, empty when idle
    };

    void launchLane(ScanLane *lane);
    void laneResult(ScanLane *lane, bool open, bool retryable);
    void stopScan(bool finished);
    void refreshMdns();
    void refreshDevices();
    void maybeFinish();

    // tcp scan
    QVector<ScanLane *> m_lanes;
    QStringList m_hosts;
    QStringList m_retryHosts; // failed hosts retried once after the first pass
    bool m_retried = false;
    int m_hostIdx = 0;
    int m_scanned = 0;
    int m_total = 0;
    int m_rechecks = 0;
    bool m_scanning = false;
    quint16 m_scanPort = 5555;

    bool m_retired = false;
    QTimer m_mdnsTimer;
    ToolCommand *m_mdns = nullptr;
    ToolCommand *m_devices = nullptr;
};
