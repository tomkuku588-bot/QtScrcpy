#include "batchtooldialog.h"
#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTextDocument>
#include <QVBoxLayout>

using namespace batch;

QWidget *BatchToolDialog::buildSettingTools()
{
    auto pane = new QWidget;
    auto layout = new QVBoxLayout(pane);
    layout->setContentsMargins(0, 0, 0, 0);
    auto bar = new QHBoxLayout;
    m_readSetting = new QPushButton(actionName(Action::ReadSetting));
    m_readSetting->setObjectName("readSetting");
    m_restoreSetting = new QPushButton;
    m_restoreSetting->setObjectName("restoreSetting");
    m_restoreSetting->setToolTip(tr("Restore the first value from this session, on the same connection only."));
    m_settingSummary = new QLabel;
    m_settingSummary->setTextFormat(Qt::PlainText);
    m_settingSummary->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_settingSummary->setWordWrap(true);
    bar->addWidget(m_readSetting);
    bar->addWidget(m_restoreSetting);
    bar->addWidget(m_settingSummary, 1);
    layout->addLayout(bar);
    m_settingView = new QTableWidget(0, 6);
    m_settingView->setObjectName("settingComparison");
    m_settingView->setHorizontalHeaderLabels({ tr("Device"), tr("Current value"), tr("Original"), tr("Automatic time"), tr("Clock offset"), tr("Comparison") });
    m_settingView->verticalHeader()->hide();
    m_settingView->verticalHeader()->setDefaultSectionSize(qMax(34, m_settingView->fontMetrics().height() + 12));
    m_settingView->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_settingView->setShowGrid(false);
    m_settingView->setAlternatingRowColors(true);
    m_settingView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_settingView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_settingView->setWordWrap(false);
    m_settingView->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    m_settingView->setMinimumHeight(64);
    auto header = m_settingView->horizontalHeader();
    header->setMinimumSectionSize(68);
    for (int i = 0; i < 6; ++i)
        header->setSectionResizeMode(i, i < 3 ? QHeaderView::Stretch : QHeaderView::ResizeToContents);
    m_settingView->horizontalHeaderItem(4)->setToolTip(
        tr("Approximate device time minus computer time. The configured server does not prove clock synchronization."));
    layout->addWidget(m_settingView, 1);
    connect(m_readSetting, &QPushButton::clicked, this, [this]() { startSettingAction(Action::ReadSetting); });
    connect(m_restoreSetting, &QPushButton::clicked, this, [this]() { startSettingAction(Action::RestoreSetting); });
    return pane;
}

void BatchToolDialog::checkSettingConnections()
{
    // A wireless address can later belong to a different device.
    for (auto &snapshots : m_settings) {
        auto it = snapshots.begin();
        while (it != snapshots.end()) {
            const auto device = m_devices.info(it.key());
            if (!device.online() || device.transport != it->transport)
                it = snapshots.erase(it);
            else
                ++it;
        }
    }
}

void BatchToolDialog::recordSetting(const Task &task, const SettingReport &report)
{
    auto &s = m_settings[task.target][task.serial];
    s.transport = task.transport;
    s.report = report;
    if (report.verified) {
        if (report.attempted)
            ++m_settingWrites;
        else
            ++m_settingMatches;
    }
    if (task.action == Action::Settings && report.attempted) {
        if (!s.restorable)
            s.original = report.before;
        s.expected = task.settingValue;
        s.restorable = true;
    }
    if (s.restorable && report.known && report.current == s.original && report.verified) {
        s.restorable = false;
        s.original.clear();
        s.expected.clear();
    }
}

void BatchToolDialog::startSettingAction(Action action)
{
    if (isBusy() || m_foreground)
        return;
    const QString target = m_setNsCombo->currentText() + "/" + currentSettingKey();
    QVector<Task> tasks;
    for (const auto &serial : selectedSerials()) {
        Task task;
        task.serial = serial;
        task.target = target;
        task.transport = m_devices.info(serial).transport;
        task.action = action;
        if (action == Action::RestoreSetting) {
            const auto s = m_settings.value(target).value(serial);
            if (!s.restorable || s.transport != task.transport)
                continue;
            task.settingValue = s.original;
            task.expectedSetting = s.expected;
        }
        task.id = m_nextId++;
        tasks.append(task);
    }
    prepare(tasks, false);
}

void BatchToolDialog::updateSettingView()
{
    const auto serials = selectedSerials();
    const auto key = currentSettingKey();
    const auto target = m_setNsCombo->currentText() + "/" + key;
    const auto desired = m_setValueEdit->text().trimmed();
    const bool ntp = target == "global/ntp_server";
    const auto snapshots = m_settings.value(target);
    int differing = 0, known = 0, canRestore = 0;
    QSignalBlocker block(m_settingView);
    m_settingView->setColumnHidden(3, !ntp);
    m_settingView->setColumnHidden(4, !ntp);
    m_settingView->setRowCount(serials.size());
    for (int row = 0; row < serials.size(); ++row) {
        const auto &serial = serials.at(row);
        const auto s = snapshots.value(serial);
        const auto &r = s.report;
        const bool matches = r.known && r.current == desired;
        if (s.restorable)
            ++canRestore;
        if (r.known) {
            ++known;
            if (!matches)
                ++differing;
        }
        const auto name = DeviceBook::alias(serial);
        const auto comparison = !snapshots.contains(serial) ? tr("Not read")
                                : !r.known                  ? tr("Verify on device")
                                : desired.isEmpty()         ? tr("Read")
                                : matches                   ? tr("Matches")
                                                            : tr("Different");
        const QStringList values = { name.isEmpty() ? serial : name + " · " + serial,
                                     r.known ? settingDisplay(r.current) : QString(),
                                     s.restorable ? settingDisplay(s.original) : QString(),
                                     r.autoTime,
                                     r.offset,
                                     comparison };
        for (int col = 0; col < values.size(); ++col) {
            auto item = m_settingView->item(row, col);
            if (!item) {
                item = new QTableWidgetItem;
                m_settingView->setItem(row, col, item);
            }
            const auto value = values.at(col);
            item->setText(value.isEmpty() ? QStringLiteral("—") : value);
            item->setToolTip(Qt::convertFromPlainText(value));
            if (col == 5)
                item->setForeground(!r.known || desired.isEmpty() ? QColor("#c3c3c3") : matches ? QColor("#55cf9c") : QColor("#ffbe7a"));
        }
    }
    const bool ready = !isBusy() && !m_foreground && !key.isEmpty() && !serials.isEmpty();
    m_settingView->setVisible(!serials.isEmpty());
    m_readSetting->setEnabled(ready);
    m_restoreSetting->setEnabled(ready && canRestore);
    m_restoreSetting->setText(actionName(Action::RestoreSetting) + QString(" (%1)").arg(canRestore));
    m_settingSummary->setText(
        serials.isEmpty()   ? tr("Select an online device")
        : !known            ? tr("Values are checked before writing")
        : desired.isEmpty() ? tr("Read %1 of %2").arg(known).arg(serials.size())
                            : tr("%1 match · %2 different · %3 unknown").arg(known - differing).arg(differing).arg(serials.size() - known));
}
