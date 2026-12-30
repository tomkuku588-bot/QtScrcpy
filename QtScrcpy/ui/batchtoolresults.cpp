#include "batchtooldialog.h"

#include "tablecsv.h"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include "toolprompt.h"
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSet>
#include <QTableView>
#include <QVBoxLayout>

using namespace batch;

namespace
{
    bool writeCsv(QWidget *parent, const QString &path, const QString &headers, const QAbstractItemModel *model, int role = Qt::DisplayRole)
    {
        if (path.isEmpty())
            return false;
        const auto error = saveTableCsv(path, headers, model, role);
        if (error.isEmpty())
            return true;
        ToolPrompt::show(parent, BatchToolDialog::tr("Export CSV"), error);
        return false;
    }
} // namespace

QWidget *BatchToolDialog::buildResults()
{
    auto pane = new QWidget;
    auto layout = new QVBoxLayout(pane);
    layout->setContentsMargins(0, 8, 0, 0);
    auto bar = new QHBoxLayout;
    m_filterStatusCombo = new QComboBox;
    m_filterStatusCombo->setObjectName("taskStatus");
    m_filterStatusCombo->addItem(tr("All"), -1);
    for (auto s : { State::Waiting, State::Running, State::Success, State::Failed, State::Canceled, State::Uncertain, State::Skipped })
        m_filterStatusCombo->addItem(stateName(s), int(s));
    m_filterDeviceCombo = new QComboBox;
    m_filterDeviceCombo->setObjectName("taskDevice");
    m_filterDeviceCombo->setMaximumWidth(210);
    m_filterDeviceCombo->addItem(tr("All devices"));
    m_retryBtn = new QPushButton;
    m_retryBtn->setObjectName("retry");
    m_export = new QPushButton(tr("Export CSV"));
    bar->addWidget(new QLabel(tr("Filter:")));
    bar->addWidget(m_filterStatusCombo);
    bar->addWidget(m_filterDeviceCombo);
    bar->addStretch();
    bar->addWidget(m_retryBtn);
    bar->addWidget(m_export);
    layout->addLayout(bar);
    m_table = new QTableView;
    m_table->setObjectName("results");
    m_table->setModel(&m_filter);
    m_table->setSortingEnabled(true);
    m_table->sortByColumn(-1, Qt::AscendingOrder);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    m_table->setAlternatingRowColors(true);
    m_table->setTextElideMode(Qt::ElideMiddle);
    m_table->verticalHeader()->hide();
    m_table->verticalHeader()->setDefaultSectionSize(qMax(32, m_table->fontMetrics().height() + 10));
    m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_table->setShowGrid(false);
    m_table->setMinimumHeight(80);
    m_table->setColumnWidth(0, 155);
    m_table->setColumnWidth(1, 235);
    m_table->setColumnWidth(3, 125);
    m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    m_table->setColumnWidth(5, 68);
    layout->addWidget(m_table, 1);
    connect(m_table, &QTableView::customContextMenuRequested, this, &BatchToolDialog::showResultMenu);
    connect(m_table, &QTableView::activated, this, [this](const QModelIndex &index) { showDetail(index.data(Qt::UserRole).toULongLong()); });
    for (auto combo : { m_filterDeviceCombo, m_filterStatusCombo })
        connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &BatchToolDialog::applyResultFilter);
    connect(m_retryBtn, &QPushButton::clicked, this, &BatchToolDialog::onRetryFailed);
    connect(m_export, &QPushButton::clicked, this, &BatchToolDialog::exportResultCsv);
    return pane;
}

void BatchToolDialog::applyResultFilter()
{
    m_filter.filter(m_filterStatusCombo->currentData().toInt(), m_filterDeviceCombo->currentData().toString());
    updateRetryButton();
}

QList<quint64> BatchToolDialog::failedIds() const
{
    QList<quint64> ids;
    for (int row = 0; row < m_filter.rowCount(); ++row) {
        const auto &r = m_results.record(m_filter.mapToSource(m_filter.index(row, 0)).row());
        if (r.state == State::Failed)
            ids << r.task.id;
    }
    return ids;
}

void BatchToolDialog::updateRetryButton()
{
    const int n = failedIds().size();
    m_retryBtn->setText(tr("Retry Failed (%1)").arg(n));
    m_retryBtn->setProperty("available", n > 0);
    m_retryBtn->setEnabled(!isBusy() && n);
}

void BatchToolDialog::onRetryFailed()
{
    retryIds(failedIds());
}

void BatchToolDialog::retryIds(const QList<quint64> &ids)
{
    QVector<Task> tasks;
    QSet<quint64> seen;
    for (auto id : ids) {
        const int index = m_results.rowFor(id);
        if (index < 0 || seen.contains(id))
            continue;
        const auto &record = m_results.record(index);
        if (record.state == State::Failed)
            tasks.append(record.task);
        seen.insert(id);
    }
    prepare(tasks, true);
}

void BatchToolDialog::showDetail(quint64 id)
{
    int index = m_results.rowFor(id);
    if (index < 0)
        return;
    const auto &r = m_results.record(index);
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Task Detail"));
    dlg.resize(620, 360);
    auto layout = new QVBoxLayout(&dlg);
    auto details = new QPlainTextEdit;
    details->setReadOnly(true);
    details->setPlainText(r.description());
    layout->addWidget(details);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    layout->addWidget(buttons);
    dlg.exec();
}

void BatchToolDialog::showResultMenu(const QPoint &pos)
{
    auto idx = m_table->indexAt(pos);
    if (!idx.isValid())
        return;
    const auto &record = m_results.record(m_filter.mapToSource(idx).row());
    const quint64 id = record.task.id;
    QList<quint64> selected, device;
    for (const auto &item : m_table->selectionModel()->selectedRows()) {
        const auto &row = m_results.record(m_filter.mapToSource(item).row());
        if (row.state == State::Failed)
            selected << row.task.id;
    }
    for (int i = 0; i < m_results.rowCount(); ++i) {
        const auto &row = m_results.record(i);
        if (row.task.serial == record.task.serial && row.state == State::Failed)
            device << row.task.id;
    }
    QMenu menu(this);
    auto one = menu.addAction(tr("Retry this row"));
    auto sel = menu.addAction(tr("Retry selected failed rows (%1)").arg(selected.size()));
    auto dev = menu.addAction(tr("Retry failed rows of this device (%1)").arg(device.size()));
    one->setEnabled(!isBusy() && record.state == State::Failed);
    sel->setEnabled(!isBusy() && !selected.isEmpty());
    dev->setEnabled(!isBusy() && !device.isEmpty());
    menu.addSeparator();
    auto show = menu.addAction(tr("View full output"));
    auto copy = menu.addAction(tr("Copy detail"));
    auto choice = menu.exec(m_table->viewport()->mapToGlobal(pos));
    if (choice == one)
        retryIds({ id });
    if (choice == sel)
        retryIds(selected);
    if (choice == dev)
        retryIds(device);
    if (choice == show)
        showDetail(id);
    if (choice == copy && m_results.rowFor(id) >= 0)
        QApplication::clipboard()->setText(m_results.record(m_results.rowFor(id)).description());
}

void BatchToolDialog::exportResultCsv()
{
    bool filtered = false;
    if (m_filter.rowCount() != m_results.rowCount()) {
        const auto choice = ToolPrompt::show(this, tr("Export CSV"), tr("Choose rows to export"),
                                              tr("Filtered (%1)").arg(m_filter.rowCount()), tr("All (%1)").arg(m_results.rowCount()));
        if (choice == ToolPrompt::Cancel)
            return;
        filtered = choice == ToolPrompt::Primary;
    }
    const auto path = QFileDialog::getSaveFileName(this, tr("Export Result CSV"), "batch_result.csv", "CSV (*.csv)");
    const QAbstractItemModel *source = &m_results;
    if (filtered)
        source = &m_filter;
    if (writeCsv(this, path, "Device,File/Target,Action,Status,Detail,Tries", source, ResultModel::ExportRole))
        m_summary->setText(tr("Exported: %1").arg(path));
}
