#pragma once

#include "batchresultmodel.h"
#include "deviceaudit.h"
#include "devicebook.h"
#include "deviceinfoprovider.h"
#include <QDialog>

class QHBoxLayout;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QSpinBox;
class QSplitter;
class QStackedWidget;
class QTabBar;
class QTableView;
class QTableWidget;
class QProgressBar;
class QScrollArea;
class ApkPicker;

class BatchToolDialog : public QDialog
{
    Q_OBJECT
public:
    explicit BatchToolDialog(QWidget *parent = nullptr);
    bool isBusy() const
    {
        return m_scheduler.busy() || m_preparing || m_audit.busy();
    }
    void requestRefresh();
    bool closingAfterCancel() const
    {
        return m_closePending;
    }

signals:
    void idle();
    void deviceReconnected();

protected:
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void reject() override;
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
    void onFetchForegroundPkg();
    void onRetryFailed();
    void startCurrent();

private:
    void initUi();
    QWidget *buildDevices();
    QWidget *buildPages();
    QWidget *buildResults();
    void changePage();
    void compactLayout();
    void updateDeviceToggle();
    bool singlePane() const;
    void updateOverviewColumns();
    void populateDevices();
    void updateDevices();
    void filterDevices();
    void useDevices(const QStringList &serials);
    void showHistory(QWidget *parent, const QString &serial, const QVariantMap &latest = {});
    QStringList selectedSerials() const;
    void showDeviceInfo();
    void showDeviceManager();
    // Keep the original page numbers for saved preferences.
    enum Page
    {
        Transfer,
        Install,
        Packages,
        Settings,
        Catalog,
        Audit,
        Files,
        Overview
    };
    class FilePane;
    FilePane *m_fileManager;
    QWidget *buildFileManager();
    void syncFileManager(const QStringList &serials);
    QWidget *buildOverview();
    void updateOverview();
    void placeDeviceFilters();
    QTableWidget *m_overview = nullptr;
    QHBoxLayout *m_overviewFilters, *m_groupRow, *m_searchRow;
    QLabel *m_overviewCount;
    QLabel *m_overviewEmpty;
    QPushButton *m_resetFilters;
    QTabBar *m_fileTabs;
    QWidget *m_fileNavigation, *m_fileActions;
    QWidget *m_runRow;
    class AuditPane;
    AuditPane *m_auditPane;
    QWidget *buildAudit();
    void updateAuditControls();
    void startAudit();
    class CatalogPane;
    CatalogPane *m_catalog;
    QWidget *buildCatalog();
    void syncCatalog(const QStringList &serials);
    void compareApps();
    void startFilesOrApps(bool checkOnly);
    void fillGroupFilter(QComboBox *filter);
    void addLocalPaths(const QStringList &paths);
    void updateFileItem(QListWidgetItem *item, const QString &path);
    void refreshQueuedApks();
    void syncApkPicker();
    QStringList selectedApks() const;
    void populateApkHistory();
    QStringList files(bool apkOnly) const;
    QStringList packageList() const;
    void rememberPackage(const QString &text);
    QString currentSettingKey() const;
    void applySettingsPreset(int index);
    void defaultToNtp();
    void refreshSettingDesc();
    QWidget *buildSettingTools();
    void startSettingAction(batch::Action action);
    void updateSettingView();
    void recordSetting(const batch::Task &task, const batch::SettingReport &report);
    void checkSettingConnections();
    QString namespaceHint(const QString &ns) const;

    batch::Action currentAction() const;
    QStringList targets() const;
    void setOptions(batch::Task &task) const;
    void prepare(QVector<batch::Task> tasks, bool retry);
    void dispatchPrepared();
    void cancelPending();
    void updateActionButtons();
    void updateProgress();
    void finished();
    bool confirm(const QVector<batch::Task> &tasks, const QString &changes);
    void updateRetryButton();
    void applyResultFilter();
    QList<quint64> failedIds() const;
    void retryIds(const QList<quint64> &ids);
    void showDetail(quint64 id);
    void showResultMenu(const QPoint &pos);
    void exportResultCsv();
    void saveUiState();
    void restoreUiState();

    DeviceInfoProvider m_devices;
    batch::DeviceAudit m_audit;
    DeviceBook m_book;
    struct Snapshot
    {
        batch::SettingReport report;
        bool restorable = false;
        QString original, expected, transport;
    };
    QHash<QString, QHash<QString, Snapshot>> m_settings;
    batch::Scheduler m_scheduler;
    batch::ResultModel m_results;
    batch::ResultFilter m_filter;
    ToolCommand *m_foreground = nullptr;
    QTimer m_autoRefresh;
    QTimer m_deviceUpdate;
    QVector<batch::Task> m_plan;
    QSet<quint64> m_runIds;
    bool m_checkConnections = false;
    quint64 m_nextId = 1;
    bool m_preparing = false;
    bool m_retry = false;
    bool m_refreshPending = false;
    bool m_closePending = false;
    bool m_restoringUi = false;
    int m_skipped = 0;
    int m_settingWrites = 0;
    int m_settingMatches = 0;
    QString m_lastDir;

    QSplitter *m_splitter;
    QSplitter *m_top;
    QPushButton *m_resultsToggle;
    QByteArray m_expandedLayout;
    bool m_resultsPreference = false;
    QWidget *m_devicePane;
    QWidget *m_parallelControls;
    bool m_sidebarHidden = false;
    bool m_pickingDevices = false;
    int m_selectedCount = 0;
    int m_hiddenCount = 0;
    QPushButton *m_toggle;
    QLineEdit *m_search;
    QComboBox *m_groupFilter;
    QComboBox *m_connectionFilter;
    QLabel *m_deviceCount;
    QListWidget *m_deviceList;
    QPushButton *m_selectAll;
    QPushButton *m_refresh;
    QTabBar *m_tabs;
    QWidget *m_appNavigation;
    QTabBar *m_appTabs;
    QStackedWidget *m_options;
    QScrollArea *m_scroll;
    QWidget *m_filePane;
    QListWidget *m_fileList;
    ApkPicker *m_apkPicker;
    QPushButton *m_addFolder;
    QPushButton *m_apkToggle;
    QPushButton *m_favoriteApks;
    QPushButton *m_saveApkGroup;
    QPushButton *m_recentApks;
    QLabel *m_fileCount;
    QString m_installPackage;
    QPushButton *m_clearPackageFilter;
    QLineEdit *m_remotePathEdit;
    QCheckBox *m_installRCheck;
    QCheckBox *m_installGCheck;
    QCheckBox *m_installDCheck;
    QCheckBox *m_smartInstall;
    QPushButton *m_checkVersions;
    QPushButton *m_compareApps;
    QComboBox *m_pkgCombo;
    QPushButton *m_fgPkgBtn;
    QComboBox *m_appAction;
    QCheckBox *m_uninstallKCheck;
    QLabel *m_risk;
    QComboBox *m_setNsCombo;
    QComboBox *m_setKeyCombo;
    QLineEdit *m_setValueEdit;
    QPushButton *m_lastSetting;
    QString m_ntpServer;
    QLabel *m_setDescLabel;
    QPushButton *m_readSetting;
    QPushButton *m_restoreSetting;
    QTableWidget *m_settingView;
    QLabel *m_settingSummary;
    QSpinBox *m_parallelSpin;
    QLabel *m_preview;
    QPushButton *m_execute;
    QPushButton *m_cancel;
    QComboBox *m_filterStatusCombo;
    QComboBox *m_filterDeviceCombo;
    QPushButton *m_retryBtn;
    QPushButton *m_export;
    QTableView *m_table;
    QProgressBar *m_progress;
    QLabel *m_summary;
};
