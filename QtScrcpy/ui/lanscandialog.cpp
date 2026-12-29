#include <QCloseEvent>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHostAddress>
#include <QLabel>
#include <QLineEdit>
#include "toolprompt.h"
#include <QNetworkInterface>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include "lanscandialog.h"

#include <QDialogButtonBox>
#include <QRegularExpressionValidator>
#include <QSignalBlocker>
#include <QTextDocument>

LanScanDialog::LanScanDialog(QWidget *parent) : QDialog(parent)
{
    initUi();
}

LanScanDialog::~LanScanDialog()
{
    stop();
}

void LanScanDialog::initUi()
{
    setWindowTitle(tr("LAN Scan"));
    resize(875, 530);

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
    m_timeoutSpin->setValue(1000);
    row2->addWidget(m_timeoutSpin);
    row2->addWidget(new QLabel(tr("Concurrency:"), this));
    m_concurrencySpin = new QSpinBox(this);
    m_concurrencySpin->setRange(1, 256);
    m_concurrencySpin->setValue(64);
    row2->addWidget(m_concurrencySpin);
    row2->addStretch();
    m_scanBtn = new QPushButton(tr("Start Scan"), this);

    m_scanBtn->setObjectName("startScan");
    row1->addWidget(m_scanBtn);
    auto advanced = new QPushButton(tr("Advanced"));
    advanced->setObjectName("advancedOptions");
    advanced->setCheckable(true);
    auto options = new QWidget;
    row2->setContentsMargins(0, 0, 0, 0);
    options->setLayout(row2);
    options->hide();
    mainLayout->addWidget(options);
    connect(advanced, &QPushButton::toggled, options, &QWidget::setVisible);
    auto filters = new QHBoxLayout;
    filters->setSpacing(8);
    m_filter = new QComboBox;
    m_filter->addItem(tr("All"), -1);
    m_filter->addItem(tr("Connected"), Connected);
    m_filter->addItem(tr("Ready to connect"), Available);
    m_filter->addItem(tr("Pairing"), Pairing);
    m_filter->addItem(tr("Unverified"), Unverified);
    m_filter->addItem(tr("Failed"), Failed);
    m_filter->addItem(tr("Paired"), Paired);
    m_search = new QLineEdit;
    m_search->setClearButtonEnabled(true);
    m_search->setPlaceholderText(tr("Search device or address"));
    filters->addWidget(m_filter);
    filters->addWidget(m_search, 1);
    filters->addWidget(advanced);
    mainLayout->addLayout(filters);
    const int actionWidth = qMax(m_scanBtn->sizeHint().width(), advanced->sizeHint().width());
    advanced->setMinimumWidth(actionWidth);
    m_scanBtn->setMinimumWidth(actionWidth);
    m_table = new QTableWidget(0, 7, this);
    QStringList headers;
    headers << "" << tr("Source") << tr("Name") << tr("Address") << tr("Type") << tr("Status") << tr("Action");
    m_table->setHorizontalHeaderLabels(headers);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->verticalHeader()->setVisible(false);
    QHeaderView *header = m_table->horizontalHeader();
    header->setSectionResizeMode(0, QHeaderView::Fixed);
    m_table->setColumnWidth(0, 42);
    header->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(2, QHeaderView::Interactive);
    m_table->setColumnWidth(2, 190);
    header->setSectionResizeMode(3, QHeaderView::Interactive);
    m_table->setColumnWidth(3, 166);
    header->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(5, QHeaderView::Stretch);
    header->setSectionResizeMode(6, QHeaderView::Fixed);
    m_table->setColumnWidth(6, 116);
    m_table->verticalHeader()->setDefaultSectionSize(34);
    m_table->setObjectName("endpoints");
    mainLayout->addWidget(m_table, 1);
    m_warning = new QLabel;
    m_warning->setObjectName("warning");
    m_warning->setTextFormat(Qt::PlainText);
    m_warning->setWordWrap(true);
    m_warning->hide();
    mainLayout->addWidget(m_warning);

    QHBoxLayout *progressRow = new QHBoxLayout();
    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 1);
    m_progress->setValue(0);
    m_progress->setFormat("%v/%m");
    m_summaryLabel = new QLabel(tr("Click Start Scan to discover devices."), this);
    progressRow->addWidget(m_progress, 1);
    progressRow->addWidget(m_summaryLabel, 1);
    mainLayout->addLayout(progressRow);

    m_summaryLabel->setWordWrap(true);
    m_summaryLabel->setTextFormat(Qt::PlainText);
    auto btnRow = new QHBoxLayout;
    m_clear = new QPushButton(tr("Clear results"));
    m_connectSelBtn = new QPushButton;
    m_connectSelBtn->setObjectName("connectSelected");
    m_connectAllBtn = new QPushButton(tr("Connect all visible"));
    btnRow->addWidget(m_clear);
    btnRow->addStretch();
    btnRow->addWidget(m_connectSelBtn);
    btnRow->addWidget(m_connectAllBtn);
    mainLayout->addLayout(btnRow);
    connect(m_clear, &QPushButton::clicked, this, &LanScanDialog::clearResults);
    connect(m_filter, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &LanScanDialog::applyFilter);
    connect(m_search, &QLineEdit::textChanged, this, &LanScanDialog::applyFilter);
    connect(m_table, &QTableWidget::itemChanged, this, &LanScanDialog::updateButtons);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int col) {
        if (col > 0 && col < 6)
            chooseAddress(row);
    });
    connect(m_scanBtn, &QPushButton::clicked, this, &LanScanDialog::onStartStopScan);
    connect(m_connectSelBtn, &QPushButton::clicked, this, [this]() { startConnect(eligible(true)); });
    connect(m_connectAllBtn, &QPushButton::clicked, this, [this]() {
        const auto addrs = eligible(false);
        if (!addrs.isEmpty() && confirmConnection(tr("Connect to %1 visible address(es).").arg(addrs.size())))
            startConnect(addrs);
    });
    for (auto b : findChildren<QPushButton *>())
        b->setAutoDefault(false);
    // consistent spacing and readable table (match batch tool polish)
    mainLayout->setSpacing(8);
    mainLayout->setContentsMargins(12, 12, 12, 12);
    row1->setSpacing(8);
    row2->setSpacing(8);
    progressRow->setSpacing(8);
    btnRow->setSpacing(8);
    m_table->setAlternatingRowColors(true);
    m_progress->setFormat(tr("Ready"));

    updateButtons();
}

bool LanScanDialog::confirmConnection(const QString &text)
{
    return ToolPrompt::show(this, tr("LAN Scan"), text, tr("Connect device")) == ToolPrompt::Primary;
}

void LanScanDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    detectSubnets();
}

void LanScanDialog::reject()
{
    close();
}

void LanScanDialog::closeEvent(QCloseEvent *event)
{
    stop();
    event->accept();
}

void LanScanDialog::detectSubnets()
{
    const QString prev = m_subnetBox->currentText();
    m_subnetBox->clear();
    QStringList seen;
    int wirelessIdx = -1;
    const QList<QNetworkInterface> interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &iface : interfaces) {
        QNetworkInterface::InterfaceFlags flags = iface.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::IsRunning) || (flags & QNetworkInterface::IsLoopBack)) {
            continue;
        }
        // prefer the Wi-Fi/WLAN interface as the default scan subnet
        const QString ifname = iface.humanReadableName();
        const bool wireless = ifname.contains("WLAN", Qt::CaseInsensitive) || ifname.contains("Wi-Fi", Qt::CaseInsensitive)
                              || ifname.contains("WiFi", Qt::CaseInsensitive) || ifname.contains("Wireless", Qt::CaseInsensitive)
                              || ifname.contains(QStringLiteral("无线")) || iface.name().startsWith("wl", Qt::CaseInsensitive);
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
            m_subnetBox->addItem(cidr + "  (" + ifname + ")", cidr);
            if (wireless && wirelessIdx < 0) {
                wirelessIdx = m_subnetBox->count() - 1;
            }
        }
    }
    // keep the user's previous choice if still present, otherwise default to
    // the WLAN/Wi-Fi subnet, falling back to the first entry
    int target = prev.isEmpty() ? -1 : m_subnetBox->findText(prev);
    if (target < 0) {
        target = wirelessIdx;
    }
    if (target >= 0) {
        m_subnetBox->setCurrentIndex(target);
    } else if (!prev.isEmpty()) {
        m_subnetBox->setEditText(prev);
    }
}

void LanScanDialog::clearResults()
{
    if (m_session || m_command)
        return;
    QSignalBlocker guard(m_table);
    m_table->setRowCount(0);
    m_rows.clear();
    m_entries.clear();
    m_filter->setCurrentIndex(0);
    m_search->clear();
    m_warning->hide();
    m_progress->setRange(0, 1);
    m_progress->setFormat(tr("Ready"));
    m_progress->setValue(0);
    m_summaryLabel->setText(tr("Click Start Scan to discover devices."));
    m_checked = m_total = m_rechecks = 0;
    m_stopped = false;
    updateButtons();
}

void LanScanDialog::stop()
{
    if (m_session) {
        m_session->disconnect(this);
        m_session->cancel();
        m_session->deleteLater();
        m_session = nullptr;
        m_stopped = true;
    }
    m_queue.clear();
    if (m_command) {
        m_command->disconnect(this);
        m_command->cancel();
        m_command->deleteLater();
        m_command = nullptr;
        for (int i = 0; i < m_entries.size(); ++i) {
            if (m_entries[i].status == Busy) {
                m_entries[i].status = Failed;
                updateRow(i);
            }
        }
        m_stopped = true;
    }
    showSummary();
    updateButtons();
}

void LanScanDialog::onStartStopScan()
{
    if (m_session || m_command)
        stop();
    else
        startScan();
}

void LanScanDialog::startScan()
{
    const QString cidr = m_subnetBox->currentText().section(' ', 0, 0).trimmed();
    QPair<QHostAddress, int> subnet = QHostAddress::parseSubnet(cidr);
    if (subnet.second < 0 || subnet.first.protocol() != QAbstractSocket::IPv4Protocol) {
        ToolPrompt::show(this, tr("LAN Scan"), tr("Invalid subnet: %1").arg(cidr));
        return;
    }
    const int prefix = subnet.second;
    if (prefix < 22) {
        ToolPrompt::show(this, tr("LAN Scan"), tr("Subnet too large (more than %1 hosts). Use /22 or smaller.").arg(1022));
        return;
    }
    const quint32 net = subnet.first.toIPv4Address();

    auto session = new LanSession(this);
    attachSession(session);
    session->start(net, prefix, quint16(m_portSpin->value()), m_concurrencySpin->value(), m_timeoutSpin->value());
}

void LanScanDialog::attachSession(LanSession *session)
{
    clearResults();
    m_session = session;
    connect(session, &LanSession::candidate, this, &LanScanDialog::addCandidate);
    connect(session, &LanSession::progress, this, [this](int checked, int total, int rechecks) {
        m_checked = checked;
        m_total = total;
        m_rechecks = rechecks;
        m_progress->setFormat("%v/%m (%p%)");
        m_progress->setRange(0, total);
        m_progress->setValue(checked);
        showSummary();
    });
    connect(session, &LanSession::warning, this, [this](const QString &warning) {
        m_warning->setText(warning);
        m_warning->show();
    });
    connect(session, &LanSession::finished, this, [this, session]() {
        session->disconnect(this);
        m_session = nullptr;
        session->deleteLater();
        showSummary();
        updateButtons();
    });
    updateButtons();
}

void LanScanDialog::showSummary()
{
    if (!m_total && !m_stopped)
        return;
    QString text = m_stopped ? tr("Stopped.") : m_session ? tr("Scanning") : tr("Complete");
    text += tr(" · %1/%2 checked · %3 addresses").arg(m_checked).arg(m_total).arg(m_entries.size());
    if (m_rechecks)
        text += tr(" · %1 rechecked").arg(m_rechecks);
    m_summaryLabel->setText(text);
}

void LanScanDialog::addCandidate(const QString &addr, const QString &name, const QString &source, bool pairing)
{
    const QString key = (pairing ? "pair/" : "connect/") + addr;
    int row = m_rows.value(key, -1);
    QSignalBlocker guard(m_table);
    if (row < 0) {
        Endpoint entry;
        entry.address = addr;
        entry.pairing = pairing;
        entry.status = pairing ? Pairing : Unverified;
        row = m_entries.size();
        m_rows.insert(key, row);
        m_entries.append(entry);
        m_table->insertRow(row);
        for (int c = 0; c < 6; ++c)
            m_table->setItem(row, c, new QTableWidgetItem);
        auto button = new QPushButton;
        button->setAutoDefault(false);
        connect(button, &QPushButton::clicked, this, [this, row]() { rowAction(row); });
        m_table->setCellWidget(row, 6, button);
    }
    auto &e = m_entries[row];
    if (!name.isEmpty())
        e.name = name;
    if (!e.sources.contains(source))
        e.sources.append(source);
    if (source == "ADB" && !e.pairing)
        e.status = Connected;
    else if (source == "mDNS" && e.status == Unverified)
        e.status = Available;
    updateRow(row);
    showSummary();
    updateButtons();
}

void LanScanDialog::updateRow(int row)
{
    QSignalBlocker guard(m_table);
    const auto &e = m_entries.at(row);
    auto check = m_table->item(row, 0);
    const bool selectable = !e.pairing && (e.status == Available || (e.status == Failed && e.sources.contains("mDNS")));
    if (selectable && !check->data(Qt::CheckStateRole).isValid())
        check->setCheckState(Qt::Unchecked);
    if (!selectable)
        check->setData(Qt::CheckStateRole, {});
    check->setFlags(selectable ? Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable : Qt::NoItemFlags);
    m_table->item(row, 1)->setText(e.sources.join(" + "));
    m_table->item(row, 2)->setText(e.name);
    m_table->item(row, 3)->setText(e.address);
    m_table->item(row, 4)->setText(e.pairing ? tr("Pairing service") : tr("Connection endpoint"));
    QString status;
    switch (e.status) {
    case Connected:
        status = tr("Connected");
        break;
    case Available:
        status = tr("Ready to connect");
        break;
    case Failed:
        status = tr("Failed");
        break;
    case Unverified:
        status = tr("Unverified");
        break;
    case Busy:
        status = e.pairing ? tr("Pairing...") : tr("Connecting...");
        break;
    case Pairing:
        status = tr("Pairing");
        break;
    case Paired:
        status = tr("Paired");
        break;
    }
    m_table->item(row, 5)->setText(status);
    auto action = qobject_cast<QPushButton *>(m_table->cellWidget(row, 6));
    action->setText(e.status == Connected ? tr("Use address") : e.pairing ? tr("Pair") : e.status == Unverified ? tr("Review") : tr("Connect device"));
    const int filter = m_filter->currentData().toInt();
    m_table->setRowHidden(row, (filter >= 0 && e.status != filter) || !(e.address + " " + e.name).contains(m_search->text().trimmed(), Qt::CaseInsensitive));
}

void LanScanDialog::applyFilter()
{
    for (int i = 0; i < m_entries.size(); ++i)
        updateRow(i);
    updateButtons();
}

QStringList LanScanDialog::eligible(bool selected) const
{
    QStringList addrs;
    for (int i = 0; i < m_entries.size(); ++i) {
        auto item = m_table->item(i, 0);
        if (!m_table->isRowHidden(i) && (item->flags() & Qt::ItemIsUserCheckable) && (!selected || item->checkState() == Qt::Checked))
            addrs << m_entries.at(i).address;
    }
    return addrs;
}

void LanScanDialog::updateButtons()
{
    const bool idle = !m_session && !m_command;
    m_scanBtn->setText(idle ? tr("Start Scan") : tr("Stop"));
    m_subnetBox->setEnabled(idle);
    m_portSpin->setEnabled(idle);
    m_timeoutSpin->setEnabled(idle);
    m_concurrencySpin->setEnabled(idle);
    m_clear->setEnabled(idle && !m_entries.isEmpty());
    const int n = eligible(true).size();
    m_connectSelBtn->setText(tr("Connect Selected") + " (" + QString::number(n) + ")");
    m_connectSelBtn->setEnabled(idle && n);
    m_connectAllBtn->setEnabled(idle && !eligible(false).isEmpty());
    for (int i = 0; i < m_entries.size(); ++i)
        m_table->cellWidget(i, 6)->setEnabled(idle && m_entries[i].status != Paired);
}

void LanScanDialog::chooseAddress(int row)
{
    const auto &e = m_entries.at(row);
    if (e.pairing || e.status == Unverified || e.status == Busy)
        return;
    emit addressChosen(e.address.section(':', 0, 0), e.address.section(':', 1, 1));
}

void LanScanDialog::rowAction(int row)
{
    if (m_session || m_command || row >= m_entries.size())
        return;
    const auto e = m_entries.at(row);
    if (e.status == Connected)
        chooseAddress(row);
    else if (e.pairing)
        pair(row);
    else {
        if (!e.sources.contains("mDNS") && !confirmConnection(tr("ADB has not been verified at %1. Only connect to a trusted device.").arg(e.address)))
            return;
        startConnect({ e.address });
    }
}

void LanScanDialog::startConnect(const QStringList &addresses)
{
    if (m_session || m_command)
        return;
    for (const auto &addr : addresses)
        m_queue.enqueue(addr);
    connectNext();
}

void LanScanDialog::connectNext()
{
    if (m_queue.isEmpty()) {
        updateButtons();
        return;
    }
    const auto addr = m_queue.dequeue();
    const int row = m_rows.value("connect/" + addr);
    m_entries[row].status = Busy;
    updateRow(row);
    auto cmd = new ToolCommand(this);
    m_command = cmd;
    updateButtons();
    connect(cmd, &ToolCommand::completed, this, [this, cmd, addr, row](ToolCommand::Outcome result) {
        const auto out = cmd->detail();
        const bool ok = result == ToolCommand::Success && (out.contains("connected to " + addr) || out.contains("already connected to " + addr));
        m_entries[row].status = ok ? Connected : Failed;
        updateRow(row);
        const QString reason = result == ToolCommand::Timeout ? tr("Timed out") : out;
        m_table->item(row, 5)->setToolTip(Qt::convertFromPlainText(reason));
        m_command = nullptr;
        cmd->deleteLater();
        if (ok)
            emit deviceConnected(addr);
        connectNext();
    });
    cmd->start({}, { "connect", addr }, 15000);
}

void LanScanDialog::pair(int row)
{
    const QString addr = m_entries.at(row).address;
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Pair Device"));
    auto layout = new QVBoxLayout(&dlg);
    layout->addWidget(new QLabel(addr));
    layout->addWidget(new QLabel(tr("Enter the 6-digit pairing code shown on the device:")));
    auto edit = new QLineEdit;
    edit->setObjectName("pairCode");
    edit->setEchoMode(QLineEdit::Password);
    edit->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]{6}"), edit));
    layout->addWidget(edit);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto ok = buttons->button(QDialogButtonBox::Ok);
    ok->setEnabled(false);
    connect(edit, &QLineEdit::textChanged, &dlg, [edit, ok]() { ok->setEnabled(edit->hasAcceptableInput()); });
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    layout->addWidget(buttons);
    if (!dlg.exec() || !edit->hasAcceptableInput())
        return;
    m_entries[row].status = Busy;
    updateRow(row);
    auto cmd = new ToolCommand(this);
    m_command = cmd;
    updateButtons();
    connect(cmd, &ToolCommand::completed, this, [this, cmd, row](ToolCommand::Outcome result) {
        const bool paired = result == ToolCommand::Success && cmd->detail().contains("Successfully paired");
        m_command = nullptr;
        cmd->deleteLater();
        m_entries[row].status = paired ? Paired : Failed;
        updateRow(row);
        m_table->item(row, 5)->setToolTip(paired ? tr("Paired") : tr("Check the code and try again."));
        if (paired)
            refreshConnected();
        else
            updateButtons();
    });
    // adb pair reads the code from stdin. Never send it as a process argument.
    cmd->start({}, { "pair", addr }, 15000, edit->text().toLatin1() + '\n');
    edit->clear();
}

void LanScanDialog::refreshConnected()
{
    auto cmd = new ToolCommand(this);
    m_command = cmd;
    updateButtons();
    connect(cmd, &ToolCommand::completed, this, [this, cmd](ToolCommand::Outcome result) {
        if (result == ToolCommand::Success) {
            const auto lines = cmd->output().split('\n');
            for (const auto &line : lines) {
                const auto parts = line.simplified().split(' ');
                if (parts.value(1) == "device" && m_rows.contains("connect/" + parts.first())) {
                    const int row = m_rows.value("connect/" + parts.first());
                    if (m_entries[row].status != Connected) {
                        addCandidate(parts.first(), {}, "ADB", false);
                        emit deviceConnected(parts.first());
                    }
                }
            }
        }
        m_command = nullptr;
        cmd->deleteLater();
        updateButtons();
    });
    cmd->start({}, { "devices" }, 10000);
}
