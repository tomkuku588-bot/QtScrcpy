#include "batchtooldialog.h"
#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

QWidget *BatchToolDialog::buildOverview()
{
    auto pane = new QWidget;
    auto layout = new QVBoxLayout(pane);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);
    auto head = new QHBoxLayout;
    auto heading = new QLabel(tr("Device list"));
    heading->setObjectName("deviceTitle");
    head->addWidget(heading);
    head->addSpacing(8);
    m_overviewCount = new QLabel;
    m_overviewCount->setObjectName("overviewCount");
    head->addWidget(m_overviewCount, 1);
    auto button = [&](QHBoxLayout *row, const QString &title, void (BatchToolDialog::*slot)()) {
        auto b = new QPushButton(title);
        row->addWidget(b);
        connect(b, &QPushButton::clicked, this, slot);
    };
    button(head, tr("Manage"), &BatchToolDialog::showDeviceManager);
    button(head, tr("Device Info"), &BatchToolDialog::showDeviceInfo);
    button(head, tr("Refresh"), &BatchToolDialog::onRefreshDevices);
    layout->addLayout(head);
    m_overviewFilters = new QHBoxLayout;
    m_resetFilters = new QPushButton(tr("Reset filters"));
    m_resetFilters->setObjectName("resetDeviceFilters");
    m_overviewFilters->addWidget(m_resetFilters);
    connect(m_resetFilters, &QPushButton::clicked, this, [this]() {
        QSignalBlocker a(m_search), b(m_groupFilter), c(m_connectionFilter);
        m_groupFilter->setCurrentIndex(0);
        m_connectionFilter->setCurrentIndex(0);
        m_search->clear();
        filterDevices();
        m_search->setFocus();
    });
    button(m_overviewFilters, tr("Select visible"), &BatchToolDialog::onSelectAllDevices);
    button(m_overviewFilters, tr("Clear Selection"), &BatchToolDialog::onClearDeviceSelection);
    layout->addLayout(m_overviewFilters);
    m_overview = new QTableWidget(0, 8);
    m_overview->setObjectName("overviewTable");
    m_overview->setHorizontalHeaderLabels({ tr("Device"), tr("Status"), tr("Link"), tr("Serial"), "Android", tr("Battery"), "IP", tr("Group") });
    m_overview->verticalHeader()->hide();
    m_overview->verticalHeader()->setDefaultSectionSize(44);
    m_overview->setAccessibleName(tr("Device list"));
    m_overview->setShowGrid(false);
    m_overview->setWordWrap(false);
    m_overview->setTextElideMode(Qt::ElideMiddle);
    m_overview->installEventFilter(this);
    auto emptyLayout = new QVBoxLayout(m_overview->viewport());
    m_overviewEmpty = new QLabel;
    m_overviewEmpty->setObjectName("centerEmpty");
    m_overviewEmpty->setAlignment(Qt::AlignCenter);
    m_overviewEmpty->setAttribute(Qt::WA_TransparentForMouseEvents);
    emptyLayout->addWidget(m_overviewEmpty);
    auto selectAll = new QShortcut(QKeySequence::SelectAll, m_overview);
    selectAll->setContext(Qt::WidgetShortcut);
    connect(selectAll, &QShortcut::activated, this, &BatchToolDialog::onSelectAllDevices);
    m_overview->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_overview->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_overview->horizontalHeader()->setMinimumSectionSize(70);
    updateOverviewColumns();
    m_overview->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_overview->setSelectionMode(QAbstractItemView::SingleSelection);
    m_overview->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_overview->setAlternatingRowColors(true);
    m_overview->setMinimumHeight(140);
    layout->addWidget(m_overview, 1);
    connect(m_overview, &QTableWidget::currentCellChanged, this, [this](int row) {
        if (row >= 0)
            m_deviceList->setCurrentRow(row);
    });
    connect(m_overview, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *cell) {
        if (cell->column() != 0 || isBusy())
            return;
        auto item = m_deviceList->item(cell->row());
        if (item && item->data(Qt::UserRole) == cell->data(Qt::UserRole))
            item->setCheckState(cell->checkState());
    });
    connect(m_overview, &QTableWidget::cellDoubleClicked, this, [this](int row, int column) {
        auto item = m_deviceList->item(row);
        if (column > 0 && item && (item->flags() & Qt::ItemIsEnabled))
            item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    });
    return pane;
}

void BatchToolDialog::updateOverviewColumns()
{
    const int w = m_overview->width();
    m_overview->setColumnHidden(7, w < 980);
    m_overview->setColumnHidden(6, w < 830);
    m_overview->setColumnHidden(5, w < 705);
    m_overview->setColumnHidden(4, w < 620);
    m_overview->setColumnWidth(1, w >= 1150 ? 122 : 96);
    m_overview->setColumnWidth(2, w >= 1150 ? 96 : 76);
    m_overview->setColumnWidth(3, qBound(144, w / 5, 255));
    m_overview->setColumnWidth(4, w >= 1150 ? 102 : 85);
    m_overview->setColumnWidth(5, w >= 1150 ? 94 : 73);
    m_overview->setColumnWidth(6, qBound(130, w / 8, 190));
    m_overview->setColumnWidth(7, qBound(100, w / 9, 172));
}

// The two views use the same filters, selection and USB preference.
void BatchToolDialog::placeDeviceFilters()
{
    const bool overview = m_options->currentIndex() == Overview;
    if ((m_overviewFilters->indexOf(m_search) >= 0) == overview)
        return;
    if (overview) {
        m_overviewFilters->insertWidget(0, m_search, 4);
        m_overviewFilters->insertWidget(1, m_groupFilter, 2);
        m_overviewFilters->insertWidget(2, m_connectionFilter);
    } else {
        m_groupRow->insertWidget(0, m_groupFilter, 1);
        m_groupRow->insertWidget(1, m_connectionFilter);
        m_searchRow->insertWidget(0, m_search, 1);
    }
    m_groupFilter->show();
    m_connectionFilter->show();
    m_search->show();
    setTabOrder(m_search, m_groupFilter);
    setTabOrder(m_groupFilter, m_connectionFilter);
    setTabOrder(m_connectionFilter, overview ? m_resetFilters : m_selectAll);
}

void BatchToolDialog::updateOverview()
{
    QSignalBlocker guard(m_overview);
    m_overview->setRowCount(m_deviceList->count());
    int online = 0, checked = 0, visible = 0;
    const bool filtered = !m_search->text().isEmpty() || m_groupFilter->currentIndex() > 0 || m_connectionFilter->currentIndex() > 0;
    m_resetFilters->setEnabled(filtered);
    for (int i = 0; i < m_deviceList->count(); ++i) {
        auto item = m_deviceList->item(i);
        const auto id = item->data(Qt::UserRole).toString();
        const auto d = m_devices.info(id);
        const auto entry = m_book.entry(id);
        QString name = DeviceBook::alias(id);
        if (!name.isEmpty() && !d.model.isEmpty())
            name += " · ";
        name += QString(d.model).replace('_', ' ');
        if (name.isEmpty())
            name = id;
        if (entry.favorite)
            name.prepend("★ ");
        const auto state = d.online()                  ? (!m_devices.usbPeer(id).isEmpty() ? tr("Also on USB") : tr("Online"))
                           : d.state == "unauthorized" ? tr("Awaiting authorization")
                           : d.state == "offline"      ? tr("Offline")
                                                       : d.state;
        const QStringList values{
            name, state, DeviceInfo::connection(id), id, d.android, d.battery.isEmpty() ? QString() : d.battery + "%", d.ip, entry.group
        };
        for (int j = 0; j < values.size(); ++j) {
            auto cell = m_overview->item(i, j);
            if (!cell)
                m_overview->setItem(i, j, cell = new QTableWidgetItem);
            cell->setText(values[j].isEmpty() ? QStringLiteral("—") : values[j]);
            cell->setToolTip(item->toolTip());
            if (!j) {
                cell->setData(Qt::UserRole, id);
                cell->setFlags(item->flags());
                cell->setCheckState(item->checkState());
            }
            if (j == 1)
                cell->setForeground(d.online() ? QColor("#45bb91") : QColor("#e29b51"));
        }
        visible += !item->isHidden();
        online += d.online();
        checked += item->checkState() == Qt::Checked;
        m_overview->setRowHidden(i, item->isHidden());
    }
    m_overviewEmpty->setVisible(visible == 0);
    m_overviewEmpty->setText(filtered ? tr("No matching devices. Reset the filters.") : tr("Connect a device and refresh the list."));
    m_overviewCount->setText(tr("%1 online   ·   %2 unavailable   ·   %3 selected").arg(online).arg(m_deviceList->count() - online).arg(checked));
}
