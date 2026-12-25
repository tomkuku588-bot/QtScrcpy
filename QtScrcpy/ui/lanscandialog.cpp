#include <QCloseEvent>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHostAddress>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkInterface>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QTcpSocket>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include "lanscandialog.h"

LanScanDialog::LanScanDialog(QWidget *parent) : QDialog(parent)
{
    initUi();

    m_mdnsTimer = new QTimer(this);
    m_mdnsTimer->setInterval(3000);
    connect(m_mdnsTimer, &QTimer::timeout, this, &LanScanDialog::refreshMdns);

    connect(&m_mdnsAdb, &qsc::AdbProcess::adbProcessResult, this, &LanScanDialog::onMdnsResult);
    connect(&m_connectAdb, &qsc::AdbProcess::adbProcessResult, this, &LanScanDialog::onConnectResult);
    connect(&m_pairAdb, &qsc::AdbProcess::adbProcessResult, this, &LanScanDialog::onPairResult);
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *) { updateButtons(); });
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        QTableWidgetItem *item = m_table->item(row, 3);
        if (item) {
            onTableDoubleClicked(item);
        }
    });
}

LanScanDialog::~LanScanDialog()
{
    stopScan(false);
}

void LanScanDialog::initUi()
{
    setWindowTitle(tr("LAN Scan"));
    resize(720, 520);

    QVBoxLayout *mainLayout = new QVBoxLayout(this);

    QHBoxLayout *row1 = new QHBoxLayout();
    row1->addWidget(new QLabel(tr("Subnet:"), this));
    m_subnetBox = new QComboBox(this);
    m_subnetBox->setEditable(true);
    m_subnetBox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    row1->addWidget(m_subnetBox, 1);
    row1->addWidget(new QLabel(tr("Port:"), this));
    m_portSpin = new QSpinBox(this);
    m_portSpin->setRange(1, 65535);
    m_portSpin->setValue(5555);
    row1->addWidget(m_portSpin);
    mainLayout->addLayout(row1);

    QHBoxLayout *row2 = new QHBoxLayout();
    row2->addWidget(new QLabel(tr("Timeout (ms):"), this));
    m_timeoutSpin = new QSpinBox(this);
    m_timeoutSpin->setRange(100, 5000);
    m_timeoutSpin->setSingleStep(100);
    m_timeoutSpin->setValue(500);
    row2->addWidget(m_timeoutSpin);
    row2->addWidget(new QLabel(tr("Concurrency:"), this));
    m_concurrencySpin = new QSpinBox(this);
    m_concurrencySpin->setRange(1, 256);
    m_concurrencySpin->setValue(64);
    row2->addWidget(m_concurrencySpin);
    row2->addStretch();
    m_scanBtn = new QPushButton(tr("Start Scan"), this);
    row2->addWidget(m_scanBtn);
    mainLayout->addLayout(row2);

    m_table = new QTableWidget(0, 6, this);
    QStringList headers;
    headers << "" << tr("Source") << tr("Name") << tr("Address") << tr("Type") << tr("Status");
    m_table->setHorizontalHeaderLabels(headers);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->verticalHeader()->setVisible(false);
    QHeaderView *header = m_table->horizontalHeader();
    header->setSectionResizeMode(0, QHeaderView::Fixed);
    m_table->setColumnWidth(0, 28);
    header->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(2, QHeaderView::Interactive);
    m_table->setColumnWidth(2, 190);
    header->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(5, QHeaderView::Stretch);
    mainLayout->addWidget(m_table, 1);

    QHBoxLayout *progressRow = new QHBoxLayout();
    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 1);
    m_progress->setValue(0);
    m_progress->setFormat("%v/%m");
    m_summaryLabel = new QLabel(tr("Click Start Scan to discover devices."), this);
    progressRow->addWidget(m_progress, 1);
    progressRow->addWidget(m_summaryLabel, 1);
    mainLayout->addLayout(progressRow);

    QHBoxLayout *btnRow = new QHBoxLayout();
    m_connectSelBtn = new QPushButton(tr("Connect Selected"), this);
    m_connectAllBtn = new QPushButton(tr("Connect All"), this);
    m_pairBtn = new QPushButton(tr("Pair"), this);
    btnRow->addWidget(m_connectSelBtn);
    btnRow->addWidget(m_connectAllBtn);
    btnRow->addWidget(m_pairBtn);
    btnRow->addStretch();
    mainLayout->addLayout(btnRow);

    connect(m_scanBtn, &QPushButton::clicked, this, &LanScanDialog::onStartStopScan);
    connect(m_connectSelBtn, &QPushButton::clicked, this, &LanScanDialog::onConnectSelected);
    connect(m_connectAllBtn, &QPushButton::clicked, this, &LanScanDialog::onConnectAll);
    connect(m_pairBtn, &QPushButton::clicked, this, &LanScanDialog::onPair);

    updateButtons();
}

void LanScanDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    detectSubnets();
}

void LanScanDialog::closeEvent(QCloseEvent *event)
{
    if (scanningActive()) {
        stopScan(false);
        m_mdnsActive = false;
        m_mdnsTimer->stop();
    }
    event->accept();
}

void LanScanDialog::detectSubnets()
{
    const QString prev = m_subnetBox->currentText();
    m_subnetBox->clear();
    QStringList seen;
    const QList<QNetworkInterface> interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &iface : interfaces) {
        QNetworkInterface::InterfaceFlags flags = iface.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::IsRunning)
            || (flags & QNetworkInterface::IsLoopBack)) {
            continue;
        }
        const QList<QNetworkAddressEntry> entries = iface.addressEntries();
        for (const QNetworkAddressEntry &entry : entries) {
            const QHostAddress ip = entry.ip();
            if (ip.protocol() != QAbstractSocket::IPv4Protocol || ip.isLoopback()) {
                continue;
            }
            const quint32 ip4 = ip.toIPv4Address();
            if ((ip4 & 0xFFFF0000u) == 0xA9FE0000u) {
                continue; // link-local
            }
            const QHostAddress mask = entry.netmask();
            int prefix = mask.isNull() ? 24 : qPopulationCount(mask.toIPv4Address());
            if (prefix < 8) {
                prefix = 24;
            }
            const quint32 net = ip4 & (0xFFFFFFFFu << (32 - prefix));
            const QString cidr = QHostAddress(net).toString() + "/" + QString::number(prefix);
            if (seen.contains(cidr)) {
                continue;
            }
            seen << cidr;
            m_subnetBox->addItem(cidr + "  (" + iface.humanReadableName() + ")", cidr);
        }
    }
    if (!prev.isEmpty()) {
        int idx = m_subnetBox->findText(prev);
        if (idx >= 0) {
            m_subnetBox->setCurrentIndex(idx);
        } else {
            m_subnetBox->setEditText(prev);
        }
    }
}

bool LanScanDialog::scanningActive() const
{
    return m_scanning || m_mdnsActive;
}

void LanScanDialog::onStartStopScan()
{
    if (scanningActive()) {
        stopScan(false);
        m_mdnsActive = false;
        m_mdnsTimer->stop();
        m_summaryLabel->setText(tr("Stopped."));
        updateButtons();
        return;
    }
    startScan();
}

void LanScanDialog::startScan()
{
    const QString cidr = m_subnetBox->currentText().section(' ', 0, 0).trimmed();
    QPair<QHostAddress, int> subnet = QHostAddress::parseSubnet(cidr);
    if (subnet.second < 0 || subnet.first.protocol() != QAbstractSocket::IPv4Protocol) {
        QMessageBox::information(this, tr("LAN Scan"), tr("Invalid subnet: %1").arg(cidr));
        return;
    }
    const int prefix = subnet.second;
    if (prefix < 22) {
        QMessageBox::information(this, tr("LAN Scan"),
            tr("Subnet too large (more than %1 hosts). Use /22 or smaller.").arg(1022));
        return;
    }
    const quint32 net = subnet.first.toIPv4Address();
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

    m_scanPort = static_cast<quint16>(m_portSpin->value());
    m_hostIdx = 0;
    m_scanned = 0;
    m_found = 0;
    m_progress->setRange(0, m_hosts.size());
    m_progress->setValue(0);
    m_scanning = true;

    const int lanes = qMin(m_concurrencySpin->value(), m_hosts.size());
    for (int i = 0; i < lanes; ++i) {
        ScanLane *lane = new ScanLane();
        lane->socket = new QTcpSocket(this);
        lane->timer = new QTimer(this);
        lane->timer->setSingleShot(true);
        lane->timer->setInterval(m_timeoutSpin->value());
        connect(lane->socket, &QTcpSocket::connected, this, [this, lane]() { laneResult(lane, true); });
        connect(lane->socket, &QTcpSocket::errorOccurred, this, [this, lane](QAbstractSocket::SocketError) {
            laneResult(lane, false);
        });
        connect(lane->timer, &QTimer::timeout, this, [this, lane]() {
            lane->socket->abort();
            laneResult(lane, false);
        });
        m_lanes.append(lane);
        launchLane(lane);
    }

    m_mdnsActive = true;
    m_mdnsErrorShown = false;
    refreshMdns();
    m_mdnsTimer->start();

    updateButtons();
    updateScanProgress();
}

void LanScanDialog::launchLane(ScanLane *lane)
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
        stopScan(true);
        return;
    }
    lane->current = m_hosts.at(m_hostIdx++);
    lane->socket->abort();
    lane->socket->connectToHost(lane->current, m_scanPort);
    lane->timer->start();
}

void LanScanDialog::laneResult(ScanLane *lane, bool open)
{
    if (lane->current.isEmpty()) {
        return;
    }
    const QString ip = lane->current;
    lane->current.clear();
    lane->timer->stop();
    lane->socket->abort();
    ++m_scanned;
    if (open) {
        const QString addr = QString("%1:%2").arg(ip).arg(m_scanPort);
        if (addCandidate(addr, "", tr("Scan"), false) >= 0) {
            ++m_found;
        }
    }
    updateScanProgress();
    launchLane(lane);
}

void LanScanDialog::stopScan(bool finished)
{
    m_scanning = false;
    for (ScanLane *lane : m_lanes) {
        lane->timer->stop();
        lane->timer->disconnect(this);
        lane->socket->disconnect(this);
        lane->socket->abort();
        lane->socket->deleteLater();
        lane->timer->deleteLater();
        delete lane;
    }
    m_lanes.clear();
    if (finished) {
        m_summaryLabel->setText(tr("Scan done: %1 hosts scanned, %2 found.").arg(m_scanned).arg(m_found));
    }
    updateButtons();
}

void LanScanDialog::refreshMdns()
{
    if (m_mdnsAdb.isRuning()) {
        return;
    }
    m_mdnsAdb.execute("", QStringList() << "mdns" << "services");
}

void LanScanDialog::onMdnsResult(qsc::AdbProcess::ADB_EXEC_RESULT result)
{
    if (result == qsc::AdbProcess::AER_SUCCESS_START) {
        return;
    }
    if (result != qsc::AdbProcess::AER_SUCCESS_EXEC) {
        if (!m_mdnsErrorShown) {
            m_mdnsErrorShown = true;
            QString err = m_mdnsAdb.getErrorOut().trimmed();
            if (err.isEmpty()) {
                err = m_mdnsAdb.getStdOut().trimmed();
            }
            m_summaryLabel->setText(tr("mDNS unavailable: %1").arg(err.left(120)));
        }
        return;
    }
    const QString out = m_mdnsAdb.getStdOut();
    // service types: _adb._tcp (classic network adb), _adb-tls-connect._tcp and
    // _adb-tls-pairing._tcp (Android 11+ wireless debugging)
    QRegularExpression re("(\\S+)\\s+(_adb(?:-tls-(?:connect|pairing))?\\._tcp)\\s+(\\d{1,3}(?:\\.\\d{1,3}){3}:\\d+)");
    QRegularExpressionMatchIterator it = re.globalMatch(out);
    while (it.hasNext()) {
        QRegularExpressionMatch match = it.next();
        const QString name = match.captured(1);
        const bool pairing = match.captured(2).contains("pairing");
        const QString addr = match.captured(3);
        if (addCandidate(addr, name, "mDNS", pairing) >= 0) {
            ++m_found;
        }
    }
    updateScanProgress();
}

int LanScanDialog::addCandidate(const QString &addr, const QString &name, const QString &source, bool pairing)
{
    if (m_addrRow.contains(addr)) {
        const int row = m_addrRow.value(addr);
        if (!name.isEmpty()) {
            m_table->item(row, 2)->setText(name);
            m_table->item(row, 1)->setText(source);
        }
        return -1;
    }
    const int row = m_table->rowCount();
    m_table->insertRow(row);
    QTableWidgetItem *checkItem = new QTableWidgetItem();
    checkItem->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    checkItem->setCheckState(pairing ? Qt::Unchecked : Qt::Checked);
    m_table->setItem(row, 0, checkItem);
    m_table->setItem(row, 1, new QTableWidgetItem(source));
    m_table->setItem(row, 2, new QTableWidgetItem(name));
    QTableWidgetItem *addrItem = new QTableWidgetItem(addr);
    addrItem->setData(Qt::UserRole, pairing);
    m_table->setItem(row, 3, addrItem);
    m_table->setItem(row, 4, new QTableWidgetItem(pairing ? tr("Pairing") : tr("Connect")));
    m_table->setItem(row, 5, new QTableWidgetItem());
    setRowStatus(row, tr("Found"), 0);
    m_addrRow.insert(addr, row);
    updateButtons();
    return row;
}

void LanScanDialog::setRowStatus(int row, const QString &status, int kind)
{
    QTableWidgetItem *item = m_table->item(row, 5);
    if (!item) {
        return;
    }
    item->setText(status);
    QColor color(128, 128, 128);
    if (kind > 0) {
        color = QColor(0, 130, 0);
    } else if (kind < 0) {
        color = QColor(200, 0, 0);
    }
    item->setForeground(color);
}

QStringList LanScanDialog::checkedConnectAddrs() const
{
    QStringList addrs;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        QTableWidgetItem *checkItem = m_table->item(row, 0);
        QTableWidgetItem *addrItem = m_table->item(row, 3);
        if (checkItem && addrItem && checkItem->checkState() == Qt::Checked && !addrItem->data(Qt::UserRole).toBool()) {
            addrs << addrItem->text();
        }
    }
    return addrs;
}

QStringList LanScanDialog::allConnectAddrs() const
{
    QStringList addrs;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        QTableWidgetItem *addrItem = m_table->item(row, 3);
        if (addrItem && !addrItem->data(Qt::UserRole).toBool()) {
            addrs << addrItem->text();
        }
    }
    return addrs;
}

void LanScanDialog::onConnectSelected()
{
    startConnect(checkedConnectAddrs());
}

void LanScanDialog::onConnectAll()
{
    startConnect(allConnectAddrs());
}

void LanScanDialog::startConnect(const QStringList &addrs)
{
    if (m_connectBusy) {
        return;
    }
    if (addrs.isEmpty()) {
        QMessageBox::information(this, tr("LAN Scan"), tr("No device selected."));
        return;
    }
    for (const QString &addr : addrs) {
        m_connectQueue.enqueue(addr);
    }
    m_connectBusy = true;
    updateButtons();
    connectNext();
}

void LanScanDialog::connectNext()
{
    if (m_connectQueue.isEmpty()) {
        m_connectBusy = false;
        updateButtons();
        return;
    }
    m_currentConnect = m_connectQueue.dequeue();
    const int row = m_addrRow.value(m_currentConnect, -1);
    if (row >= 0) {
        setRowStatus(row, tr("Connecting..."), 0);
    }
    m_connectAdb.execute("", QStringList() << "connect" << m_currentConnect);
}

void LanScanDialog::onConnectResult(qsc::AdbProcess::ADB_EXEC_RESULT result)
{
    if (result == qsc::AdbProcess::AER_SUCCESS_START) {
        return;
    }
    const QString out = (m_connectAdb.getStdOut() + " " + m_connectAdb.getErrorOut()).trimmed();
    const bool ok = out.contains("connected to") || out.contains("already connected");
    const int row = m_addrRow.value(m_currentConnect, -1);
    if (row >= 0) {
        setRowStatus(row, ok ? tr("Connected") : tr("Failed"), ok ? 1 : -1);
        m_table->item(row, 5)->setToolTip(out);
    }
    if (ok) {
        emit deviceConnected(m_currentConnect);
    }
    connectNext();
}

void LanScanDialog::onPair()
{
    if (m_pairBusy) {
        return;
    }
    int pairRow = -1;
    const QModelIndexList selected = m_table->selectionModel()->selectedRows();
    for (const QModelIndex &index : selected) {
        QTableWidgetItem *addrItem = m_table->item(index.row(), 3);
        if (addrItem && addrItem->data(Qt::UserRole).toBool()) {
            pairRow = index.row();
            break;
        }
    }
    if (pairRow < 0) {
        QMessageBox::information(this, tr("LAN Scan"), tr("Select a pairing row first."));
        return;
    }
    const QString addr = m_table->item(pairRow, 3)->text();
    bool ok = false;
    const QString code = QInputDialog::getText(this, tr("Pair Device"),
        tr("Enter the 6-digit pairing code shown on the device:"), QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || code.isEmpty()) {
        return;
    }
    m_pairBusy = true;
    m_currentPair = addr;
    setRowStatus(pairRow, tr("Pairing..."), 0);
    updateButtons();
    m_pairAdb.execute("", QStringList() << "pair" << addr << code);
}

void LanScanDialog::onPairResult(qsc::AdbProcess::ADB_EXEC_RESULT result)
{
    if (result == qsc::AdbProcess::AER_SUCCESS_START) {
        return;
    }
    const QString out = (m_pairAdb.getStdOut() + " " + m_pairAdb.getErrorOut()).trimmed();
    const bool ok = out.contains("Successfully paired");
    const int row = m_addrRow.value(m_currentPair, -1);
    if (row >= 0) {
        setRowStatus(row, ok ? tr("Paired") : tr("Failed"), ok ? 1 : -1);
        m_table->item(row, 5)->setToolTip(out);
    }
    m_pairBusy = false;
    updateButtons();
}

void LanScanDialog::onTableDoubleClicked(QTableWidgetItem *item)
{
    QTableWidgetItem *addrItem = m_table->item(item->row(), 3);
    if (!addrItem || addrItem->data(Qt::UserRole).toBool()) {
        return;
    }
    const QString addr = addrItem->text();
    const QString ip = addr.section(':', 0, 0);
    const QString port = addr.section(':', 1, 1);
    emit addressChosen(ip, port);
}

void LanScanDialog::updateButtons()
{
    const bool active = scanningActive();
    m_scanBtn->setText(active ? tr("Stop") : tr("Start Scan"));
    m_subnetBox->setEnabled(!m_scanning);
    m_portSpin->setEnabled(!m_scanning);
    m_timeoutSpin->setEnabled(!m_scanning);
    m_concurrencySpin->setEnabled(!m_scanning);
    m_connectSelBtn->setEnabled(!m_connectBusy && !checkedConnectAddrs().isEmpty());
    m_connectAllBtn->setEnabled(!m_connectBusy && !allConnectAddrs().isEmpty());
    bool hasPairing = false;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        QTableWidgetItem *addrItem = m_table->item(row, 3);
        if (addrItem && addrItem->data(Qt::UserRole).toBool()) {
            hasPairing = true;
            break;
        }
    }
    m_pairBtn->setEnabled(!m_pairBusy && hasPairing);
}

void LanScanDialog::updateScanProgress()
{
    m_progress->setValue(m_scanned);
    if (m_scanning) {
        m_summaryLabel->setText(tr("Scanning: %1/%2, found %3").arg(m_scanned).arg(m_hosts.size()).arg(m_found));
    }
}