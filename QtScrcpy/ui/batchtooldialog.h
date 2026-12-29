#ifndef BATCHTOOLDIALOG_H
#define BATCHTOOLDIALOG_H

#include <QDialog>
#include <QHash>
#include <QQueue>
#include <QStringList>
#include <QVector>

#include "adbprocess.h"

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QSplitter;
class QTableWidget;
class QTimer;

// Batch tool dialog: push files / install APKs / uninstall / clear data / clear
// cache / apply system settings on multiple adb devices in parallel. Works with
// every online adb device, no mirroring session required. Each device owns a
// task queue driven by an async qsc::AdbProcess, so the UI stays responsive
// without extra threads.
class BatchToolDialog : public QDialog
{
    Q_OBJECT

public:
    explicit BatchToolDialog(QWidget *parent = nullptr);
    ~BatchToolDialog();

protected:
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void onRefreshDevices();
    void onSelectAllDevices();
    void onClearDeviceSelection();
    void onAddFiles();
    void onAddFolder();
    void onRemoveFiles();
    void onClearFiles();
    void onStartPush();
    void onStartInstall();
    void onStartUninstall();
    void onStartClearData();
    void onStartClearCache();
    void onStartSettings();
    void onCancel();
    void onFetchForegroundPkg();
    void onRetryFailed();

private:
    enum class TaskType { Push, Install, Uninstall, ClearData, ClearCache, Settings };
    enum class TaskState { Waiting, Running, Success, Failed, Canceled };

    struct Task
    {
        QString serial;
        QString localPath; // file path, package name, or settings value payload
        TaskType type = TaskType::Push;
        int row = -1; // row in the result table
        // execution options captured when the task is queued, so a retry replays
        // the same command with the options shown at that moment
        QString remoteDir;
        QStringList installFlags;
        QString setNs;
        QString setKey;
        QString setValue;
        bool keepData = false;
        int attempts = 0; // how often this row has been executed (1 = first run)
    };

    struct DeviceWorker
    {
        QString serial;
        QQueue<Task> queue;
        qsc::AdbProcess *adb = nullptr;
        Task current;
        bool busy = false;
        bool mkdirPhase = false; // push: waiting for mkdir -p to finish
    };

    struct DeviceInfo
    {
        QString model;
        QString android;
        QString ip;
        QString battery;
        QString state;
    };

    void initUi();
    void populateDevices(const QString &adbOutput);
    QStringList selectedSerials() const;
    void addLocalPaths(const QStringList &paths);
    bool hasApkFiles() const;
    void startTasks(TaskType type);
    void pumpWorkers();
    void startNext(DeviceWorker *worker);
    void onWorkerResult(DeviceWorker *worker, qsc::AdbProcess::ADB_EXEC_RESULT result);
    void finishTask(DeviceWorker *worker, bool success, const QString &detail);
    void checkComplete();
    bool anyBusy() const;
    void setRunning(bool running);
    void updateActionButtons();
    void updateDeviceCount();
    void updateProgress();
    void setTaskState(int row, TaskState state, const QString &detail);
    TaskState taskState(int row) const;

    // helpers added for the extended feature set
    QString friendlyError(const QString &raw) const;
    bool confirmDestructive(const QString &action, const QStringList &serials, const QStringList &pkgs);
    void applyResultFilter();
    void exportResultCsv();
    void showDeviceInfo();
    void collectDeviceInfo();
    void updateDeviceQueueCounts();
    void saveUiState();
    void restoreUiState();
    void applySettingsPreset(int index);
    void refreshSettingDesc();
    QString namespaceHint(const QString &ns) const;
    QStringList packageList() const;
    void rememberPackage(const QString &text);
    QString currentSettingKey() const;
    // retry support
    void fillTaskOptions(Task *task) const;
    QList<int> failedRows(bool visibleOnly) const;
    void retryRows(const QList<int> &rows);
    void updateRetryButton();
    void showResultMenu(const QPoint &pos);
    void showRowDetail(int row);

    // devices
    QListWidget *m_deviceList = nullptr;
    QLabel *m_deviceCountLabel = nullptr;
    QPushButton *m_refreshBtn = nullptr;
    QPushButton *m_selectAllBtn = nullptr;
    QPushButton *m_clearSelBtn = nullptr;
    QPushButton *m_infoBtn = nullptr;
    // files
    QListWidget *m_fileList = nullptr;
    QPushButton *m_addFilesBtn = nullptr;
    QPushButton *m_addFolderBtn = nullptr;
    QPushButton *m_removeFilesBtn = nullptr;
    QPushButton *m_clearFilesBtn = nullptr;
    // options & actions
    QLineEdit *m_remotePathEdit = nullptr;
    QCheckBox *m_installRCheck = nullptr;
    QCheckBox *m_installGCheck = nullptr;
    QCheckBox *m_installDCheck = nullptr;
    QSpinBox *m_parallelSpin = nullptr;
    QPushButton *m_pushBtn = nullptr;
    QPushButton *m_installBtn = nullptr;
    QPushButton *m_cancelBtn = nullptr;
    // app management (destructive)
    QComboBox *m_pkgCombo = nullptr;
    QPushButton *m_fgPkgBtn = nullptr;
    qsc::AdbProcess *m_fgAdb = nullptr;
    QCheckBox *m_uninstallKCheck = nullptr;
    QPushButton *m_uninstallBtn = nullptr;
    QPushButton *m_clearDataBtn = nullptr;
    QPushButton *m_clearCacheBtn = nullptr;
    // generic system settings (NTP is one preset)
    QComboBox *m_setNsCombo = nullptr;
    QComboBox *m_setKeyCombo = nullptr;
    QLineEdit *m_setValueEdit = nullptr;
    QLabel *m_setDescLabel = nullptr;
    QPushButton *m_setBtn = nullptr;
    QString m_setNs;
    QString m_setKey;
    QString m_setValue;
    // result table enhancements
    QComboBox *m_filterStatusCombo = nullptr;
    QComboBox *m_filterDeviceCombo = nullptr;
    QPushButton *m_exportResultBtn = nullptr;
    QPushButton *m_retryBtn = nullptr;
    QHash<int, QString> m_fullDetail; // row -> untruncated output
    QHash<int, Task> m_rowTask;       // row -> replayable task record
    QList<int> m_retryRows;           // rows of the current retry round
    bool m_retryRun = false;
    int m_retrySkipped = 0;
    // progress
    QProgressBar *m_progress = nullptr;
    QLabel *m_summaryLabel = nullptr;
    QTableWidget *m_resultTable = nullptr;
    QSplitter *m_splitter = nullptr;
    QScrollArea *m_topScroll = nullptr;
    QWidget *m_topPanel = nullptr;

    qsc::AdbProcess m_enumAdb;
    QVector<DeviceWorker *> m_workers;
    QHash<QString, qsc::AdbProcess *> m_infoAdb; // serial -> info probe
    QHash<QString, DeviceInfo> m_info;          // serial -> collected info
    QTimer *m_autoRefreshTimer = nullptr;
    QString m_lastDir; // last browsed location for Add Files/Folder dialogs
    int m_total = 0;
    int m_done = 0;
    int m_failed = 0;
    int m_canceled = 0;
    bool m_running = false;
    bool m_restoringUi = false; // guard: restoring must not write back defaults
};

#endif // BATCHTOOLDIALOG_H