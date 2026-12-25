#include <QCheckBox>
#include <QCloseEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSpinBox>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>

#include "batchtooldialog.h"
#include "config.h"

BatchToolDialog::BatchToolDialog(QWidget *parent) : QDialog(parent)
{
    initUi();
    setAcceptDrops(true);

    m_lastDir = Config::getInstance().getBatchLastDir();
    if (!m_lastDir.isEmpty() && !QFileInfo(m_lastDir).isDir()) {
        m_lastDir.clear();
    }

    connect(&m_enumAdb, &qsc::AdbProcess::adbProcessResult, this, [this](qsc::AdbProcess::ADB_EXEC_RESULT result) {
        if (result == qsc::AdbProcess::AER_SUCCESS_EXEC) {
            populateDevices(m_enumAdb.getStdOut());
        } else if (result != qsc::AdbProcess::AER_SUCCESS_START) {
            m_summaryLabel->setText(tr("Failed to list devices: %1").arg(m_enumAdb.getErrorOut().trimmed()));
        }
    });
    connect(m_deviceList, &QListWidget::itemChanged, this, [this](QListWidgetItem *) { updateActionButtons(); });
}

BatchToolDialog::~BatchToolDialog()
{
    qDeleteAll(m_workers);
}

void BatchToolDialog::initUi()
{
    setWindowTitle(tr("Batch Tools"));
    resize(780, 680);

    QVBoxLayout *mainLayout = new QVBoxLayout(this);

    // devices
    QGroupBox *deviceGroup = new QGroupBox(tr("Devices"), this);
    QVBoxLayout *deviceLayout = new QVBoxLayout(deviceGroup);
    QHBoxLayout *deviceBtnRow = new QHBoxLayout();
    deviceBtnRow->addStretch();
    m_refreshBtn = new QPushButton(tr("Refresh"), deviceGroup);
    m_selectAllBtn = new QPushButton(tr("Select All"), deviceGroup);
    m_clearSelBtn = new QPushButton(tr("Clear Selection"), deviceGroup);
    deviceBtnRow->addWidget(m_refreshBtn);
    deviceBtnRow->addWidget(m_selectAllBtn);
    deviceBtnRow->addWidget(m_clearSelBtn);
    deviceLayout->addLayout(deviceBtnRow);
    m_deviceList = new QListWidget(deviceGroup);
    m_deviceList->setMaximumHeight(150);
    m_deviceList->setAcceptDrops(false);
    deviceLayout->addWidget(m_deviceList);
    mainLayout->addWidget(deviceGroup);

    // files
    QGroupBox *fileGroup = new QGroupBox(tr("Files (drag && drop supported)"), this);
    QVBoxLayout *fileLayout = new QVBoxLayout(fileGroup);
    QHBoxLayout *fileBtnRow = new QHBoxLayout();
    m_addFilesBtn = new QPushButton(tr("Add Files..."), fileGroup);
    m_addFolderBtn = new QPushButton(tr("Add Folder..."), fileGroup);
    m_removeFilesBtn = new QPushButton(tr("Remove"), fileGroup);
    m_clearFilesBtn = new QPushButton(tr("Clear"), fileGroup);
    fileBtnRow->addWidget(m_addFilesBtn);
    fileBtnRow->addWidget(m_addFolderBtn);
    fileBtnRow->addWidget(m_removeFilesBtn);
    fileBtnRow->addWidget(m_clearFilesBtn);
    fileBtnRow->addStretch();
    fileLayout->addLayout(fileBtnRow);
    m_fileList = new QListWidget(fileGroup);
    m_fileList->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_fileList->setMinimumHeight(110);
    m_fileList->setAcceptDrops(false);
    fileLayout->addWidget(m_fileList);
    mainLayout->addWidget(fileGroup);

    // options & actions
    QGridLayout *optLayout = new QGridLayout();
    optLayout->addWidget(new QLabel(tr("Push target directory:"), this), 0, 0);
    m_remotePathEdit = new QLineEdit(this);
    m_remotePathEdit->setText(Config::getInstance().getPushFilePath());
    m_remotePathEdit->setPlaceholderText("/sdcard/");
    optLayout->addWidget(m_remotePathEdit, 0, 1);

    optLayout->addWidget(new QLabel(tr("Install options:"), this), 1, 0);
    QHBoxLayout *flagsRow = new QHBoxLayout();
    m_installRCheck = new QCheckBox(tr("-r Replace existing"), this);
    m_installRCheck->setChecked(true);
    m_installGCheck = new QCheckBox(tr("-g Grant all permissions"), this);
    m_installDCheck = new QCheckBox(tr("-d Allow downgrade"), this);
    flagsRow->addWidget(m_installRCheck);
    flagsRow->addWidget(m_installGCheck);
    flagsRow->addWidget(m_installDCheck);
    flagsRow->addStretch();
    optLayout->addLayout(flagsRow, 1, 1);

    QHBoxLayout *actionRow = new QHBoxLayout();
    actionRow->addWidget(new QLabel(tr("Parallel devices:"), this));
    m_parallelSpin = new QSpinBox(this);
    m_parallelSpin->setRange(1, 16);
    m_parallelSpin->setValue(4);
    actionRow->addWidget(m_parallelSpin);
    actionRow->addStretch();
    m_pushBtn = new QPushButton(tr("Push Files"), this);
    m_installBtn = new QPushButton(tr("Install APKs"), this);
    m_cancelBtn = new QPushButton(tr("Cancel"), this);
    m_cancelBtn->setEnabled(false);
    actionRow->addWidget(m_pushBtn);
    actionRow->addWidget(m_installBtn);
    actionRow->addWidget(m_cancelBtn);
    optLayout->addLayout(actionRow, 2, 0, 1, 2);
    mainLayout->addLayout(optLayout);

    // progress
    QHBoxLayout *progressRow = new QHBoxLayout();
    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 1);
    m_progress->setValue(0);
    m_progress->setFormat("%v/%m");
    m_summaryLabel = new QLabel(tr("Select devices and files, then start."), this);
    progressRow->addWidget(m_progress, 1);
    progressRow->addWidget(m_summaryLabel, 1);
    mainLayout->addLayout(progressRow);

    // result table
    m_resultTable = new QTableWidget(0, 5, this);
    QStringList headers;
    headers << tr("Device") << tr("File") << tr("Action") << tr("Status") << tr("Detail");
    m_resultTable->setHorizontalHeaderLabels(headers);
    m_resultTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_resultTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_resultTable->verticalHeader()->setVisible(false);
    QHeaderView *header = m_resultTable->horizontalHeader();
    header->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(1, QHeaderView::Interactive);
    header->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(4, QHeaderView::Stretch);
    m_resultTable->setColumnWidth(1, 260);
    mainLayout->addWidget(m_resultTable, 1);

    connect(m_refreshBtn, &QPushButton::clicked, this, &BatchToolDialog::onRefreshDevices);
    connect(m_selectAllBtn, &QPushButton::clicked, this, &BatchToolDialog::onSelectAllDevices);
    connect(m_clearSelBtn, &QPushButton::clicked, this, &BatchToolDialog::onClearDeviceSelection);
    connect(m_addFilesBtn, &QPushButton::clicked, this, &BatchToolDialog::onAddFiles);
    connect(m_addFolderBtn, &QPushButton::clicked, this, &BatchToolDialog::onAddFolder);
    connect(m_removeFilesBtn, &QPushButton::clicked, this, &BatchToolDialog::onRemoveFiles);
    connect(m_clearFilesBtn, &QPushButton::clicked, this, &BatchToolDialog::onClearFiles);
    connect(m_pushBtn, &QPushButton::clicked, this, &BatchToolDialog::onStartPush);
    connect(m_installBtn, &QPushButton::clicked, this, &BatchToolDialog::onStartInstall);
    connect(m_cancelBtn, &QPushButton::clicked, this, &BatchToolDialog::onCancel);

    updateActionButtons();
}

void BatchToolDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (!m_running) {
        onRefreshDevices();
    }
}

void BatchToolDialog::closeEvent(QCloseEvent *event)
{
    if (m_running || anyBusy()) {
        QMessageBox::StandardButton ret = QMessageBox::question(this, tr("Batch Tools"),
            tr("Tasks are still running. Cancel them and close?"), QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (ret != QMessageBox::Yes) {
            event->ignore();
            return;
        }
        onCancel();
    }
    event->accept();
}

void BatchToolDialog::dragEnterEvent(QDragEnterEvent *event)
{
    if (!event->mimeData()->hasUrls()) {
        return;
    }
    const QList<QUrl> urls = event->mimeData()->urls();
    for (const QUrl &url : urls) {
        if (!url.isLocalFile()) {
            return;
        }
    }
    event->acceptProposedAction();
}

void BatchToolDialog::dropEvent(QDropEvent *event)
{
    QStringList paths;
    const QList<QUrl> urls = event->mimeData()->urls();
    for (const QUrl &url : urls) {
        if (url.isLocalFile()) {
            paths << url.toLocalFile();
        }
    }
    if (!paths.isEmpty()) {
        addLocalPaths(paths);
        event->acceptProposedAction();
    }
}

void BatchToolDialog::onRefreshDevices()
{
    if (m_running || m_enumAdb.isRuning()) {
        return;
    }
    m_enumAdb.execute("", QStringList() << "devices" << "-l");
}

void BatchToolDialog::populateDevices(const QString &adbOutput)
{
    // keep previous selection across refreshes
    QSet<QString> checked;
    for (int i = 0; i < m_deviceList->count(); ++i) {
        QListWidgetItem *item = m_deviceList->item(i);
        if (item->checkState() == Qt::Checked) {
            checked.insert(item->data(Qt::UserRole).toString());
        }
    }
    m_deviceList->clear();

    // Tokenize instead of splitting lines: AdbProcess may join output chunks
    // without separators, so rely on the "serial state" token pairs.
    QStringList tokens;
    QRegularExpression re("\\S+");
    QRegularExpressionMatchIterator it = re.globalMatch(adbOutput);
    while (it.hasNext()) {
        tokens << it.next().captured(0);
    }
    const QStringList states = QStringList() << "device" << "offline" << "unauthorized"
                                             << "authorizing" << "recovery" << "sideload" << "bootloader";
    QVector<int> pairIdx;
    for (int i = 0; i + 1 < tokens.size(); ++i) {
        if (states.contains(tokens.at(i + 1))) {
            pairIdx.append(i);
            ++i;
        }
    }
    for (int p = 0; p < pairIdx.size(); ++p) {
        int i = pairIdx.at(p);
        const QString serial = tokens.at(i);
        const QString state = tokens.at(i + 1);
        QString model;
        int end = (p + 1 < pairIdx.size()) ? pairIdx.at(p + 1) : tokens.size();
        for (int j = i + 2; j < end; ++j) {
            if (tokens.at(j).startsWith("model:")) {
                model = tokens.at(j).mid(6);
                break;
            }
        }
        QString text = serial;
        if (!model.isEmpty()) {
            text += "  [" + model + "]";
        }
        const bool online = (state == "device");
        if (!online) {
            text += "  (" + state + ")";
        }
        QListWidgetItem *item = new QListWidgetItem(text, m_deviceList);
        item->setData(Qt::UserRole, serial);
        Qt::ItemFlags flags = Qt::ItemIsSelectable | Qt::ItemIsUserCheckable;
        if (online) {
            flags |= Qt::ItemIsEnabled;
        }
        item->setFlags(flags);
        item->setCheckState(online && checked.contains(serial) ? Qt::Checked : Qt::Unchecked);
    }
    updateActionButtons();
}

void BatchToolDialog::onSelectAllDevices()
{
    for (int i = 0; i < m_deviceList->count(); ++i) {
        QListWidgetItem *item = m_deviceList->item(i);
        if (item->flags() & Qt::ItemIsEnabled) {
            item->setCheckState(Qt::Checked);
        }
    }
}

void BatchToolDialog::onClearDeviceSelection()
{
    for (int i = 0; i < m_deviceList->count(); ++i) {
        m_deviceList->item(i)->setCheckState(Qt::Unchecked);
    }
}

QStringList BatchToolDialog::selectedSerials() const
{
    QStringList serials;
    for (int i = 0; i < m_deviceList->count(); ++i) {
        QListWidgetItem *item = m_deviceList->item(i);
        if (item->checkState() == Qt::Checked && (item->flags() & Qt::ItemIsEnabled)) {
            serials << item->data(Qt::UserRole).toString();
        }
    }
    return serials;
}

void BatchToolDialog::onAddFiles()
{
    QStringList paths = QFileDialog::getOpenFileNames(this, tr("Select Files"), m_lastDir, tr("All Files (*)"));
    if (!paths.isEmpty()) {
        addLocalPaths(paths);
    }
}

void BatchToolDialog::onAddFolder()
{
    QString dir = QFileDialog::getExistingDirectory(this, tr("Select Folder"), m_lastDir);
    if (!dir.isEmpty()) {
        addLocalPaths(QStringList() << dir);
    }
}

void BatchToolDialog::onRemoveFiles()
{
    qDeleteAll(m_fileList->selectedItems());
    updateActionButtons();
}

void BatchToolDialog::onClearFiles()
{
    m_fileList->clear();
    updateActionButtons();
}

void BatchToolDialog::addLocalPaths(const QStringList &paths)
{
    QSet<QString> existing;
    for (int i = 0; i < m_fileList->count(); ++i) {
        existing.insert(m_fileList->item(i)->data(Qt::UserRole).toString());
    }
    for (const QString &path : paths) {
        QFileInfo info(path);
        const QString absPath = info.absoluteFilePath();
        if (!info.exists() || existing.contains(absPath)) {
            continue;
        }
        existing.insert(absPath);
        QListWidgetItem *item = new QListWidgetItem(QDir::toNativeSeparators(absPath), m_fileList);
        item->setData(Qt::UserRole, absPath);
        item->setToolTip(absPath);
        // remember the browsed location: containing dir for files, parent dir
        // for folders; shared by both Add dialogs and drag-drop, persisted
        m_lastDir = info.absolutePath();
        Config::getInstance().setBatchLastDir(m_lastDir);
    }
    updateActionButtons();
}

bool BatchToolDialog::hasApkFiles() const
{
    for (int i = 0; i < m_fileList->count(); ++i) {
        if (QFileInfo(m_fileList->item(i)->data(Qt::UserRole).toString()).suffix().toLower() == "apk") {
            return true;
        }
    }
    return false;
}

void BatchToolDialog::onStartPush()
{
    startTasks(TaskType::Push);
}

void BatchToolDialog::onStartInstall()
{
    startTasks(TaskType::Install);
}

void BatchToolDialog::startTasks(TaskType type)
{
    if (m_running || anyBusy()) {
        return;
    }
    const QStringList serials = selectedSerials();
    if (serials.isEmpty()) {
        QMessageBox::information(this, tr("Batch Tools"), tr("No online device selected."));
        return;
    }
    QStringList files;
    for (int i = 0; i < m_fileList->count(); ++i) {
        const QString path = m_fileList->item(i)->data(Qt::UserRole).toString();
        if (type == TaskType::Install && QFileInfo(path).suffix().toLower() != "apk") {
            continue;
        }
        files << path;
    }
    if (files.isEmpty()) {
        QMessageBox::information(this, tr("Batch Tools"),
            type == TaskType::Install ? tr("No APK files in the list.") : tr("No files to send."));
        return;
    }

    m_remoteDir = m_remotePathEdit->text().trimmed();
    if (m_remoteDir.isEmpty()) {
        m_remoteDir = "/sdcard/";
    }
    if (!m_remoteDir.endsWith('/')) {
        m_remoteDir += '/';
    }
    m_installFlags.clear();
    if (m_installRCheck->isChecked()) {
        m_installFlags << "-r";
    }
    if (m_installGCheck->isChecked()) {
        m_installFlags << "-g";
    }
    if (m_installDCheck->isChecked()) {
        m_installFlags << "-d";
    }

    qDeleteAll(m_workers);
    m_workers.clear();
    m_resultTable->setRowCount(0);
    m_total = serials.size() * files.size();
    m_done = 0;
    m_failed = 0;
    m_canceled = 0;
    m_progress->setRange(0, m_total);
    m_progress->setValue(0);

    for (const QString &serial : serials) {
        DeviceWorker *worker = new DeviceWorker();
        worker->serial = serial;
        for (const QString &path : files) {
            Task task;
            task.serial = serial;
            task.localPath = path;
            task.type = type;
            task.row = m_resultTable->rowCount();
            m_resultTable->insertRow(task.row);
            m_resultTable->setItem(task.row, 0, new QTableWidgetItem(serial));
            QTableWidgetItem *fileItem = new QTableWidgetItem(QDir::toNativeSeparators(path));
            fileItem->setToolTip(path);
            m_resultTable->setItem(task.row, 1, fileItem);
            m_resultTable->setItem(task.row, 2,
                new QTableWidgetItem(type == TaskType::Push ? tr("Push") : tr("Install")));
            m_resultTable->setItem(task.row, 3, new QTableWidgetItem());
            m_resultTable->setItem(task.row, 4, new QTableWidgetItem());
            setTaskState(task.row, TaskState::Waiting, "");
            worker->queue.enqueue(task);
        }
        m_workers.append(worker);
    }

    setRunning(true);
    pumpWorkers();
}

void BatchToolDialog::pumpWorkers()
{
    if (!m_running) {
        return;
    }
    const int limit = m_parallelSpin->value();
    int active = 0;
    for (DeviceWorker *worker : m_workers) {
        if (worker->busy) {
            ++active;
        }
    }
    for (DeviceWorker *worker : m_workers) {
        if (active >= limit) {
            break;
        }
        if (!worker->busy && !worker->queue.isEmpty()) {
            startNext(worker);
            ++active;
        }
    }
}

void BatchToolDialog::startNext(DeviceWorker *worker)
{
    const Task task = worker->queue.dequeue();
    worker->current = task;
    worker->busy = true;
    setTaskState(task.row, TaskState::Running, "");

    qsc::AdbProcess *adb = new qsc::AdbProcess(this);
    worker->adb = adb;
    connect(adb, &qsc::AdbProcess::adbProcessResult, this, [this, worker](qsc::AdbProcess::ADB_EXEC_RESULT result) {
        onWorkerResult(worker, result);
    });
    if (task.type == TaskType::Push) {
        adb->push(task.serial, task.localPath, m_remoteDir);
    } else {
        QStringList args;
        args << "install" << m_installFlags << task.localPath;
        adb->execute(task.serial, args);
    }
}

void BatchToolDialog::onWorkerResult(DeviceWorker *worker, qsc::AdbProcess::ADB_EXEC_RESULT result)
{
    if (result == qsc::AdbProcess::AER_SUCCESS_START) {
        return;
    }
    qsc::AdbProcess *adb = worker->adb;
    if (!adb) {
        return;
    }
    bool success = (result == qsc::AdbProcess::AER_SUCCESS_EXEC);
    const QString out = adb->getStdOut();
    const QString err = adb->getErrorOut();
    // older adb returns exit code 0 even when install/push failed
    if (success && (out.contains("Failure [") || out.contains("error:"))) {
        success = false;
    }
    const QString detail = success ? out : (err.isEmpty() ? out : err);
    finishTask(worker, success, detail.trimmed());
}

void BatchToolDialog::finishTask(DeviceWorker *worker, bool success, const QString &detail)
{
    // a canceled task was already counted by onCancel()
    if (taskState(worker->current.row) == TaskState::Running) {
        setTaskState(worker->current.row, success ? TaskState::Success : TaskState::Failed, detail);
        ++m_done;
        if (!success) {
            ++m_failed;
        }
    }
    if (worker->adb) {
        worker->adb->deleteLater();
        worker->adb = nullptr;
    }
    worker->busy = false;
    updateProgress();
    pumpWorkers();
    checkComplete();
}

void BatchToolDialog::checkComplete()
{
    if (!m_running) {
        return;
    }
    for (DeviceWorker *worker : m_workers) {
        if (worker->busy || !worker->queue.isEmpty()) {
            return;
        }
    }
    setRunning(false);
    m_summaryLabel->setText(tr("Done: %1 succeeded, %2 failed").arg(m_done - m_failed).arg(m_failed));
}

bool BatchToolDialog::anyBusy() const
{
    for (DeviceWorker *worker : m_workers) {
        if (worker->busy) {
            return true;
        }
    }
    return false;
}

void BatchToolDialog::onCancel()
{
    if (!m_running) {
        return;
    }
    for (DeviceWorker *worker : m_workers) {
        while (!worker->queue.isEmpty()) {
            const Task task = worker->queue.dequeue();
            setTaskState(task.row, TaskState::Canceled, "");
            ++m_done;
            ++m_canceled;
        }
        if (worker->busy && worker->adb) {
            setTaskState(worker->current.row, TaskState::Canceled, "");
            ++m_done;
            ++m_canceled;
            worker->adb->kill();
        }
    }
    setRunning(false);
    updateProgress();
    m_summaryLabel->setText(tr("Canceled: %1 succeeded, %2 failed, %3 canceled")
                                .arg(m_done - m_failed - m_canceled)
                                .arg(m_failed)
                                .arg(m_canceled));
}

void BatchToolDialog::setRunning(bool running)
{
    m_running = running;
    const bool idle = !running;
    m_refreshBtn->setEnabled(idle);
    m_selectAllBtn->setEnabled(idle);
    m_clearSelBtn->setEnabled(idle);
    m_addFilesBtn->setEnabled(idle);
    m_addFolderBtn->setEnabled(idle);
    m_removeFilesBtn->setEnabled(idle);
    m_clearFilesBtn->setEnabled(idle);
    m_remotePathEdit->setEnabled(idle);
    m_installRCheck->setEnabled(idle);
    m_installGCheck->setEnabled(idle);
    m_installDCheck->setEnabled(idle);
    m_parallelSpin->setEnabled(idle);
    m_cancelBtn->setEnabled(running);
    updateActionButtons();
}

void BatchToolDialog::updateActionButtons()
{
    const bool hasSelection = !selectedSerials().isEmpty();
    const bool hasFiles = m_fileList->count() > 0;
    m_pushBtn->setEnabled(!m_running && hasSelection && hasFiles);
    m_installBtn->setEnabled(!m_running && hasSelection && hasApkFiles());
}

void BatchToolDialog::updateProgress()
{
    m_progress->setValue(m_done);
    if (m_running) {
        m_summaryLabel->setText(tr("Running: %1/%2, failed %3").arg(m_done).arg(m_total).arg(m_failed));
    }
}

void BatchToolDialog::setTaskState(int row, TaskState state, const QString &detail)
{
    QTableWidgetItem *statusItem = m_resultTable->item(row, 3);
    QTableWidgetItem *detailItem = m_resultTable->item(row, 4);
    if (!statusItem || !detailItem) {
        return;
    }
    QString text;
    QColor color(128, 128, 128);
    switch (state) {
    case TaskState::Waiting:
        text = tr("Waiting");
        break;
    case TaskState::Running:
        text = tr("Running");
        color = QColor(0, 90, 200);
        break;
    case TaskState::Success:
        text = tr("Success");
        color = QColor(0, 130, 0);
        break;
    case TaskState::Failed:
        text = tr("Failed");
        color = QColor(200, 0, 0);
        break;
    case TaskState::Canceled:
        text = tr("Canceled");
        break;
    default:
        break;
    }
    statusItem->setText(text);
    statusItem->setData(Qt::UserRole, static_cast<int>(state));
    statusItem->setForeground(color);
    detailItem->setText(detail.left(300));
    detailItem->setToolTip(detail);
    if (state == TaskState::Running) {
        m_resultTable->scrollToItem(statusItem);
    }
}

BatchToolDialog::TaskState BatchToolDialog::taskState(int row) const
{
    QTableWidgetItem *statusItem = m_resultTable->item(row, 3);
    if (!statusItem) {
        return TaskState::Waiting;
    }
    return static_cast<TaskState>(statusItem->data(Qt::UserRole).toInt());
}