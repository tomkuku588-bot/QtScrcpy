#include "batchtooldialog.h"
#include "config.h"

#include "toolprompt.h"
#include <QComboBox>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTextDocument>
#include <QVBoxLayout>
#include <algorithm>

namespace
{
    class SavedDevicesView : public QTableWidget
    {
    public:
        SavedDevicesView() : QTableWidget(0, 8) {}

    protected:
        void resizeEvent(QResizeEvent *event) override
        {
            QTableWidget::resizeEvent(event);
            const int w = viewport()->width();
            setColumnHidden(2, w < 735);
            setColumnHidden(6, w < 920);
            setColumnHidden(7, w < 920);
        }
    };
} // namespace

void BatchToolDialog::fillGroupFilter(QComboBox *filter)
{
    QSignalBlocker block(filter);
    const auto previous = filter->currentData().toString();
    filter->clear();
    filter->addItem(tr("All devices"), QString());
    filter->addItem(tr("Favorites"), "favorites");
    filter->addItem(tr("Ungrouped"), "group/");
    for (const auto &name : m_book.groups())
        filter->addItem(name, "group/" + name);
    filter->setCurrentIndex(qMax(0, filter->findData(previous)));
}

void BatchToolDialog::showDeviceManager()
{
    if (isBusy())
        return;
    QString awaiting;
    bool connecting = false;
    QStringList selection;
    QDialog dlg(this);
    dlg.setObjectName("deviceManager");
    dlg.setWindowTitle(tr("Manage devices"));
    dlg.resize(QSize(1100, 560).boundedTo(screen()->availableGeometry().size() - QSize(24, 52)));
    auto layout = new QVBoxLayout(&dlg);
    auto top = new QHBoxLayout;
    auto group = new QComboBox;
    group->setObjectName("managedGroup");
    group->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    group->setMinimumContentsLength(8);
    fillGroupFilter(group);
    auto search = new QLineEdit;
    search->setObjectName("managedSearch");
    search->setPlaceholderText(tr("Alias, tag, group, model or serial"));
    auto link = new QComboBox;
    link->setObjectName("managedConnection");
    for (int i = 0; i < m_connectionFilter->count(); ++i)
        link->addItem(m_connectionFilter->itemText(i), m_connectionFilter->itemData(i));
    search->setClearButtonEnabled(true);
    auto refresh = new QPushButton(tr("Refresh"));
    top->addWidget(group);
    top->addWidget(link);
    top->addWidget(search, 1);
    top->addWidget(refresh);
    layout->addLayout(top);
    auto list = new SavedDevicesView;
    list->setObjectName("savedDevices");
    list->setHorizontalHeaderLabels({ tr("Alias"), tr("Group"), tr("Model"), tr("Serial"), tr("State"), tr("Last online"), tr("Tags"), tr("Latest action") });
    list->setSelectionBehavior(QAbstractItemView::SelectRows);
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list->verticalHeader()->hide();
    list->setWordWrap(false);
    list->setTextElideMode(Qt::ElideMiddle);
    list->setAlternatingRowColors(true);
    auto header = list->horizontalHeader();
    header->setMinimumSectionSize(54);
    for (int i = 0; i < 6; ++i)
        header->setSectionResizeMode(i, i < 4 ? QHeaderView::Stretch : QHeaderView::ResizeToContents);
    header->setSectionResizeMode(6, QHeaderView::Stretch);
    list->setColumnWidth(7, 162);
    list->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    layout->addWidget(list, 1);
    auto overview = new QLabel;
    overview->setObjectName("deviceOverview");
    overview->setTextFormat(Qt::PlainText);
    overview->setWordWrap(true);
    overview->setTextInteractionFlags(Qt::TextSelectableByMouse);
    overview->setMaximumHeight(overview->fontMetrics().lineSpacing() * 2 + 6);
    layout->addWidget(overview);
    auto line = new QHBoxLayout;
    auto rename = new QPushButton(tr("Edit alias"));
    rename->setObjectName("editAlias");
    auto changeGroup = new QPushButton(tr("Set group"));
    changeGroup->setObjectName("setGroup");
    auto favorite = new QPushButton;
    favorite->setObjectName("favorite");
    auto forget = new QPushButton(tr("Forget"));
    forget->setToolTip(tr("Deleting a record also removes its tags and snapshots. The main window alias is kept."));
    auto count = new QLabel;
    auto tags = new QPushButton(tr("Tags"));
    tags->setObjectName("setTags");
    auto history = new QPushButton(tr("Snapshot history"));
    history->setObjectName("snapshotHistory");
    for (auto btn : { rename, changeGroup, tags, favorite, forget })
        line->addWidget(btn);
    line->addStretch();
    line->addWidget(count);
    layout->addLayout(line);
    auto note = new QLabel;
    note->setTextFormat(Qt::PlainText);
    note->setWordWrap(true);
    note->setObjectName("fileHint");
    layout->addWidget(note);
    auto bottom = new QHBoxLayout;
    auto reconnect = new QPushButton(tr("Reconnect"));
    reconnect->setObjectName("reconnect");
    auto use = new QPushButton;
    use->setObjectName("useDevices");
    auto close = new QPushButton(tr("Close"));
    bottom->addWidget(reconnect);
    bottom->addWidget(history);
    bottom->addStretch();
    bottom->addWidget(use);
    bottom->addWidget(close);
    layout->addLayout(bottom);
    for (auto button : dlg.findChildren<QPushButton *>())
        button->setAutoDefault(false);

    auto selected = [&]() {
        QStringList ids;
        for (const auto &index : list->selectionModel()->selectedRows())
            if (!list->isRowHidden(index.row()))
                ids << list->item(index.row(), 3)->text();
        return ids;
    };
    auto online = [&]() {
        QStringList ids;
        for (const auto &s : selected())
            if (m_devices.info(s).online())
                ids << s;
        return m_devices.preferred(ids);
    };
    auto allStarred = [&]() {
        for (const auto &s : selected())
            if (!m_book.entry(s).favorite)
                return false;
        return true;
    };
    auto buttons = [&]() {
        const auto ids = selected();
        const auto id = ids.value(0);
        const auto n = online().size();
        const bool idle = !connecting && !m_devices.refreshing() && awaiting.isEmpty();
        const bool one = idle && ids.size() == 1;
        const bool editable = idle && !ids.isEmpty();
        const auto saved = m_book.entry(id);
        QStringList detail;
        if (ids.size() == 1) {
            if (!saved.model.isEmpty())
                detail << QString(saved.model).replace('_', ' ');
            if (!saved.tags.isEmpty())
                detail << tr("Tags") + "  " + saved.tags.join(" / ");
            if (!saved.lastResult.isEmpty())
                detail << tr("Latest action") + "  " + saved.lastResult + "  " + saved.operated.toLocalTime().toString("MM-dd HH:mm");
        }
        overview->setText(detail.join("     "));
        overview->setToolTip(Qt::convertFromPlainText(detail.join('\n')));
        overview->setVisible(!detail.isEmpty());
        rename->setEnabled(one);
        changeGroup->setEnabled(editable);
        tags->setEnabled(editable);
        history->setEnabled(one && !m_book.entry(id).snapshots.isEmpty());
        favorite->setEnabled(editable);
        favorite->setText(ids.isEmpty() || !allStarred() ? tr("Add favorite") : tr("Remove favorite"));
        forget->setEnabled(one && !n);
        use->setText(tr("Select online (%1)").arg(n));
        use->setEnabled(idle && n > 0);
        reconnect->setEnabled(one && !n && m_book.canReconnect(id));
        refresh->setEnabled(idle);
        count->setText(tr("Selected %1 / %2").arg(ids.size()).arg(list->rowCount()));
    };
    auto populate = [&]() {
        const auto ids = selected();
        QSignalBlocker block(list);
        list->setRowCount(0);
        fillGroupFilter(group);
        auto serials = m_book.serials();
        std::sort(serials.begin(), serials.end(), [&](const QString &a, const QString &b) {
            const auto x = m_book.entry(a), y = m_book.entry(b);
            if (x.favorite != y.favorite)
                return x.favorite;
            if (x.seen != y.seen)
                return x.seen > y.seen;
            return a < b;
        });
        for (const auto &serial : serials) {
            const auto d = m_book.entry(serial);
            const auto device = m_devices.info(serial);
            const auto alias = DeviceBook::alias(serial);
            const auto connection = DeviceInfo::connection(serial);
            if (link->currentIndex() && connection != link->currentData().toString())
                continue;
            const QString haystack = alias + " " + d.group + " " + d.model + " " + serial + " " + d.tags.join(' ');
            if (!m_book.matches(serial, group->currentData().toString()) || !haystack.contains(search->text().trimmed(), Qt::CaseInsensitive))
                continue;
            const QString state = device.online()                                                     ? tr("Online")
                                  : (device.state == "unauthorized" || device.state == "authorizing") ? tr("Awaiting authorization")
                                                                                                      : tr("Offline");
            const QStringList values = { (d.favorite ? QStringLiteral("★ ") : QString()) + (alias.isEmpty() ? tr("No alias") : alias),
                                         d.group.isEmpty() ? tr("Ungrouped") : d.group,
                                         QString(d.model).replace('_', ' '),
                                         serial,
                                         connection + " · " + (m_devices.usbPeer(serial).isEmpty() ? state : tr("Also on USB")),
                                         d.seen.toLocalTime().toString("yyyy-MM-dd HH:mm"),
                                         d.tags.join("  "),
                                         d.lastResult };
            const int row = list->rowCount();
            list->insertRow(row);
            for (int col = 0; col < values.size(); ++col) {
                auto item = new QTableWidgetItem(values.at(col));
                item->setToolTip(Qt::convertFromPlainText(
                    col == 7 && d.operated.isValid() ? d.operated.toLocalTime().toString("yyyy-MM-dd HH:mm:ss") + "\n" + d.lastResult : values.at(col)));
                list->setItem(row, col, item);
            }
            if (ids.contains(serial))
                list->selectionModel()->select(list->model()->index(row, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
        }
        buttons();
    };
    auto confirm
        = [&](const QString &message, const QString &action) { return ToolPrompt::show(&dlg, tr("Manage devices"), message, action) == ToolPrompt::Primary; };
    connect(group, QOverload<int>::of(&QComboBox::currentIndexChanged), &dlg, populate);
    connect(search, &QLineEdit::textChanged, &dlg, populate);
    connect(link, QOverload<int>::of(&QComboBox::currentIndexChanged), &dlg, populate);
    connect(tags, &QPushButton::clicked, &dlg, [&]() {
        const auto ids = selected();
        if (ids.isEmpty())
            return;
        bool ok = false;
        const QString value = QInputDialog::getText(
            &dlg,
            tr("Tags"),
            tr("Replace tags on %1 device(s). Separate with commas. Clear to remove.").arg(ids.size()),
            QLineEdit::Normal,
            ids.size() == 1 ? m_book.entry(ids.first()).tags.join(", ") : QString(),
            &ok);
        if (ok) {
            m_book.setTags(ids, value);
            populate();
        }
    });
    connect(history, &QPushButton::clicked, &dlg, [&]() { showHistory(&dlg, selected().value(0)); });
    connect(list, &QTableWidget::itemSelectionChanged, &dlg, buttons);
    connect(rename, &QPushButton::clicked, &dlg, [&]() {
        const auto id = selected().value(0);
        if (id.isEmpty())
            return;
        bool ok = false;
        auto name
            = QInputDialog::getText(&dlg, tr("Edit alias"), tr("Alias shared with the main window"), QLineEdit::Normal, DeviceBook::alias(id), &ok).trimmed();
        if (!ok)
            return;
        Config::getInstance().setNickName(id, name.isEmpty() ? "Phone" : name);
        populate();
    });
    connect(changeGroup, &QPushButton::clicked, &dlg, [&]() {
        const auto ids = selected();
        if (ids.isEmpty())
            return;
        QInputDialog input(&dlg);
        input.setWindowTitle(tr("Set group"));
        input.setLabelText(tr("Choose or type a group for %1 devices. Clear to ungroup.").arg(ids.size()));
        input.setComboBoxItems(QStringList{ QString() } + m_book.groups());
        input.setComboBoxEditable(true);
        if (ids.size() == 1)
            input.setTextValue(m_book.entry(ids.first()).group);
        if (input.exec() != QDialog::Accepted)
            return;
        m_book.setGroup(ids, input.textValue());
        populate();
    });
    connect(favorite, &QPushButton::clicked, &dlg, [&]() {
        m_book.setFavorite(selected(), !allStarred());
        populate();
    });
    connect(forget, &QPushButton::clicked, &dlg, [&]() {
        const auto serial = selected().value(0);
        if (!serial.isEmpty() && !m_devices.info(serial).online()
            && confirm(serial + "\n" + tr("Deleting a record also removes its tags and snapshots. The main window alias is kept."), tr("Forget"))) {
            m_book.forget(serial);
            populate();
        }
    });
    connect(use, &QPushButton::clicked, &dlg, [&]() {
        selection = online();
        if (!selection.isEmpty())
            dlg.accept();
    });
    connect(close, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(refresh, &QPushButton::clicked, &dlg, [&]() {
        onRefreshDevices();
        buttons();
    });
    connect(&m_devices, &DeviceInfoProvider::refreshed, &dlg, [&](bool ok, const QString &) {
        if (!ok) {
            note->setText(tr("Failed to refresh. Check ADB and retry."));
        } else if (!awaiting.isEmpty()) {
            if (m_devices.info(awaiting).online()) {
                note->setText(tr("%1 is online").arg(awaiting));
                emit deviceReconnected();
            } else {
                note->setText(tr("Not online yet. Check authorization on the device and refresh."));
            }
        }
        awaiting.clear();
        populate();
    });
    connect(reconnect, &QPushButton::clicked, &dlg, [&]() {
        const auto address = selected().value(0);
        if (connecting || !m_book.canReconnect(address) || m_devices.info(address).online())
            return;
        if (!confirm(tr("Reconnect to saved address %1. Check that it still belongs to your device.").arg(address), tr("Reconnect")))
            return;
        connecting = true;
        buttons();
        note->setText(tr("Connecting to %1…").arg(address));
        auto cmd = new ToolCommand(&dlg);
        connect(cmd, &ToolCommand::completed, &dlg, [&, cmd, address](ToolCommand::Outcome outcome) {
            connecting = false;
            cmd->deleteLater();
            const QString result = cmd->output();
            if (outcome == ToolCommand::Success && (result == "connected to " + address || result == "already connected to " + address)) {
                awaiting = address;
                note->setText(tr("Checking devices…"));
                onRefreshDevices();
            } else {
                note->setText(tr("Reconnect failed. Check the address and wireless debugging on the device."));
            }
            buttons();
        });
        cmd->start({}, { "connect", address }, 15000);
    });
    note->setText(tr("Select several rows to group them. Reconnection is available for saved wireless favorites."));
    populate();
    dlg.exec();
    fillGroupFilter(m_groupFilter);
    useDevices(selection);
}

void BatchToolDialog::useDevices(const QStringList &selection)
{
    if (!selection.isEmpty()) {
        m_groupFilter->setCurrentIndex(0);
        m_connectionFilter->setCurrentIndex(0);
        m_search->clear();
        QSignalBlocker guard(m_deviceList);
        for (int row = 0; row < m_deviceList->count(); ++row) {
            auto item = m_deviceList->item(row);
            const auto serial = item->data(Qt::UserRole).toString();
            item->setCheckState(selection.contains(serial) && m_devices.info(serial).online() ? Qt::Checked : Qt::Unchecked);
        }
    }
    updateDevices();
    filterDevices();
}
