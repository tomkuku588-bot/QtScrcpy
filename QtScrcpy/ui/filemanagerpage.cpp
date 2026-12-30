#include "batchtooldialog.h"
#include "filetransfer.h"

#include <QComboBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileSystemModel>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QTableWidget>
#include <QTextDocument>
#include <QTreeView>
#include <QVBoxLayout>
#include <algorithm>

using namespace batch;

namespace
{
    // Elide only the presentation. Copy, keyboard navigation and path validation use the full text.
    class PathEdit final : public QLineEdit
    {
    protected:
        void paintEvent(QPaintEvent *event) override
        {
            const auto area = contentsRect().adjusted(3, 0, -3, 0);
            const auto value = text();
            if (hasFocus() || hasSelectedText() || fontMetrics().horizontalAdvance(value) <= area.width())
                return QLineEdit::paintEvent(event);
            QPainter p(this);
            p.setPen(palette().color(QPalette::Text));
            p.drawText(area, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, fontMetrics().elidedText(value, Qt::ElideMiddle, area.width()));
        }
    };

    class LocalFileModel final : public QFileSystemModel
    {
    public:
        using QFileSystemModel::QFileSystemModel;
        QVariant headerData(int column, Qt::Orientation orientation, int role) const override
        {
            if (orientation == Qt::Horizontal && role == Qt::DisplayRole) {
                if (column == 0)
                    return BatchToolDialog::tr("Name");
                if (column == 1)
                    return BatchToolDialog::tr("Size");
                if (column == 3)
                    return BatchToolDialog::tr("Modified");
            }
            return QFileSystemModel::headerData(column, orientation, role);
        }
        QVariant data(const QModelIndex &index, int role) const override
        {
            if (role == Qt::DisplayRole && index.column() == 3)
                return lastModified(index).toString("yyyy-MM-dd HH:mm");
            if (role == Qt::DisplayRole && index.column() == 1 && !isDir(index))
                return QLocale().formattedDataSize(size(index));
            return QFileSystemModel::data(index, role);
        }
    };
} // namespace

class BatchToolDialog::FilePane final : public QWidget
{
public:
    explicit FilePane(BatchToolDialog *owner);
    void sync(const QStringList &serials);

private:
    static QString tr(const char *s)
    {
        return BatchToolDialog::tr(s);
    }
    struct Side
    {
        QComboBox *path;
        QPushButton *create, *rename, *remove;
        QLabel *info;
    };
    QWidget *browser(bool remote);
    bool eventFilter(QObject *watched, QEvent *event) override;
    void refreshControls();
    void localPath(const QString &path, bool refresh = false);
    void remotePath(const QString &path);
    void stopListing();
    void populate();
    void upload(bool all);
    void remoteAction(Action action);
    void localAction(Action action);
    QString askName(const QString &current, bool remote);
    QStringList localFiles() const;
    QVector<FileEntry> selectedEntries() const;
    void report(const QString &message);
    BatchToolDialog *dialog;
    Side left, right;
    QComboBox *device;
    QTreeView *localView = nullptr;
    QFileSystemModel *model = nullptr;
    QTableWidget *remoteView = nullptr;
    QPushButton *send, *receive, *distribute;
    QVector<FileEntry> entries;
    QString local, remote = "/sdcard", serial, transport, previous;
    ToolCommand *listing = nullptr;
    bool loaded = false;
    bool pendingRefresh = false;
};

BatchToolDialog::FilePane::FilePane(BatchToolDialog *owner) : dialog(owner)
{
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(9);
    auto links = new QHBoxLayout(dialog->m_fileActions);
    links->setContentsMargins(0, 0, 0, 0);
    send = new QPushButton(tr("Upload →"));
    send->setObjectName("uploadFile");
    receive = new QPushButton(tr("← Download"));
    receive->setObjectName("downloadFile");
    distribute = new QPushButton;
    distribute->setObjectName("sendToSelected");
    send->setToolTip(tr("Upload to the current device only"));
    receive->setToolTip(tr("Download to the open local folder"));
    distribute->setToolTip(tr("Use the same target folder on every selected device"));
    auto hint = new QLabel(tr("Existing files are kept"));
    hint->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    hint->setObjectName("fileHint");
    links->addWidget(hint);
    links->addSpacing(6);
    links->addWidget(distribute);
    connect(send, &QPushButton::clicked, this, [this]() { upload(false); });
    connect(distribute, &QPushButton::clicked, this, [this]() { upload(true); });
    connect(receive, &QPushButton::clicked, this, [this]() { remoteAction(Action::Download); });
    auto split = new QSplitter;
    split->setChildrenCollapsible(false);
    split->setHandleWidth(14);
    split->setObjectName("fileColumns");
    split->addWidget(browser(false));
    split->addWidget(browser(true));
    split->setSizes({ 400, 400 });
    layout->addWidget(split, 1);
    connect(device, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
        previous = device->currentData().toString();
        sync(dialog->selectedSerials());
    });
    connect(localView, &QTreeView::activated, this, [this](const QModelIndex &index) {
        if (model->isDir(index))
            localPath(model->filePath(index));
    });
    connect(remoteView, &QTableWidget::cellActivated, this, [this](int row, int) {
        if (row >= 0 && row < entries.size() && entries[row].directory)
            remotePath(files::join(remote, entries[row].name));
    });
    connect(remoteView, &QTableWidget::itemSelectionChanged, this, &FilePane::refreshControls);
}

QWidget *BatchToolDialog::FilePane::browser(bool isRemote)
{
    auto &side = isRemote ? right : left;
    auto pane = new QFrame;
    pane->setObjectName(isRemote ? "remoteBrowser" : "localBrowser");
    auto layout = new QVBoxLayout(pane);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(10);
    auto header = new QHBoxLayout;
    auto title = new QLabel(isRemote ? tr("Current device") : tr("Local"));
    title->setObjectName("fileTitle");
    header->addWidget(title);
    if (isRemote) {
        device = new QComboBox;
        device->setObjectName("fileDevice");
        device->setAccessibleName(tr("Current device"));
        device->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        header->addWidget(device, 1);
    } else {
        auto browse = new QPushButton(tr("Choose folder"));
        header->addStretch();
        header->addWidget(browse);
        connect(browse, &QPushButton::clicked, this, [this]() {
            const auto dir = QFileDialog::getExistingDirectory(this, tr("Choose folder"), local);
            if (!dir.isEmpty())
                localPath(dir);
        });
    }
    header->addWidget(isRemote ? receive : send);
    layout->addLayout(header);
    auto path = new QHBoxLayout;
    auto up = new QPushButton(QIcon(":/image/center/up.svg"), QString());
    auto reload = new QPushButton(QIcon(":/image/center/refresh.svg"), QString());
    up->setAccessibleName(tr("Up"));
    reload->setAccessibleName(tr("Refresh"));
    up->setToolTip(tr("Up") + "  Alt+↑");
    reload->setToolTip(tr("Refresh") + "  F5");
    for (auto b : { up, reload }) {
        b->setObjectName("fileNavButton");
        b->setFixedSize(32, 32);
    }
    side.path = new QComboBox;
    side.path->setObjectName(isRemote ? "devicePath" : "localPath");
    side.path->setLineEdit(new PathEdit);
    side.path->setAccessibleName(isRemote ? tr("Device folder") : tr("Local folder"));
    side.path->lineEdit()->setAccessibleName(side.path->accessibleName());
    side.path->setInsertPolicy(QComboBox::NoInsert);
    side.path->setCompleter(nullptr);
    side.path->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    if (isRemote)
        side.path->addItems({ "/sdcard", "/sdcard/Download", "/sdcard/DCIM", "/sdcard/Documents", "/data/local/tmp", "/" });
    else {
        side.path->addItem(QDir::homePath());
        for (const auto loc : { QStandardPaths::DesktopLocation, QStandardPaths::DocumentsLocation, QStandardPaths::DownloadLocation }) {
            const auto dir = QStandardPaths::writableLocation(loc);
            if (QFileInfo(dir).isDir())
                side.path->addItem(dir);
        }
        for (const auto &root : QDir::drives())
            side.path->addItem(root.absoluteFilePath());
    }
    path->addWidget(up);
    path->addWidget(side.path, 1);
    path->addWidget(reload);
    layout->addLayout(path);
    auto box = side.path;
    auto shortcut = [pane](const QKeySequence &key) {
        auto sc = new QShortcut(key, pane);
        sc->setContext(Qt::WidgetWithChildrenShortcut);
        return sc;
    };
    connect(shortcut(QKeySequence(Qt::ALT + Qt::Key_Up)), &QShortcut::activated, up, &QPushButton::click);
    connect(shortcut(QKeySequence(Qt::Key_F5)), &QShortcut::activated, reload, &QPushButton::click);
    connect(shortcut(QKeySequence(Qt::CTRL + Qt::Key_L)), &QShortcut::activated, box, [box]() {
        box->setFocus();
        box->lineEdit()->selectAll();
    });
    auto go = [this, isRemote, box]() {
        if (isRemote)
            remotePath(box->currentText());
        else
            localPath(box->currentText());
    };
    connect(side.path->lineEdit(), &QLineEdit::returnPressed, this, go);
    connect(side.path, QOverload<int>::of(&QComboBox::activated), this, go);
    connect(side.path->lineEdit(), &QLineEdit::textEdited, this, &FilePane::refreshControls);
    connect(side.path->lineEdit(), &QLineEdit::editingFinished, this, [box]() { box->lineEdit()->deselect(); });
    connect(up, &QPushButton::clicked, this, [this, isRemote]() {
        if (isRemote)
            remotePath(remote.left(qMax(1, remote.lastIndexOf('/'))));
        else {
            QDir dir(local);
            if (dir.cdUp())
                localPath(dir.absolutePath());
        }
    });
    connect(reload, &QPushButton::clicked, this, [this, isRemote]() {
        if (isRemote)
            remotePath(remote);
        else
            localPath(local, true);
    });
    QAbstractItemView *view;
    if (isRemote) {
        remoteView = new QTableWidget(0, 3);
        remoteView->setObjectName("deviceFiles");
        remoteView->setHorizontalHeaderLabels({ tr("Name"), tr("Size"), tr("Modified") });
        remoteView->verticalHeader()->hide();
        remoteView->verticalHeader()->setDefaultSectionSize(34);
        remoteView->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        remoteView->horizontalHeader()->setMinimumSectionSize(100);
        remoteView->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        remoteView->setColumnWidth(1, 100);
        remoteView->setColumnWidth(2, 140);
        remoteView->setShowGrid(false);
        view = remoteView;
    } else {
        localView = new QTreeView;
        localView->setObjectName("localFiles");
        localView->setRootIsDecorated(false);
        localView->setItemsExpandable(false);
        localView->setUniformRowHeights(true);
        localView->setSortingEnabled(true);
        localView->sortByColumn(0, Qt::AscendingOrder);
        view = localView;
    }
    view->setAccessibleName(isRemote ? tr("Device folder") : tr("Local folder"));
    view->installEventFilter(this);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setAlternatingRowColors(true);
    view->setMinimumHeight(105);
    layout->addWidget(view, 1);
    side.info = new QLabel;
    side.info->setObjectName("fileSelection");
    side.info->setTextFormat(Qt::PlainText);
    side.info->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout->addWidget(side.info);
    auto actions = new QHBoxLayout;
    side.create = new QPushButton(tr("New folder"));
    side.rename = new QPushButton(tr("Rename"));
    side.remove = new QPushButton(isRemote ? tr("Delete") : tr("Move to trash"));
    side.remove->setObjectName("removeFile");
    actions->addWidget(side.create);
    actions->addWidget(side.rename);
    actions->addStretch();
    actions->addWidget(side.remove);
    layout->addLayout(actions);
    auto act = [this, isRemote](Action action) {
        if (isRemote)
            remoteAction(action);
        else
            localAction(action);
    };
    connect(side.create, &QPushButton::clicked, this, [act]() { act(Action::MakeDirectory); });
    connect(side.rename, &QPushButton::clicked, this, [act]() { act(Action::Rename); });
    connect(side.remove, &QPushButton::clicked, this, [act]() { act(Action::Remove); });
    return pane;
}

bool BatchToolDialog::FilePane::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Resize) {
        if (watched == localView && model) {
            localView->setColumnHidden(3, localView->width() < 430);
            localView->setColumnHidden(1, localView->width() < 280);
        }
        if (watched == remoteView) {
            remoteView->setColumnHidden(2, remoteView->width() < 430);
            remoteView->setColumnHidden(1, remoteView->width() < 280);
        }
    }
    return QWidget::eventFilter(watched, event);
}

void BatchToolDialog::FilePane::localPath(const QString &path, bool refresh)
{
    auto dir = QDir::cleanPath(QDir::fromNativeSeparators(path));
    if (!QDir::isAbsolutePath(dir) || !QFileInfo(dir).isDir() || !QFileInfo(dir).isReadable()) {
        left.info->setText(tr("Cannot open local directory"));
        left.path->lineEdit()->selectAll();
        return;
    }
    if (!model || refresh) {
        auto old = localView->selectionModel();
        if (model)
            model->deleteLater();
        model = new LocalFileModel(this);
        model->setReadOnly(true);
        model->setFilter(QDir::AllEntries | QDir::NoDotAndDotDot);
        localView->setModel(model);
        if (old)
            old->deleteLater();
        localView->header()->setStretchLastSection(false);
        localView->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        localView->header()->setMinimumSectionSize(100);
        localView->hideColumn(2);
        localView->setColumnWidth(1, 100);
        localView->setColumnWidth(3, 140);
        localView->setColumnHidden(3, localView->width() < 430);
        localView->setColumnHidden(1, localView->width() < 280);
        connect(localView->selectionModel(), &QItemSelectionModel::selectionChanged, this, &FilePane::refreshControls);
        connect(model, &QFileSystemModel::directoryLoaded, this, &FilePane::refreshControls);
        connect(model, &QFileSystemModel::rowsInserted, this, &FilePane::refreshControls);
        connect(model, &QFileSystemModel::rowsRemoved, this, &FilePane::refreshControls);
    }
    local = dir;
    left.path->setEditText(local);
    left.path->setToolTip(Qt::convertFromPlainText(local + "   Ctrl+L"));
    localView->clearSelection();
    localView->setRootIndex(model->setRootPath(local));
    refreshControls();
}

void BatchToolDialog::FilePane::stopListing()
{
    if (!listing)
        return;
    listing->disconnect(this);
    listing->cancel();
    listing->deleteLater();
    listing = nullptr;
}
void BatchToolDialog::FilePane::sync(const QStringList &serials)
{
    if (dialog->isBusy() && dialog->m_options->currentIndex() == Files) {
        stopListing();
        pendingRefresh = true;
        return;
    }
    if (!model && serials.isEmpty() && dialog->m_options->currentIndex() != Files)
        return;
    if (!model && dialog->m_options->currentIndex() == Files && dialog->isVisible()) {
        auto dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        localPath(QFileInfo(dir).isDir() ? dir : QDir::homePath());
    }
    const QString id = serials.contains(previous) ? previous : serials.value(0);
    const auto link = dialog->m_devices.info(id).transport;
    {
        QSignalBlocker guard(device);
        int index = 0;
        for (const auto &s : serials) {
            const auto alias = DeviceBook::alias(s);
            const auto label = alias.isEmpty() ? s : alias + " · " + s;
            if (index == device->count())
                device->addItem(label, s);
            else if (device->itemData(index) != s || device->itemText(index) != label) {
                device->setItemText(index, label);
                device->setItemData(index, s);
            }
            ++index;
        }
        while (device->count() > index)
            device->removeItem(device->count() - 1);
        if (id.isEmpty())
            device->addItem(tr("Select an online device"));
        else
            device->setCurrentIndex(device->findData(id));
        device->setToolTip(Qt::convertFromPlainText(device->currentText()));
    }
    if (!id.isEmpty())
        previous = id;
    if (pendingRefresh || id != serial || link != transport) {
        pendingRefresh = false;
        serial = id;
        transport = link;
        remotePath(remote);
    }
    if (id.isEmpty())
        right.info->setText(tr("Select an online device"));
    refreshControls();
}

void BatchToolDialog::FilePane::remotePath(const QString &path)
{
    QString dir = path;
    while (dir.size() > 1 && dir.endsWith('/'))
        dir.chop(1);
    if (!files::validPath(dir)) {
        right.info->setText(tr("Invalid file name or path"));
        right.path->lineEdit()->selectAll();
        return;
    }
    stopListing();
    loaded = false;
    remote = dir;
    right.path->setEditText(remote);
    right.path->setToolTip(Qt::convertFromPlainText(remote + "   Ctrl+L"));
    entries.clear();
    remoteView->setRowCount(0);
    refreshControls();
    if (serial.isEmpty())
        return;
    right.info->setText(tr("Loading…"));
    right.info->setToolTip({});
    listing = new ToolCommand(this);
    listing->setOutputLimit(8 * 1024 * 1024);
    connect(listing, &ToolCommand::completed, this, [this](ToolCommand::Outcome code) {
        auto cmd = listing;
        listing = nullptr;
        cmd->deleteLater();
        if (code != ToolCommand::Success || !cmd->error().isEmpty() || cmd->truncated() || !files::parseList(cmd->standardOutput(), entries)) {
            auto error = code == ToolCommand::Timeout ? tr("Timed out") : friendlyError(cmd->error());
            if (error.isEmpty())
                error = tr("Incomplete or unsupported directory listing");
            right.info->setText(error.section('\n', 0, 0));
            right.info->setToolTip(Qt::convertFromPlainText(error));
            return;
        }
        populate();
    });
    listing->startOnDevice(serial, transport, { "shell", "-T", files::listCommand(dir) }, 30000);
}
void BatchToolDialog::FilePane::populate()
{
    std::sort(entries.begin(), entries.end(), [](const FileEntry &a, const FileEntry &b) {
        return a.directory != b.directory ? a.directory : a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    QSignalBlocker guard(remoteView);
    remoteView->setUpdatesEnabled(false);
    remoteView->setRowCount(entries.size());
    const auto folder = style()->standardIcon(QStyle::SP_DirIcon);
    const auto file = style()->standardIcon(QStyle::SP_FileIcon);
    for (int row = 0; row < entries.size(); ++row) {
        const auto &e = entries[row];
        auto name = new QTableWidgetItem(e.directory ? folder : file, e.name);
        name->setToolTip(Qt::convertFromPlainText(e.name));
        remoteView->setItem(row, 0, name);
        auto size = new QTableWidgetItem(e.regular ? QLocale().formattedDataSize(e.size) : QString());
        size->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        remoteView->setItem(row, 1, size);
        const auto date = QDateTime::fromSecsSinceEpoch(e.modified);
        auto modified = new QTableWidgetItem(date.toString("yyyy-MM-dd HH:mm"));
        modified->setToolTip(date.toString("yyyy-MM-dd HH:mm:ss"));
        remoteView->setItem(row, 2, modified);
        if (!e.directory && !e.regular)
            for (int i = 0; i < 3; ++i)
                remoteView->item(row, i)->setFlags(Qt::NoItemFlags);
    }
    remoteView->setUpdatesEnabled(true);
    loaded = true;
    refreshControls();
}

void BatchToolDialog::FilePane::refreshControls()
{
    const int n = model ? localView->selectionModel()->selectedRows().size() : 0;
    const int m = remoteView->selectionModel()->selectedRows().size();
    const bool here = model && local == QDir::fromNativeSeparators(left.path->currentText());
    const bool there = loaded && remote == right.path->currentText();
    send->setEnabled(n && here && there);
    receive->setEnabled(m && here && there);
    distribute->setText(tr("Distribute to selected (%1)").arg(serial.isEmpty() ? 0 : device->count()));
    distribute->setEnabled(send->isEnabled() && device->count() > 1);
    left.create->setEnabled(here);
    left.rename->setEnabled(here && n == 1);
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    left.remove->setEnabled(here && n);
#else
    left.remove->hide();
#endif
    right.create->setEnabled(there);
    right.rename->setEnabled(there && m == 1);
    right.remove->setEnabled(there && m);
    const auto count = tr("%1 items   ·   %2 selected");
    if (model)
        left.info->setText(here ? count.arg(model->rowCount(localView->rootIndex())).arg(n) : tr("Press Enter to open this path"));
    if (loaded)
        right.info->setText(there ? count.arg(entries.size()).arg(m) : tr("Press Enter to open this path"));
}

void BatchToolDialog::FilePane::report(const QString &message)
{
    dialog->m_summary->setText(message.section('\n', 0, 0));
    dialog->m_summary->setToolTip(Qt::convertFromPlainText(message));
}
QStringList BatchToolDialog::FilePane::localFiles() const
{
    QStringList paths;
    for (const auto &index : localView->selectionModel()->selectedRows())
        if (index.parent() == localView->rootIndex())
            paths << model->filePath(index);
    return paths;
}
QVector<FileEntry> BatchToolDialog::FilePane::selectedEntries() const
{
    QVector<FileEntry> result;
    for (const auto &index : remoteView->selectionModel()->selectedRows())
        if (index.row() < entries.size())
            result << entries.at(index.row());
    return result;
}
void BatchToolDialog::FilePane::upload(bool all)
{
    if (!send->isEnabled() || dialog->isBusy())
        return;
    const auto targets = all ? dialog->selectedSerials() : QStringList{ serial };
    const auto paths = localFiles();
    QVector<Task> tasks;
    for (const auto &id : targets) {
        for (const auto &path : paths) {
            const QFileInfo info(path);
            Task t;
            t.id = dialog->m_nextId++;
            t.action = Action::Upload;
            t.serial = id;
            t.transport = dialog->m_devices.info(id).transport;
            t.target = path;
            t.directory = files::join(remote, info.fileName());
            t.folder = info.isDir();
            t.fileStamp = files::localStamp(info);
            tasks << t;
        }
    }
    dialog->prepare(tasks, false);
}
QString BatchToolDialog::FilePane::askName(const QString &current, bool onDevice)
{
    bool ok;
    const auto input = QInputDialog::getText(
        this,
        current.isEmpty() ? tr("New folder") : tr("Rename"),
        onDevice ? tr("Device name for this item") : tr("Local name for this item"),
        QLineEdit::Normal,
        current,
        &ok);
    if (!ok || input == current)
        return {};
    if (onDevice ? files::validName(input) : files::localName(input))
        return input;
    report(tr("Invalid file name or path"));
    return {};
}
void BatchToolDialog::FilePane::remoteAction(Action action)
{
    if (serial.isEmpty() || !loaded || dialog->isBusy())
        return;
    auto selected = selectedEntries();
    if (action == Action::MakeDirectory)
        selected = { FileEntry() };
    if (selected.isEmpty())
        return;
    const auto id = serial, link = transport;
    QString name;
    if (action == Action::Rename || action == Action::MakeDirectory) {
        name = askName(selected.first().name, true);
        if (name.isEmpty() || serial != id || link != transport)
            return;
    }
    QVector<Task> tasks;
    for (const auto &e : selected) {
        Task t;
        t.id = dialog->m_nextId++;
        t.serial = id;
        t.transport = link;
        t.action = action;
        t.folder = e.directory;
        t.fileStamp = e.stamp;
        t.target = files::join(remote, action == Action::MakeDirectory ? name : e.name);
        if (action == Action::Rename)
            t.directory = files::join(remote, name);
        if (action == Action::Download)
            t.directory = files::join(local, e.name);
        tasks << t;
    }
    dialog->prepare(tasks, false);
}

void BatchToolDialog::FilePane::localAction(Action action)
{
    const auto paths = localFiles();
    if (action != Action::MakeDirectory && paths.isEmpty())
        return;
    if (action == Action::Remove) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
        QMessageBox prompt(
            QMessageBox::Warning, tr("Move to trash"), tr("Move %1 local items to the trash?").arg(paths.size()), QMessageBox::Yes | QMessageBox::Cancel, this);
        prompt.setDetailedText(paths.join('\n'));
        prompt.setDefaultButton(QMessageBox::Cancel);
        if (prompt.exec() != QMessageBox::Yes)
            return;
        QStringList failed;
        for (const auto &path : paths)
            if (!QFile::moveToTrash(path))
                failed << path;
        if (!failed.isEmpty())
            report(tr("Cannot move to trash") + ": " + failed.join('\n'));
#endif
    } else {
        const auto name = askName(action == Action::Rename ? QFileInfo(paths.first()).fileName() : QString(), false);
        if (name.isEmpty())
            return;
        QDir dir(local);
        const QFileInfo target(dir, name);
        if (target.exists() || target.isSymLink())
            return report(tr("Destination already exists"));
        if (action == Action::Rename ? !dir.rename(paths.first(), target.filePath()) : !dir.mkdir(name))
            report(tr("Operation failed") + " · " + name);
    }
    localPath(local, true);
}

QWidget *BatchToolDialog::buildFileManager()
{
    return m_fileManager = new FilePane(this);
}

void BatchToolDialog::syncFileManager(const QStringList &serials)
{
    m_fileManager->sync(serials);
}
