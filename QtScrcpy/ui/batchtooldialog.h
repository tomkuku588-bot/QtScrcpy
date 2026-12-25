#ifndef BATCHTOOLDIALOG_H
#define BATCHTOOLDIALOG_H

#include <QDialog>
#include <QQueue>
#include <QStringList>
#include <QVector>

#include "adbprocess.h"

class QCheckBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTableWidget;

// Batch tool dialog: push files / install APKs to multiple adb devices in
// parallel. Works with every online adb device, no mirroring session required.
// Each device owns a task queue driven by an async qsc::AdbProcess, so the UI
// stays responsive without extra threads.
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
    void onCancel();

private:
    enum class TaskType { Push, Install };
    enum class TaskState { Waiting, Running, Success, Failed, Canceled };

    struct Task
    {
        QString serial;
        QString localPath;
        TaskType type = TaskType::Push;
        int row = -1; // row in the result table
    };

    struct DeviceWorker
    {
        QString serial;
        QQueue<Task> queue;
        qsc::AdbProcess *adb = nullptr;
        Task current;
        bool busy = false;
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
    void updateProgress();
    void setTaskState(int row, TaskState state, const QString &detail);
    TaskState taskState(int row) const;

    // devices
    QListWidget *m_deviceList = nullptr;
    QPushButton *m_refreshBtn = nullptr;
    QPushButton *m_selectAllBtn = nullptr;
    QPushButton *m_clearSelBtn = nullptr;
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
    // progress
    QProgressBar *m_progress = nullptr;
    QLabel *m_summaryLabel = nullptr;
    QTableWidget *m_resultTable = nullptr;

    qsc::AdbProcess m_enumAdb;
    QVector<DeviceWorker *> m_workers;
    QStringList m_installFlags;
    QString m_remoteDir;
    QString m_lastDir; // last browsed location for Add Files/Folder dialogs
    int m_total = 0;
    int m_done = 0;
    int m_failed = 0;
    int m_canceled = 0;
    bool m_running = false;
};

#endif // BATCHTOOLDIALOG_H