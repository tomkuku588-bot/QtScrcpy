#include "lansession.h"
#include <QHostAddress>
#include <QRegularExpression>
#include <QTcpSocket>

LanSession::LanSession(QObject *parent) : QObject(parent)
{
    m_mdnsTimer.setInterval(3000);
    connect(&m_mdnsTimer, &QTimer::timeout, this, &LanSession::refreshMdns);
}

void LanSession::start(quint32 net, int prefix, quint16 port, int concurrency, int timeoutMs)
{
    if (m_retired || m_scanning || prefix < 22 || prefix > 32)
        return;
    m_hosts.clear();
    if (prefix == 32) {
        m_hosts << QHostAddress(net).toString();
    } else if (prefix == 31) {
        m_hosts << QHostAddress(net).toString() << QHostAddress(net + 1).toString();
    } else {
        const quint32 count = (1u << (32 - prefix)) - 2;
        for (quint32 i = 1; i <= count; ++i) {
            m_hosts << QHostAddress(net + i).toString();
        }
    }

    m_scanPort = port;
    m_total = m_hosts.size();
    m_scanning = true;
    m_mdnsTimer.start();
    refreshMdns();
    refreshDevices();

    const int lanes = qMin(concurrency, int(m_hosts.size()));
    for (int i = 0; i < lanes; ++i) {
        ScanLane *lane = new ScanLane(this);
        lane->socket = new QTcpSocket(lane);
        lane->timer = new QTimer(lane);
        lane->timer->setSingleShot(true);
        lane->timer->setInterval(timeoutMs);
        connect(lane->socket, &QTcpSocket::connected, this, [this, lane]() { laneResult(lane, true, false); });
        connect(lane->socket, &QTcpSocket::errorOccurred, this, [this, lane](QAbstractSocket::SocketError err) {
            // connection refused means the host is alive with the port closed,
            // no need to retry; other errors (timeout/unreachable) get one retry
            laneResult(lane, false, err != QAbstractSocket::ConnectionRefusedError);
        });
        // single callback path: laneResult() aborts the socket itself after
        // clearing current, so a synchronous error from abort() is ignored
        connect(lane->timer, &QTimer::timeout, this, [this, lane]() { laneResult(lane, false, true); });
        m_lanes.append(lane);
    }
    // Defer the kickoff to the event loop so startScan() finishes setup before
    // any probe callback can run. Snapshot the lanes: a synchronous completion
    // may clear m_lanes mid-loop, the snapshot keeps the pointers valid (they
    // are only deleteLater'd) and the m_scanning guard stops the loop.
    QTimer::singleShot(0, this, [this]() {
        const QVector<ScanLane *> snapshot = m_lanes;
        for (ScanLane *lane : snapshot) {
            if (!m_scanning) {
                break;
            }
            launchLane(lane);
        }
    });

    emit progress(0, m_total, 0);
}

void LanSession::launchLane(ScanLane *lane)
{
    if (!m_scanning) {
        return;
    }
    if (m_hostIdx >= m_hosts.size()) {
        for (ScanLane *other : m_lanes) {
            if (!other->current.isEmpty()) {
                return;
            }
        }
        // first pass done: retry failed hosts once (wifi power-save devices
        // often miss the first ARP/TCP probe)
        if (!m_retryHosts.isEmpty()) {
            m_hosts = m_retryHosts;
            m_retryHosts.clear();
            m_retried = true;
            m_hostIdx = 0;

            const QVector<ScanLane *> idleSnapshot = m_lanes;
            for (ScanLane *idle : idleSnapshot) {
                if (!m_scanning) {
                    break;
                }
                if (idle->current.isEmpty()) {
                    launchLane(idle);
                }
            }
            return;
        }
        stopScan(true);
        return;
    }
    lane->current = m_hosts.at(m_hostIdx++);
    // socket is idle here: fresh, or aborted by laneResult()/stopScan()
    lane->socket->connectToHost(lane->current, m_scanPort);
    lane->timer->start();
}

void LanSession::laneResult(ScanLane *lane, bool open, bool retryable)
{
    if (lane->current.isEmpty()) {
        return;
    }
    const QString ip = lane->current;
    // clear before abort(): abort() may synchronously emit errorOccurred and
    // the reentrant call must be ignored
    lane->current.clear();
    lane->timer->stop();
    lane->socket->abort();
    if (m_retried)
        ++m_rechecks;
    else
        ++m_scanned;
    if (open) {
        const QString addr = QString("%1:%2").arg(ip).arg(m_scanPort);
        emit candidate(addr, {}, "TCP", false);
    } else if (retryable && !m_retried) {
        m_retryHosts << ip;
    }
    emit progress(m_scanned, m_total, m_rechecks);
    launchLane(lane);
}

void LanSession::stopScan(bool finished)
{
    m_scanning = false;
    for (ScanLane *lane : m_lanes) {
        lane->timer->stop();
        lane->timer->disconnect(this);
        lane->socket->disconnect(this);
        lane->socket->abort();
        // deferred destruction: stopScan() can be reached from inside a lane's
        // signal handler, the lane must outlive the unwinding stack frames
        lane->deleteLater();
    }
    m_lanes.clear();

    m_mdnsTimer.stop();
    if (finished) {
        refreshMdns();
        maybeFinish();
    }
}

void LanSession::cancel()
{
    if (m_retired)
        return;
    m_retired = true;
    stopScan(false);
    for (auto cmd : { m_mdns, m_devices }) {
        if (cmd) {
            cmd->disconnect(this);
            cmd->cancel();
        }
    }
}

void LanSession::maybeFinish()
{
    if (!m_retired && !m_scanning && !m_mdns && !m_devices) {
        m_retired = true;
        emit finished();
    }
}

void LanSession::refreshMdns()
{
    if (m_retired || m_mdns)
        return;
    m_mdns = new ToolCommand(this);
    connect(m_mdns, &ToolCommand::completed, this, [this](ToolCommand::Outcome outcome) {
        auto cmd = m_mdns;
        m_mdns = nullptr;
        cmd->deleteLater();
        if (outcome == ToolCommand::Success) {
            const auto out = cmd->output();
            // service types: _adb._tcp (classic network adb), _adb-tls-connect._tcp and
            // _adb-tls-pairing._tcp (Android 11+ wireless debugging)
            QRegularExpression re("(\\S+)\\s+(_adb(?:-tls-(?:connect|pairing))?\\._tcp)\\s+(\\d{1,3}(?:\\.\\d{1,3}){3}:\\d+)");
            QRegularExpressionMatchIterator it = re.globalMatch(out);
            while (it.hasNext()) {
                QRegularExpressionMatch match = it.next();
                const QString name = match.captured(1);
                const bool pairing = match.captured(2).contains("pairing");
                const QString addr = match.captured(3);

                emit candidate(addr, name, "mDNS", pairing);
            }
        } else {
            emit warning(tr("mDNS unavailable: %1").arg(cmd->detail().left(120)));
        }
        maybeFinish();
    });
    m_mdns->start({}, { "mdns", "services" }, 5000);
}

void LanSession::refreshDevices()
{
    m_devices = new ToolCommand(this);
    connect(m_devices, &ToolCommand::completed, this, [this](ToolCommand::Outcome outcome) {
        auto cmd = m_devices;
        m_devices = nullptr;
        cmd->deleteLater();
        if (outcome == ToolCommand::Success) {
            const auto out = cmd->output();
            // wifi devices already connected through adb: ip:port followed by "device"
            QRegularExpression re("(\\d{1,3}(?:\\.\\d{1,3}){3}:\\d+)\\s+device");
            QRegularExpressionMatchIterator it = re.globalMatch(out);
            while (it.hasNext()) {
                const QString addr = it.next().captured(1);

                emit candidate(addr, {}, "ADB", false);
            }
        } else {
            emit warning(tr("Unable to refresh connected devices"));
        }
        maybeFinish();
    });
    m_devices->start({}, { "devices" }, 5000);
}
