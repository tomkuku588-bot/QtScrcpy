#include "batchtooldialog.h"
#include "tablecsv.h"

#include "toolprompt.h"
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QHostAddress>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScreen>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QTextDocument>
#include <QVBoxLayout>

void BatchToolDialog::showDeviceInfo()
{
    struct Field
    {
        const char *column;
        QString label;
        QString DeviceInfo::*member;
    };
    // Preserve the original six CSV columns and use the same schema for copy and export.
    const QVector<Field> fields = { { "Serial", tr("Serial"), &DeviceInfo::serial },
                                    { "Model", tr("Model"), &DeviceInfo::model },
                                    { "Android", tr("Android"), &DeviceInfo::android },
                                    { "IP", tr("IP"), &DeviceInfo::ip },
                                    { "Battery", tr("Battery"), &DeviceInfo::battery },
                                    { "State", tr("State"), &DeviceInfo::state },
                                    { "NtpServer", tr("NTP server"), &DeviceInfo::ntp },
                                    { "AutoTime", tr("Automatic time"), &DeviceInfo::autoTime },
                                    { "TimeZone", tr("Time zone"), &DeviceInfo::zone },
                                    { "Locale", tr("System locale"), &DeviceInfo::locale },
                                    { "Manufacturer", tr("Manufacturer"), &DeviceInfo::manufacturer },
                                    { "Brand", tr("Brand"), &DeviceInfo::brand },
                                    { "Device", tr("Device code"), &DeviceInfo::product },
                                    { "Hardware", tr("Hardware"), &DeviceInfo::hardware },
                                    { "ABI", tr("CPU ABI"), &DeviceInfo::abi },
                                    { "SDK", tr("API level"), &DeviceInfo::sdk },
                                    { "Build", tr("Build number"), &DeviceInfo::build },
                                    { "SecurityPatch", tr("Security patch"), &DeviceInfo::patch },
                                    { "Resolution", tr("Resolution"), &DeviceInfo::resolution },
                                    { "DensityDpi", tr("Density (dpi)"), &DeviceInfo::density },
                                    { "MemoryGiB", tr("RAM free / total"), &DeviceInfo::memory },
                                    { "DataGiB", tr("Storage free / total"), &DeviceInfo::storage },
                                    { "Charging", tr("Battery status"), &DeviceInfo::power },
                                    { "Temperature", tr("Battery temperature"), &DeviceInfo::temperature },
                                    { "Error", tr("Read error"), &DeviceInfo::error } };
    const int summaryColumns = 6;
    // A read error is shown in the status column and exported separately.
    const int detailCount = int(fields.size()) - summaryColumns - 1;
    const int exportRole = Qt::UserRole + 1;
    const int sortRole = Qt::UserRole + 2;
    QStringList headers, csv;
    for (const auto &field : fields) {
        headers << field.label;
        csv << QString::fromLatin1(field.column);
    }
    QString preferred = m_deviceList->currentItem() ? m_deviceList->currentItem()->data(Qt::UserRole).toString() : selectedSerials().value(0);
    QHash<QString, int> rows;
    bool listFailed = false;
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Device Info"));
    dlg.setObjectName("deviceInformation");
    dlg.resize(QSize(910, 636).boundedTo(screen()->availableGeometry().size() - QSize(24, 52)));
    auto layout = new QVBoxLayout(&dlg);
    auto tools = new QHBoxLayout;
    auto search = new QLineEdit;
    search->setPlaceholderText(tr("Search device information"));
    search->setObjectName("infoSearch");
    search->setClearButtonEnabled(true);
    auto status = new QLabel;
    status->setTextFormat(Qt::PlainText);
    auto refresh = new QPushButton(tr("Refresh"));
    refresh->setObjectName("refreshInfo");
    tools->addWidget(search, 1);
    tools->addWidget(status);
    tools->addWidget(refresh);
    layout->addLayout(tools);

    auto splitter = new QSplitter(Qt::Vertical);
    splitter->setChildrenCollapsible(false);
    auto list = new QTableView;
    list->setObjectName("deviceSummary");
    auto model = new QStandardItemModel(0, fields.size(), list);
    model->setHorizontalHeaderLabels(headers);
    auto proxy = new QSortFilterProxyModel(list);
    proxy->setSourceModel(model);
    proxy->setFilterKeyColumn(-1);
    proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    proxy->setSortRole(sortRole);
    proxy->setSortCaseSensitivity(Qt::CaseInsensitive);
    list->setModel(proxy);
    list->setSelectionBehavior(QAbstractItemView::SelectRows);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setAlternatingRowColors(true);
    list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list->setTextElideMode(Qt::ElideMiddle);
    list->setWordWrap(false);
    list->verticalHeader()->hide();
    list->setSortingEnabled(true);
    list->sortByColumn(-1, Qt::AscendingOrder);
    list->horizontalHeader()->setMinimumSectionSize(48);
    for (int col = summaryColumns; col < fields.size(); ++col)
        list->hideColumn(col);
    for (int col = 0; col < summaryColumns; ++col)
        list->horizontalHeader()->setSectionResizeMode(col, col <= 1 ? QHeaderView::Stretch : QHeaderView::ResizeToContents);
    list->setMinimumHeight(98);
    splitter->addWidget(list);

    auto details = new QTableWidget((detailCount + 1) / 2, 4);
    details->setObjectName("deviceDetails");
    details->setAlternatingRowColors(true);
    details->verticalHeader()->hide();
    details->verticalHeader()->setDefaultSectionSize(qMax(29, details->fontMetrics().height() + 10));
    details->horizontalHeader()->hide();
    details->horizontalHeader()->setMinimumSectionSize(90);
    details->setEditTriggers(QAbstractItemView::NoEditTriggers);
    details->setWordWrap(false);
    details->setSelectionMode(QAbstractItemView::SingleSelection);
    details->setMinimumHeight(95);
    for (int col = 0; col < 4; ++col)
        details->horizontalHeader()->setSectionResizeMode(col, col % 2 ? QHeaderView::Stretch : QHeaderView::ResizeToContents);
    for (int i = 0; i < detailCount; ++i) {
        auto label = new QTableWidgetItem(fields.at(i + summaryColumns).label);
        label->setForeground(QColor("#b8c8d7"));
        label->setFlags(Qt::ItemIsEnabled);
        details->setItem(i / 2, (i % 2) * 2, label);
        details->setItem(i / 2, (i % 2) * 2 + 1, new QTableWidgetItem);
    }
    splitter->addWidget(details);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 0);
    splitter->setSizes({ 160, details->rowHeight(0) * details->rowCount() + 4 });
    layout->addWidget(splitter, 1);
    auto bar = new QHBoxLayout;
    auto copy = new QPushButton(tr("Copy details"));
    copy->setObjectName("copyInfo");
    auto save = new QPushButton(tr("Export visible CSV"));
    save->setObjectName("exportInfo");
    auto close = new QPushButton(tr("Close"));
    auto snapshot = new QPushButton(tr("Save snapshot"));
    snapshot->setObjectName("saveSnapshot");
    auto history = new QPushButton(tr("Compare snapshots"));
    history->setObjectName("compareSnapshots");
    bar->addWidget(snapshot);
    bar->addWidget(history);
    bar->addWidget(copy);
    bar->addWidget(save);
    bar->addStretch();
    bar->addWidget(close);
    layout->addLayout(bar);
    for (auto button : dlg.findChildren<QPushButton *>())
        button->setAutoDefault(false);

    auto current = [&]() { return proxy->index(list->currentIndex().row(), 0).data().toString(); };
    auto values = [&]() {
        QVariantMap data;
        const int row = list->currentIndex().row();
        for (int col = 1; col < fields.size() - 1; ++col)
            data.insert(csv[col], proxy->index(row, col).data().toString());
        data.insert("_labels", headers);
        data.insert("_keys", csv);
        return data;
    };
    auto showDetails = [&]() {
        const int row = list->currentIndex().row();
        copy->setEnabled(row >= 0 && !m_devices.refreshing() && !m_devices.pending());
        const auto d = m_devices.info(current());
        snapshot->setEnabled(copy->isEnabled() && d.online() && d.error.isEmpty());
        history->setEnabled(copy->isEnabled() && !m_book.entry(current()).snapshots.isEmpty());
        for (int i = 0; i < detailCount; ++i) {
            auto item = details->item(i / 2, (i % 2) * 2 + 1);
            const QString text = proxy->index(row, i + summaryColumns).data().toString();
            item->setText(text.isEmpty() ? QStringLiteral("—") : text);
            item->setToolTip(Qt::convertFromPlainText(text));
        }
    };
    auto update = [&]() {
        // A filter may match a property available only after the detail read.
        if (!m_devices.refreshing() && rows.contains(preferred)) {
            const auto target = proxy->mapFromSource(model->index(rows.value(preferred), 0));
            if (target.isValid()) {
                list->selectRow(target.row());
                preferred.clear();
            }
        }
        if (!list->currentIndex().isValid() && proxy->rowCount())
            list->selectRow(0);
        showDetails();
        const int pending = m_devices.pending();
        const bool busy = m_devices.refreshing() || pending;
        refresh->setEnabled(!busy);
        save->setEnabled(!busy && proxy->rowCount());
        status->setText(
            m_devices.refreshing() ? tr("Reading devices...")
            : pending              ? tr("Reading details: %1 remaining").arg(pending)
            : listFailed           ? tr("Info unavailable")
            : !model->rowCount()   ? tr("No devices connected")
                                   : tr("Showing %1 of %2").arg(proxy->rowCount()).arg(model->rowCount()));
    };
    auto setRow = [&](int row, const DeviceInfo &d) {
        for (int col = 0; col < fields.size(); ++col) {
            const QString raw = d.*fields.at(col).member;
            QString text = raw;
            if (col == 4 && !raw.isEmpty())
                text += "%";
            if (col == 5) {
                if (d.online())
                    text = d.error.isEmpty() ? tr("Online") : d.error;
                else if (d.state == "unauthorized" || d.state == "authorizing")
                    text = tr("Awaiting authorization");
                else if (d.state == "offline")
                    text = tr("Offline");
            }
            auto item = new QStandardItem(text);
            item->setToolTip(Qt::convertFromPlainText(text));
            item->setData(raw, exportRole);
            const auto member = fields.at(col).member;
            if (member == &DeviceInfo::battery)
                item->setData(raw.isEmpty() ? -1 : raw.toInt(), sortRole);
            else if (member == &DeviceInfo::ip)
                item->setData(QHostAddress(raw).toIPv4Address(), sortRole);
            else if (member == &DeviceInfo::android)
                item->setData(raw.section('.', 0, 0).toInt(), sortRole);
            else
                item->setData(text, sortRole);
            model->setItem(row, col, item);
        }
    };
    connect(list->selectionModel(), &QItemSelectionModel::currentRowChanged, &dlg, showDetails);
    connect(list, &QTableView::pressed, &dlg, [&]() { preferred.clear(); });
    connect(search, &QLineEdit::textChanged, &dlg, [&](const QString &text) {
        preferred.clear();
        proxy->setFilterFixedString(text.trimmed());
        update();
    });
    connect(&m_devices, &DeviceInfoProvider::refreshed, &dlg, [&](bool ok, const QString &error) {
        listFailed = !ok;
        rows.clear();
        model->setRowCount(0);
        if (!ok) {
            status->setToolTip(Qt::convertFromPlainText(error));
            update();
            return;
        }
        status->setToolTip({});
        model->setRowCount(m_devices.order().size());
        for (const auto &serial : m_devices.order()) {
            const int row = rows.size();
            rows.insert(serial, row);
            setRow(row, m_devices.info(serial));
        }
        update();
    });
    connect(&m_devices, &DeviceInfoProvider::infoUpdated, &dlg, [&](const QString &serial) {
        if (rows.contains(serial))
            setRow(rows.value(serial), m_devices.info(serial));
        update();
    });
    connect(refresh, &QPushButton::clicked, &dlg, [&]() {
        preferred = proxy->index(list->currentIndex().row(), 0).data().toString();
        onRefreshDevices();
        update();
    });
    connect(close, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(snapshot, &QPushButton::clicked, &dlg, [&]() {
        m_book.snapshot(current(), values());
        status->setText(tr("Snapshot saved"));
        showDetails();
    });
    connect(history, &QPushButton::clicked, &dlg, [&]() { showHistory(&dlg, current(), snapshot->isEnabled() ? values() : QVariantMap()); });
    connect(copy, &QPushButton::clicked, &dlg, [&]() {
        const int row = list->currentIndex().row();
        if (row < 0)
            return;
        QStringList lines;
        for (int col = 0; col < fields.size(); ++col) {
            const QString text = proxy->index(row, col).data().toString();
            if (!text.isEmpty())
                lines << headers.at(col) + "\t" + text;
        }
        QApplication::clipboard()->setText(lines.join('\n'));
    });
    connect(save, &QPushButton::clicked, &dlg, [&]() {
        const auto path = QFileDialog::getSaveFileName(&dlg, tr("Export Device Info CSV"), "device_info.csv", "CSV (*.csv)");
        if (path.isEmpty())
            return;
        const auto error = saveTableCsv(path, csv.join(','), proxy, exportRole);
        if (!error.isEmpty())
            ToolPrompt::show(&dlg, tr("Export CSV"), error);
    });
    m_devices.setDetailed(true);
    onRefreshDevices();
    update();
    dlg.exec();
    m_devices.setDetailed(false);
}

void BatchToolDialog::showHistory(QWidget *parent, const QString &serial, const QVariantMap &latest)
{
    const auto saved = m_book.entry(serial).snapshots;
    if (saved.isEmpty())
        return;
    QDialog dlg(parent);
    dlg.setWindowTitle(tr("Snapshot history") + " · " + serial);
    dlg.resize(QSize(780, 520).boundedTo(screen()->availableGeometry().size() - QSize(24, 52)));
    auto layout = new QVBoxLayout(&dlg);
    auto bar = new QHBoxLayout;
    auto before = new QComboBox;
    auto after = new QComboBox;
    for (auto combo : { before, after }) {
        for (const auto &s : saved) {
            const auto entry = s.toMap();
            combo->addItem(entry.value("time").toDateTime().toLocalTime().toString("yyyy-MM-dd HH:mm:ss"), entry.value("fields"));
        }
    }
    if (!latest.isEmpty())
        after->insertItem(0, tr("Current values"), latest);
    else if (saved.size() > 1)
        before->setCurrentIndex(1);
    after->setCurrentIndex(0);
    auto changed = new QCheckBox(tr("Differences only"));
    bar->addWidget(before, 1);
    bar->addWidget(new QLabel(QStringLiteral("→")));
    bar->addWidget(after, 1);
    bar->addWidget(changed);
    layout->addLayout(bar);
    auto table = new QTableWidget(0, 3);
    table->setObjectName("snapshotTable");
    table->setHorizontalHeaderLabels({ tr("Field"), tr("Before"), tr("After") });
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->hide();
    table->setAlternatingRowColors(true);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(table);
    auto summary = new QLabel;
    layout->addWidget(summary);
    auto render = [&]() {
        table->setRowCount(0);
        const auto a = before->currentData().toMap(), b = after->currentData().toMap();
        const auto labels = b.value("_labels").toStringList(), keys = b.value("_keys").toStringList();
        int differences = 0;
        for (int i = 1; i < keys.size() - 1; ++i) {
            const auto left = a.value(keys[i]).toString(), right = b.value(keys[i]).toString();
            if (left == right && changed->isChecked())
                continue;
            differences += left != right;
            const int row = table->rowCount();
            table->insertRow(row);
            const QStringList items{ labels.value(i), left, right };
            for (int j = 0; j < items.size(); ++j) {
                auto item = new QTableWidgetItem(items[j].isEmpty() ? QStringLiteral("—") : items[j]);
                item->setToolTip(Qt::convertFromPlainText(item->text()));
                if (left != right && j == 2)
                    item->setForeground(QColor("#ffbe7a"));
                table->setItem(row, j, item);
            }
        }
        summary->setText(tr("%1 changed fields. The latest 10 snapshots are kept per connection.").arg(differences));
    };
    for (auto combo : { before, after })
        connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), &dlg, render);
    connect(changed, &QCheckBox::toggled, &dlg, render);
    render();
    dlg.exec();
}
