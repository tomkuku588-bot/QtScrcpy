#ifndef LANSCANDIALOG_H
#define LANSCANDIALOG_H

#include <QDialog>
#include <QHash>
#include <QQueue>
#include <QStringList>
#include <QVector>

#include "adbprocess.h"

class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTableWidgetItem;
class QTcpSocket;
class QTimer;

// LAN scan dialog: discover adb-connectable Android devices on the local
// network through two channels:
//  1. mDNS (Android 11+ wireless debugging) via "adb mdns services"
//  2. async TCP port scan of the local subnet (classic adb tcpip 5555)
// Found candidates can be connected with one click ("adb connect"), pairing
// services are handled with "adb pair <addr> <code>".
class LanScanDialog : public QDialog
{
    Q_OBJECT

public:
    explicit LanScanDialog(QWidget *parent = nullptr);
    ~LanScanDialog();

signals:
    void deviceConnected(const QString &addr);
    void addressChosen(const QString &ip, const QString &port);

protected:
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;

private slots:
    void onStartStopScan();
    void onConnectSelected();
    void onConnectAll();
    void onPair();
    void onTableDoubleClicked(QTableWidgetItem *item);

private:
    // QObject so lanes can be destroyed with deleteLater(): stopScan() may be
    // reached from inside a socket/timer signal handler, and a synchronous
    // delete there would free the lane whose lambda is still on the stack.
    struct ScanLane : QObject
    {
        explicit ScanLane(QObject *parent = nullptr) : QObject(parent) {}
        QTcpSocket *socket = nullptr;
        QTimer *timer = nullptr;
        QString current; // ip currently being probed, empty when idle
    };

    void initUi();
    void detectSubnets();
    void startScan();
    void stopScan(bool finished);
    void launchLane(ScanLane *lane);
    void laneResult(ScanLane *lane, bool open, bool retryable);
    void refreshMdns();
    void onMdnsResult(qsc::AdbProcess::ADB_EXEC_RESULT result);
    void onDevicesResult(qsc::AdbProcess::ADB_EXEC_RESULT result);
    int addCandidate(const QString &addr, const QString &name, const QString &source, bool pairing);
    void setRowStatus(int row, const QString &status, int kind); // 0 neutral, 1 ok, -1 fail
    QStringList checkedConnectAddrs() const;
    QStringList allConnectAddrs() const;
    void startConnect(const QStringList &addrs);
    void connectNext();
    void onConnectResult(qsc::AdbProcess::ADB_EXEC_RESULT result);
    void onPairResult(qsc::AdbProcess::ADB_EXEC_RESULT result);
    void updateButtons();
    void updateScanProgress();
    bool scanningActive() const;

    // settings
    QComboBox *m_subnetBox = nullptr;
    QSpinBox *m_portSpin = nullptr;
    QSpinBox *m_timeoutSpin = nullptr;
    QSpinBox *m_concurrencySpin = nullptr;
    QPushButton *m_scanBtn = nullptr;
    // results
    QTableWidget *m_table = nullptr;
    QPushButton *m_connectSelBtn = nullptr;
    QPushButton *m_connectAllBtn = nullptr;
    QPushButton *m_pairBtn = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_summaryLabel = nullptr;

    // tcp scan
    QVector<ScanLane *> m_lanes;
    QStringList m_hosts;
    QStringList m_retryHosts; // failed hosts retried once after the first pass
    bool m_retried = false;
    int m_hostIdx = 0;
    int m_scanned = 0;
    int m_total = 0;
    int m_found = 0;
    bool m_scanning = false;
    quint16 m_scanPort = 5555;

    // mdns
    qsc::AdbProcess m_mdnsAdb;
    qsc::AdbProcess m_devicesAdb; // seed results with already-connected wifi devices
    QTimer *m_mdnsTimer = nullptr;
    bool m_mdnsActive = false;
    bool m_mdnsErrorShown = false;

    // connect / pair
    qsc::AdbProcess m_connectAdb;
    qsc::AdbProcess m_pairAdb;
    QQueue<QString> m_connectQueue;
    QString m_currentConnect;
    QString m_currentPair;
    bool m_connectBusy = false;
    bool m_pairBusy = false;

    QHash<QString, int> m_addrRow; // addr -> table row
};

#endif // LANSCANDIALOG_H