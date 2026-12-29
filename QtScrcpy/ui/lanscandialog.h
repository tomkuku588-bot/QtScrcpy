#ifndef LANSCANDIALOG_H
#define LANSCANDIALOG_H

#include <QDialog>
#include <QHash>
#include <QQueue>
#include <QStringList>
#include <QVector>

#include "lansession.h"
class QLineEdit;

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
// services receive the pairing code over standard input.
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

    void reject() override;
private slots:
    void onStartStopScan();
    void stop();
    void clearResults();
    void attachSession(LanSession *session);

private:
    enum Status
    {
        Unverified,
        Available,
        Connected,
        Pairing,
        Paired,
        Busy,
        Failed
    };
    struct Endpoint
    {
        QString address;
        QString name;
        QStringList sources;
        bool pairing = false;
        Status status = Unverified;
    };
    void initUi();
    bool confirmConnection(const QString &text);
    void detectSubnets();
    void startScan();
    void addCandidate(const QString &addr, const QString &name, const QString &source, bool pairing);
    void updateRow(int row);
    void updateButtons();
    void applyFilter();
    void showSummary();
    void rowAction(int row);
    QStringList eligible(bool selected) const;
    void startConnect(const QStringList &addresses);
    void connectNext();
    void pair(int row);
    void refreshConnected();
    void chooseAddress(int row);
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
    QProgressBar *m_progress = nullptr;
    QLabel *m_summaryLabel = nullptr;

    QPushButton *m_clear;
    QLabel *m_warning;
    QComboBox *m_filter;
    QLineEdit *m_search;
    LanSession *m_session = nullptr;
    ToolCommand *m_command = nullptr;
    QQueue<QString> m_queue;
    QVector<Endpoint> m_entries;
    QHash<QString, int> m_rows;
    int m_checked = 0;
    int m_total = 0;
    int m_rechecks = 0;
    bool m_stopped = false;
};

#endif
