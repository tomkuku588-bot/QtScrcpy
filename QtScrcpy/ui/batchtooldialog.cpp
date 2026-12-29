#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScreen>
#include <QSet>
#include <QShortcut>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include "batchtooldialog.h"
#include "config.h"

namespace {
struct SettingsPreset
{
    const char *key;
    const char *ns;
    const char *value;
    const char *label;
    const char *desc;
};
const SettingsPreset kSettingsPresets[] = {
    { "ntp_server", "global", "ntp.aliyun.com", "NTP server", "NTP server (China)" },
    { "screen_off_timeout", "system", "60000", "Screen timeout", "Screen off timeout (ms)" },
    { "screen_brightness", "system", "128", "Brightness", "Screen brightness (0-255)" },
    { "window_animation_scale", "global", "1.0", "Window anim", "Window animation scale" },
    { "transition_animation_scale", "global", "1.0", "Transition anim", "Transition animation scale" },
    { "animator_duration_scale", "global", "1.0", "Animator anim", "Animator duration scale" },
    { "stay_on_while_plugged_in", "global", "3", "Stay awake", "Stay awake while plugged (bitmask)" },
    { "http_proxy", "global", "127.0.0.1:8888", "HTTP proxy", "HTTP proxy (host:port)" },
};
const int kSettingsPresetCount = int(sizeof(kSettingsPresets) / sizeof(kSettingsPresets[0]));

QString csvEscape(const QString &s)
{
    QString t = s;
    t.replace('\r', ' ').replace('\n', ' ');
    if (t.contains(',') || t.contains('"')) {
        t.replace('"', "\"\"");
        t = '"' + t + '"';
    }
    return t;
}
} // namespace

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
            collectDeviceInfo();
        } else if (result != qsc::AdbProcess::AER_SUCCESS_START) {
            m_summaryLabel->setText(tr("Failed to list devices: %1").arg(m_enumAdb.getErrorOut().trimmed()));
        }
    });
    connect(m_deviceList, &QListWidget::itemChanged, this, [this](QListWidgetItem *) {
        updateActionButtons();
        updateDeviceCount();
    });
    connect(m_deviceList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        if (item->flags() & Qt::ItemIsEnabled) {
            item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
        }
    });

    m_autoRefreshTimer = new QTimer(this);
    m_autoRefreshTimer->setInterval(15000);
    connect(m_autoRefreshTimer, &QTimer::timeout, this, [this]() {
        if (isVisible() && !m_running && !anyBusy() && !m_enumAdb.isRuning()) {
            onRefreshDevices();
        }
    });
    m_autoRefreshTimer->start();

    restoreUiState();
}

BatchToolDialog::~BatchToolDialog()
{
    qDeleteAll(m_workers);
}

void BatchToolDialog::initUi()
{
    setWindowTitle(tr("Batch Tools"));
    const int availH = QGuiApplication::primaryScreen()->availableGeometry().height();
    resize(900, qBound(700, 1040, availH - 20));
    setMinimumSize(820, 700);

    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    QWidget *topPanel = new QWidget(this);
    QVBoxLayout *topLayout = new QVBoxLayout(topPanel);
    topLayout->setContentsMargins(0, 0, 0, 0);

    // devices
    QGroupBox *deviceGroup = new QGroupBox(tr("Devices"), this);
    QVBoxLayout *deviceLayout = new QVBoxLayout(deviceGroup);
    deviceLayout->setContentsMargins(9, 4, 9, 9);
    QHBoxLayout *deviceBtnRow = new QHBoxLayout();
    m_deviceCountLabel = new QLabel(deviceGroup);
    deviceBtnRow->addWidget(m_deviceCountLabel);
    deviceBtnRow->addStretch();
    m_refreshBtn = new QPushButton(tr("Refresh"), deviceGroup);
    m_selectAllBtn = new QPushButton(tr("Select All"), deviceGroup);
    m_clearSelBtn = new QPushButton(tr("Clear Selection"), deviceGroup);
    m_infoBtn = new QPushButton(tr("Device Info / Export"), deviceGroup);
    deviceBtnRow->addWidget(m_refreshBtn);
    deviceBtnRow->addWidget(m_selectAllBtn);
    deviceBtnRow->addWidget(m_clearSelBtn);
    deviceBtnRow->addWidget(m_infoBtn);
    deviceLayout->addLayout(deviceBtnRow);
    m_deviceList = new QListWidget(deviceGroup);
    m_deviceList->setMinimumHeight(120);
    m_deviceList->setMaximumHeight(130);
    m_deviceList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_deviceList->setAcceptDrops(false);
    deviceLayout->addWidget(m_deviceList);
    topLayout->addWidget(deviceGroup);

    // files
    QGroupBox *fileGroup = new QGroupBox(tr("Files (drag && drop supported)"), this);
    QVBoxLayout *fileLayout = new QVBoxLayout(fileGroup);
    fileLayout->setContentsMargins(9, 4, 9, 9);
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
    m_fileList->setMinimumHeight(50);
    m_fileList->setMaximumHeight(50);
    m_fileList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_fileList->setAcceptDrops(false);
    fileLayout->addWidget(m_fileList);
    topLayout->addWidget(fileGroup);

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

    // app management (destructive): input row + action row, never one crowded line
    optLayout->addWidget(new QLabel(tr("Package name(s):"), this), 2, 0);
    QVBoxLayout *pkgBlock = new QVBoxLayout();
    pkgBlock->setSpacing(4);
    QHBoxLayout *pkgRow = new QHBoxLayout();
    m_pkgCombo = new QComboBox(this);
    m_pkgCombo->setEditable(true);
    m_pkgCombo->setInsertPolicy(QComboBox::NoInsert); // history is managed explicitly
    m_pkgCombo->setDuplicatesEnabled(false);
    m_pkgCombo->setMaxCount(10);
    m_pkgCombo->lineEdit()->setPlaceholderText(tr("com.example.app (comma/space separated for multiple)"));
    m_pkgCombo->setMinimumWidth(220);
    m_pkgCombo->setToolTip(tr("Recent package inputs are remembered; pick one from the drop-down"));
    m_fgPkgBtn = new QPushButton(tr("Foreground pkg"), this);
    m_fgPkgBtn->setToolTip(tr("Read the foreground app package from the first checked device into the package box"));
    pkgRow->addWidget(m_pkgCombo, 1);
    pkgRow->addWidget(m_fgPkgBtn);
    pkgBlock->addLayout(pkgRow);
    QHBoxLayout *appActionRow = new QHBoxLayout();
    m_uninstallKCheck = new QCheckBox(tr("-k Keep data"), this);
    m_uninstallBtn = new QPushButton(tr("Uninstall"), this);
    m_clearDataBtn = new QPushButton(tr("Clear Data"), this);
    m_clearCacheBtn = new QPushButton(tr("Clear Cache"), this);
    appActionRow->addWidget(m_uninstallKCheck);
    appActionRow->addSpacing(4);
    appActionRow->addWidget(m_uninstallBtn);
    appActionRow->addWidget(m_clearDataBtn);
    appActionRow->addWidget(m_clearCacheBtn);
    appActionRow->addStretch();
    pkgBlock->addLayout(appActionRow);
    optLayout->addLayout(pkgBlock, 2, 1);

    // generic system settings (NTP is one preset): chooser row + value row
    optLayout->addWidget(new QLabel(tr("System setting:"), this), 3, 0);
    QVBoxLayout *setBlock = new QVBoxLayout();
    setBlock->setSpacing(4);
    QHBoxLayout *setRow = new QHBoxLayout();
    m_setNsCombo = new QComboBox(this);
    m_setNsCombo->addItems(QStringList() << "global" << "system" << "secure");
    for (int i = 0; i < m_setNsCombo->count(); ++i) {
        m_setNsCombo->setItemData(i, namespaceHint(m_setNsCombo->itemText(i)), Qt::ToolTipRole);
    }
    m_setNsCombo->setToolTip(namespaceHint(m_setNsCombo->currentText()));
    m_setNsCombo->setMinimumWidth(90);
    m_setKeyCombo = new QComboBox(this);
    m_setKeyCombo->setEditable(true);
    m_setKeyCombo->setMinimumWidth(200);
    for (int i = 0; i < kSettingsPresetCount; ++i) {
        // display Chinese purpose + raw key; the real key lives in itemData
        const QString key = QString::fromLatin1(kSettingsPresets[i].key);
        m_setKeyCombo->addItem(QString("%1（%2）").arg(tr(kSettingsPresets[i].label)).arg(key), key);
        m_setKeyCombo->setItemData(i, tr(kSettingsPresets[i].desc), Qt::ToolTipRole);
    }
    setRow->addWidget(m_setNsCombo);
    setRow->addWidget(m_setKeyCombo, 1);
    setBlock->addLayout(setRow);
    QHBoxLayout *setValueRow = new QHBoxLayout();
    m_setValueEdit = new QLineEdit(this);
    m_setValueEdit->setMinimumWidth(140);
    m_setBtn = new QPushButton(tr("Apply Setting"), this);
    setValueRow->addWidget(new QLabel(tr("Value:"), this));
    setValueRow->addWidget(m_setValueEdit, 1);
    setValueRow->addWidget(m_setBtn);
    setBlock->addLayout(setValueRow);
    optLayout->addLayout(setBlock, 3, 1);
    m_setDescLabel = new QLabel(this);
    m_setDescLabel->setWordWrap(true);
    m_setDescLabel->setMinimumHeight(30); // reserve two lines so the panel does not jump
    optLayout->addWidget(m_setDescLabel, 4, 1);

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
    actionRow->addSpacing(12);
    actionRow->addWidget(m_cancelBtn);
    optLayout->addLayout(actionRow, 5, 0, 1, 2);
    topLayout->addLayout(optLayout);

    // progress
    QHBoxLayout *progressRow = new QHBoxLayout();
    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 1);
    m_progress->setValue(0);
    m_progress->setFormat("%v/%m (%p%)");
    m_summaryLabel = new QLabel(tr("Select devices and files, then start."), this);
    progressRow->addWidget(m_progress, 1);
    progressRow->addWidget(m_summaryLabel, 1);
    // no stretch inside the scroll content: surplus viewport height must stay
    // below the option panel, never push the action row under the fold
    topLayout->setStretchFactor(deviceGroup, 0);
    topLayout->setStretchFactor(fileGroup, 0);

    // result table + filters
    QHBoxLayout *filterRow = new QHBoxLayout();
    filterRow->addWidget(new QLabel(tr("Filter:"), this));
    m_filterStatusCombo = new QComboBox(this);
    m_filterStatusCombo->addItems(QStringList() << tr("All") << tr("Waiting") << tr("Running")
                                                << tr("Success") << tr("Failed") << tr("Canceled"));
    m_filterDeviceCombo = new QComboBox(this);
    m_filterDeviceCombo->addItem(tr("All devices"));
    m_retryBtn = new QPushButton(tr("Retry Failed (%1)").arg(0), this);
    m_retryBtn->setEnabled(false);
    m_exportResultBtn = new QPushButton(tr("Export CSV"), this);
    filterRow->addWidget(m_filterStatusCombo);
    filterRow->addWidget(m_filterDeviceCombo);
    filterRow->addStretch();
    filterRow->addWidget(m_retryBtn);
    filterRow->addWidget(m_exportResultBtn);
    // filter bar lives with the result table, outside the scrolling option panel
    QWidget *bottomPanel = new QWidget(this);
    QVBoxLayout *bottomLayout = new QVBoxLayout(bottomPanel);
    bottomLayout->setContentsMargins(0, 0, 0, 0);
    bottomLayout->setSpacing(8);
    bottomLayout->addLayout(filterRow);

    m_resultTable = new QTableWidget(0, 6, this);
    QStringList headers;
    headers << tr("Device") << tr("File / Target") << tr("Action") << tr("Status") << tr("Detail") << tr("Tries");
    m_resultTable->setHorizontalHeaderLabels(headers);
    m_resultTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_resultTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_resultTable->setContextMenuPolicy(Qt::CustomContextMenu);
    m_resultTable->verticalHeader()->setVisible(false);
    QHeaderView *header = m_resultTable->horizontalHeader();
    header->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(1, QHeaderView::Interactive);
    header->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(4, QHeaderView::Stretch);
    header->setSectionResizeMode(5, QHeaderView::ResizeToContents);
    m_resultTable->setColumnWidth(1, 260);
    m_resultTable->setMinimumHeight(160);
    bottomLayout->addWidget(m_resultTable, 1);

    m_splitter = new QSplitter(Qt::Vertical, this);
    // the option panel grew two sub-rows; let it scroll on short windows
    // instead of squeezing the device list or the result table
    QScrollArea *topScroll = new QScrollArea(this);
    m_topScroll = topScroll;
    m_topPanel = topPanel;
    // not widgetResizable: the content keeps its natural height (see eventFilter)
    // so surplus viewport space can never inflate the groups and fold the actions
    topScroll->setWidgetResizable(false);
    topScroll->setFrameShape(QFrame::NoFrame);
    topScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    topScroll->setWidget(topPanel);
    topScroll->viewport()->installEventFilter(this);
    m_splitter->addWidget(topScroll);
    m_splitter->addWidget(bottomPanel);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->setSizes(QList<int>() << 800 << 240);
    mainLayout->addWidget(m_splitter, 1);
    mainLayout->addLayout(progressRow); // progress stays visible while options scroll

    connect(m_refreshBtn, &QPushButton::clicked, this, &BatchToolDialog::onRefreshDevices);
    connect(m_selectAllBtn, &QPushButton::clicked, this, &BatchToolDialog::onSelectAllDevices);
    connect(m_clearSelBtn, &QPushButton::clicked, this, &BatchToolDialog::onClearDeviceSelection);
    connect(m_infoBtn, &QPushButton::clicked, this, &BatchToolDialog::showDeviceInfo);
    connect(m_addFilesBtn, &QPushButton::clicked, this, &BatchToolDialog::onAddFiles);
    connect(m_addFolderBtn, &QPushButton::clicked, this, &BatchToolDialog::onAddFolder);
    connect(m_removeFilesBtn, &QPushButton::clicked, this, &BatchToolDialog::onRemoveFiles);
    connect(m_clearFilesBtn, &QPushButton::clicked, this, &BatchToolDialog::onClearFiles);
    connect(m_pushBtn, &QPushButton::clicked, this, &BatchToolDialog::onStartPush);
    connect(m_installBtn, &QPushButton::clicked, this, &BatchToolDialog::onStartInstall);
    connect(m_uninstallBtn, &QPushButton::clicked, this, &BatchToolDialog::onStartUninstall);
    connect(m_clearDataBtn, &QPushButton::clicked, this, &BatchToolDialog::onStartClearData);
    connect(m_clearCacheBtn, &QPushButton::clicked, this, &BatchToolDialog::onStartClearCache);
    connect(m_setBtn, &QPushButton::clicked, this, &BatchToolDialog::onStartSettings);
    connect(m_cancelBtn, &QPushButton::clicked, this, &BatchToolDialog::onCancel);
    connect(m_exportResultBtn, &QPushButton::clicked, this, &BatchToolDialog::exportResultCsv);
    connect(m_retryBtn, &QPushButton::clicked, this, &BatchToolDialog::onRetryFailed);
    connect(m_resultTable, &QTableWidget::customContextMenuRequested, this, &BatchToolDialog::showResultMenu);
    connect(m_filterStatusCombo, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
            this, [this](int) { applyResultFilter(); });
    connect(m_filterDeviceCombo, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
            this, [this](int) { applyResultFilter(); });
    connect(m_setKeyCombo, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
            this, &BatchToolDialog::applySettingsPreset);
    connect(m_setKeyCombo, &QComboBox::editTextChanged, this, [this](const QString &) {
        applySettingsPreset(m_setKeyCombo->currentIndex());
    });
    connect(m_pkgCombo, &QComboBox::editTextChanged, this, [this](const QString &) { updateActionButtons(); });
    connect(m_fgPkgBtn, &QPushButton::clicked, this, &BatchToolDialog::onFetchForegroundPkg);
    connect(m_setNsCombo, &QComboBox::currentTextChanged, this, [this](const QString &) {
        m_setNsCombo->setToolTip(namespaceHint(m_setNsCombo->currentText()));
        refreshSettingDesc();
    });
    connect(m_resultTable, &QTableWidget::cellDoubleClicked, this, [this](int row, int) { showRowDetail(row); });
    connect(m_splitter, &QSplitter::splitterMoved, this, [this](int, int) { saveUiState(); });
    connect(m_parallelSpin, static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged),
            this, [this](int) { saveUiState(); });
    connect(m_remotePathEdit, &QLineEdit::editingFinished, this, [this]() { saveUiState(); });

    // keyboard shortcuts
    QShortcut *selectAll = new QShortcut(QKeySequence(Qt::CTRL + Qt::Key_A), m_deviceList);
    connect(selectAll, &QShortcut::activated, this, &BatchToolDialog::onSelectAllDevices);
    QShortcut *delFiles = new QShortcut(QKeySequence::Delete, m_fileList);
    connect(delFiles, &QShortcut::activated, this, &BatchToolDialog::onRemoveFiles);
    QShortcut *enterDev = new QShortcut(QKeySequence(Qt::Key_Return), m_deviceList);
    connect(enterDev, &QShortcut::activated, this, &BatchToolDialog::onStartPush);
    QShortcut *ctrlEnter = new QShortcut(QKeySequence(Qt::CTRL + Qt::Key_Return), this);
    connect(ctrlEnter, &QShortcut::activated, this, [this]() {
        if (m_pushBtn->isEnabled()) {
            onStartPush();
        } else if (m_installBtn->isEnabled()) {
            onStartInstall();
        } else if (m_setBtn->isEnabled()) {
            onStartSettings();
        }
    });
    QShortcut *ctrlRetry = new QShortcut(QKeySequence(Qt::CTRL + Qt::Key_R), this);
    connect(ctrlRetry, &QShortcut::activated, this, &BatchToolDialog::onRetryFailed);

    // consistent 8px spacing scale and readable lists
    mainLayout->setSpacing(8);
    mainLayout->setContentsMargins(12, 12, 12, 12);
    topLayout->setSpacing(8);
    deviceLayout->setSpacing(8);
    fileLayout->setSpacing(8);
    optLayout->setSpacing(4);
    deviceBtnRow->setSpacing(8);
    fileBtnRow->setSpacing(8);
    flagsRow->setSpacing(8);
    pkgRow->setSpacing(8);
    appActionRow->setSpacing(8);
    pkgBlock->setSpacing(6);
    setRow->setSpacing(8);
    setValueRow->setSpacing(8);
    setBlock->setSpacing(6);
    actionRow->setSpacing(8);
    progressRow->setSpacing(8);
    filterRow->setSpacing(8);
    m_splitter->setHandleWidth(6);
    m_deviceList->setAlternatingRowColors(true);
    m_fileList->setAlternatingRowColors(true);
    m_resultTable->setAlternatingRowColors(true);
    m_pushBtn->setMinimumHeight(32);
    m_installBtn->setMinimumHeight(32);
    m_cancelBtn->setMinimumHeight(32);
    m_uninstallBtn->setMinimumHeight(32);
    m_clearDataBtn->setMinimumHeight(32);
    m_clearCacheBtn->setMinimumHeight(32);
    m_setBtn->setMinimumHeight(32);
    m_fgPkgBtn->setMinimumHeight(32);
    m_retryBtn->setMinimumHeight(32); // recovery action, keep it easy to hit
    // secondary buttons share one calmer height so rows do not look packed
    for (QPushButton *b : { m_refreshBtn, m_selectAllBtn, m_clearSelBtn, m_infoBtn,
                            m_addFilesBtn, m_addFolderBtn, m_removeFilesBtn, m_clearFilesBtn,
                            m_exportResultBtn }) {
        b->setMinimumHeight(28);
    }
    m_refreshBtn->setToolTip(tr("Re-list adb devices"));
    m_selectAllBtn->setToolTip(tr("Check all online devices (Ctrl+A in device list)"));
    m_clearSelBtn->setToolTip(tr("Uncheck all devices"));
    m_infoBtn->setToolTip(tr("Show collected device info and export CSV"));
    m_pushBtn->setToolTip(tr("Push the listed files to every checked device"));
    m_installBtn->setToolTip(tr("Install the listed APKs on every checked device"));
    m_uninstallBtn->setToolTip(tr("Uninstall the package(s) on every checked device"));
    m_clearDataBtn->setToolTip(tr("Clear app data on every checked device"));
    m_clearCacheBtn->setToolTip(tr("Clear app cache on every checked device"));
    m_setBtn->setToolTip(tr("Apply the system setting on every checked device"));
    m_cancelBtn->setToolTip(tr("Cancel running and queued tasks"));
    m_retryBtn->setToolTip(tr("Re-run the failed rows currently visible (Ctrl+R); files and packages stay the same, "
                              "the push directory and install options are taken from the current settings"));
    m_deviceList->setToolTip(tr("Double-click a row to toggle its check state"));
    m_resultTable->setToolTip(tr("Double-click a row to view the full output; right-click to retry"));

    applySettingsPreset(0);
    updateActionButtons();
    updateDeviceCount();
}

bool BatchToolDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (m_topScroll && watched == m_topScroll->viewport() && event->type() == QEvent::Resize) {
        // pin the scroll content to its natural size at the final width; extra
        // viewport height stays as dead space inside the scroll area
        m_topPanel->setFixedWidth(m_topScroll->viewport()->width());
        m_topPanel->setFixedHeight(m_topPanel->sizeHint().height());
    }
    return QDialog::eventFilter(watched, event);
}

void BatchToolDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    // after the first real layout pass, keep the whole option panel (incl. the
    // primary action buttons) above the scroll fold whenever the window allows
    QScrollArea *sa = qobject_cast<QScrollArea *>(m_splitter->widget(0));
    if (sa && sa->widget()) {
        const QList<int> s = m_splitter->sizes();
        // measure the real bottom of the primary action row in dialog coords
        // (sizeHint underestimates group-box chrome) and lift the fold above it
        const int bottomDlg = m_pushBtn->mapTo(this, QPoint(0, m_pushBtn->height())).y();
        if (s.size() == 2 && bottomDlg > s.at(0) - 4) {
            m_splitter->setSizes(QList<int>() << bottomDlg + 8 << s.at(1));
        }
        // geometry may still settle after show; re-check once the layout is final
        QTimer::singleShot(100, this, [this]() {
            QScrollArea *sa2 = qobject_cast<QScrollArea *>(m_splitter->widget(0));
            if (!sa2 || !sa2->widget()) {
                return;
            }
            // re-check once the layout is final (word-wrapped desc settles late)
            const QList<int> s2 = m_splitter->sizes();
            const int bottom2 = m_pushBtn->mapTo(this, QPoint(0, m_pushBtn->height())).y();
            if (s2.size() == 2 && bottom2 > s2.at(0) - 4) {
                m_splitter->setSizes(QList<int>() << bottom2 + 8 << s2.at(1));
            }
        });
    }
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
    saveUiState();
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
    QSet<QString> checked;
    for (int i = 0; i < m_deviceList->count(); ++i) {
        QListWidgetItem *item = m_deviceList->item(i);
        if (item->checkState() == Qt::Checked) {
            checked.insert(item->data(Qt::UserRole).toString());
        }
    }
    m_deviceList->clear();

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
        item->setData(Qt::UserRole + 1, text); // base text for later augmentation
        Qt::ItemFlags flags = Qt::ItemIsSelectable | Qt::ItemIsUserCheckable;
        if (online) {
            flags |= Qt::ItemIsEnabled;
        } else {
            item->setForeground(QColor(150, 150, 150)); // offline highlight
        }
        item->setFlags(flags);
        item->setCheckState(online && checked.contains(serial) ? Qt::Checked : Qt::Unchecked);
        DeviceInfo info = m_info.value(serial);
        info.model = model;
        info.state = state;
        m_info.insert(serial, info);
    }
    // refresh device filter options
    const QString curDev = m_filterDeviceCombo->currentText();
    m_filterDeviceCombo->clear();
    m_filterDeviceCombo->addItem(tr("All devices"));
    for (int i = 0; i < m_deviceList->count(); ++i) {
        m_filterDeviceCombo->addItem(m_deviceList->item(i)->data(Qt::UserRole).toString());
    }
    int di = m_filterDeviceCombo->findText(curDev);
    m_filterDeviceCombo->setCurrentIndex(di >= 0 ? di : 0);
    updateActionButtons();
    updateDeviceCount();
    updateDeviceQueueCounts();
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

QStringList BatchToolDialog::packageList() const
{
    QStringList pkgs;
    const QStringList parts = m_pkgCombo->currentText().split(QRegularExpression("[,;\\s]+"), Qt::SkipEmptyParts);
    for (const QString &p : parts) {
        if (!pkgs.contains(p)) {
            pkgs << p;
        }
    }
    return pkgs;
}

void BatchToolDialog::rememberPackage(const QString &text)
{
    const QString t = text.trimmed();
    if (t.isEmpty()) {
        return;
    }
    const int existing = m_pkgCombo->findText(t);
    if (existing == 0) {
        return; // already most recent
    }
    if (existing > 0) {
        m_pkgCombo->removeItem(existing);
    }
    m_pkgCombo->insertItem(0, t);
    while (m_pkgCombo->count() > 10) {
        m_pkgCombo->removeItem(m_pkgCombo->count() - 1);
    }
    QStringList hist;
    for (int i = 0; i < m_pkgCombo->count(); ++i) {
        hist << m_pkgCombo->itemText(i);
    }
    Config::getInstance().setBatchUiValue("PkgHistory", hist);
}

void BatchToolDialog::onStartPush()
{
    startTasks(TaskType::Push);
}

void BatchToolDialog::onStartInstall()
{
    startTasks(TaskType::Install);
}

void BatchToolDialog::onStartUninstall()
{
    startTasks(TaskType::Uninstall);
}

void BatchToolDialog::onStartClearData()
{
    startTasks(TaskType::ClearData);
}

void BatchToolDialog::onStartClearCache()
{
    startTasks(TaskType::ClearCache);
}

void BatchToolDialog::onStartSettings()
{
    startTasks(TaskType::Settings);
}

bool BatchToolDialog::confirmDestructive(const QString &action, const QStringList &serials, const QStringList &pkgs)
{
    const QString msg = tr("About to %1 on %2 device(s):\n%3\n\nPackage(s): %4\n\nThis cannot be undone. Continue?")
                            .arg(action)
                            .arg(serials.size())
                            .arg(serials.join(", "))
                            .arg(pkgs.join(", "));
    return QMessageBox::warning(this, tr("Confirm Destructive Action"), msg,
                                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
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
    if (type == TaskType::Uninstall || type == TaskType::ClearData || type == TaskType::ClearCache) {
        rememberPackage(m_pkgCombo->currentText());
    }
    QStringList payloads;
    QString actionText;
    if (type == TaskType::Settings) {
        m_setNs = m_setNsCombo->currentText().trimmed();
        m_setKey = currentSettingKey();
        m_setValue = m_setValueEdit->text().trimmed();
        if (m_setKey.isEmpty()) {
            QMessageBox::information(this, tr("Batch Tools"), tr("No setting key specified."));
            return;
        }
        payloads << m_setValue;
        actionText = tr("Settings");
    } else if (type == TaskType::Uninstall || type == TaskType::ClearData || type == TaskType::ClearCache) {
        const QStringList pkgs = packageList();
        if (pkgs.isEmpty()) {
            QMessageBox::information(this, tr("Batch Tools"), tr("No package name specified."));
            return;
        }
        if (type == TaskType::Uninstall) {
            actionText = tr("Uninstall");
        } else if (type == TaskType::ClearData) {
            actionText = tr("Clear Data");
        } else {
            actionText = tr("Clear Cache");
        }
        if (!confirmDestructive(actionText, serials, pkgs)) {
            return;
        }
        payloads = pkgs;
    } else {
        for (int i = 0; i < m_fileList->count(); ++i) {
            const QString path = m_fileList->item(i)->data(Qt::UserRole).toString();
            if (type == TaskType::Install && QFileInfo(path).suffix().toLower() != "apk") {
                continue;
            }
            payloads << path;
        }
        if (payloads.isEmpty()) {
            QMessageBox::information(this, tr("Batch Tools"),
                type == TaskType::Install ? tr("No APK files in the list.") : tr("No files to send."));
            return;
        }
        actionText = (type == TaskType::Push) ? tr("Push") : tr("Install");
    }

    qDeleteAll(m_workers);
    m_workers.clear();
    m_resultTable->setRowCount(0);
    m_fullDetail.clear();
    m_rowTask.clear();
    m_retryRows.clear();
    m_retryRun = false;
    m_retrySkipped = 0;
    m_total = serials.size() * payloads.size();
    m_done = 0;
    m_failed = 0;
    m_canceled = 0;
    m_progress->setRange(0, m_total);
    m_progress->setValue(0);

    for (const QString &serial : serials) {
        DeviceWorker *worker = new DeviceWorker();
        worker->serial = serial;
        for (const QString &payload : payloads) {
            Task task;
            task.serial = serial;
            task.localPath = payload;
            task.type = type;
            task.row = m_resultTable->rowCount();
            fillTaskOptions(&task);
            m_resultTable->insertRow(task.row);
            m_resultTable->setItem(task.row, 0, new QTableWidgetItem(serial));
            QString target;
            if (type == TaskType::Settings) {
                target = task.setNs + "/" + task.setKey;
            } else if (type == TaskType::Push || type == TaskType::Install) {
                target = QDir::toNativeSeparators(payload);
            } else {
                target = payload;
            }
            QTableWidgetItem *targetItem = new QTableWidgetItem(target);
            targetItem->setToolTip(payload);
            m_resultTable->setItem(task.row, 1, targetItem);
            m_resultTable->setItem(task.row, 2, new QTableWidgetItem(actionText));
            m_resultTable->setItem(task.row, 3, new QTableWidgetItem());
            m_resultTable->setItem(task.row, 4, new QTableWidgetItem());
            m_resultTable->setItem(task.row, 5, new QTableWidgetItem("0"));
            m_rowTask.insert(task.row, task);
            setTaskState(task.row, TaskState::Waiting, "");
            worker->queue.enqueue(task);
        }
        m_workers.append(worker);
    }

    setRunning(true);
    updateDeviceQueueCounts();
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
    updateDeviceQueueCounts();
}

void BatchToolDialog::startNext(DeviceWorker *worker)
{
    Task task = worker->queue.dequeue();
    ++task.attempts;
    m_rowTask.insert(task.row, task);
    worker->current = task;
    worker->busy = true;
    worker->mkdirPhase = false;
    if (QTableWidgetItem *tries = m_resultTable->item(task.row, 5)) {
        tries->setText(QString::number(task.attempts));
        tries->setToolTip(tr("Executed %1 time(s)").arg(task.attempts));
    }
    setTaskState(task.row, TaskState::Running, "");

    qsc::AdbProcess *adb = new qsc::AdbProcess(this);
    worker->adb = adb;
    connect(adb, &qsc::AdbProcess::adbProcessResult, this, [this, worker](qsc::AdbProcess::ADB_EXEC_RESULT result) {
        onWorkerResult(worker, result);
    });
    if (task.type == TaskType::Push) {
        // ensure the target directory exists before pushing
        worker->mkdirPhase = true;
        adb->execute(task.serial, QStringList() << "shell" << "mkdir" << "-p" << task.remoteDir);
    } else if (task.type == TaskType::Install) {
        QStringList args;
        args << "install" << task.installFlags << task.localPath;
        adb->execute(task.serial, args);
    } else if (task.type == TaskType::Uninstall) {
        QStringList args;
        args << "shell" << "pm" << "uninstall";
        if (task.keepData) {
            args << "-k";
        }
        args << task.localPath;
        adb->execute(task.serial, args);
    } else if (task.type == TaskType::ClearData) {
        adb->execute(task.serial, QStringList() << "shell" << "pm" << "clear" << task.localPath);
    } else if (task.type == TaskType::ClearCache) {
        adb->execute(task.serial, QStringList() << "shell" << "pm" << "clear" << "--cache-only" << task.localPath);
    } else {
        adb->execute(task.serial, QStringList() << "shell" << "settings" << "put" << task.setNs << task.setKey << task.setValue);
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
    // push: first phase was mkdir -p; on success run the actual push
    if (worker->mkdirPhase) {
        worker->mkdirPhase = false;
        if (result != qsc::AdbProcess::AER_SUCCESS_EXEC) {
            const QString err = adb->getErrorOut().trimmed();
            finishTask(worker, false, friendlyError(err.isEmpty() ? adb->getStdOut() : err));
            return;
        }
        adb->push(worker->current.serial, worker->current.localPath, worker->current.remoteDir);
        return;
    }
    bool success = (result == qsc::AdbProcess::AER_SUCCESS_EXEC);
    const QString out = adb->getStdOut();
    const QString err = adb->getErrorOut();
    const QString raw = (success ? out : (err.isEmpty() ? out : err)).trimmed();
    const TaskType type = worker->current.type;
    if (success) {
        const QString o = out.trimmed();
        if (o.contains("Failure [") || o.contains("error:") || o.startsWith("Failed")) {
            success = false;
        } else if (type == TaskType::Uninstall && !o.contains("Success")) {
            success = false;
        } else if ((type == TaskType::ClearData || type == TaskType::ClearCache) && !o.isEmpty() && !o.contains("Success")) {
            success = false;
        }
    }
    m_fullDetail.insert(worker->current.row, raw);
    QString detail = success ? raw : friendlyError(raw);
    if (success && type == TaskType::Settings) {
        detail = worker->current.setNs + "/" + worker->current.setKey + "=" + worker->current.setValue;
    }
    finishTask(worker, success, detail.trimmed());
}

QString BatchToolDialog::friendlyError(const QString &raw) const
{
    struct Map { const char *needle; const char *zh; };
    static const Map maps[] = {
        { "INSTALL_FAILED_UPDATE_INCOMPATIBLE", "签名冲突：与已安装版本签名不一致，建议先卸载再安装" },
        { "signatures do not match", "签名冲突：与已安装版本签名不一致，建议先卸载再安装" },
        { "INSTALL_FAILED_VERSION_DOWNGRADE", "版本降级：已安装更高版本，勾选 -d 允许降级或先卸载" },
        { "INSTALL_FAILED_INSUFFICIENT_STORAGE", "设备存储空间不足" },
        { "INSTALL_FAILED_ALREADY_EXISTS", "应用已存在：勾选 -r 覆盖安装" },
        { "INSTALL_FAILED_INVALID_APK", "APK 无效" },
        { "INSTALL_PARSE_FAILED", "APK 解析失败（文件损坏或不完整）" },
        { "INSTALL_FAILED_NO_MATCHING_ABIS", "CPU 架构不匹配（ABI 不符）" },
        { "INSTALL_FAILED_OLDER_SDK", "系统版本过低，低于 APK 最低要求" },
        { "INSTALL_FAILED_NEWER_SDK", "系统版本高于 APK 支持范围" },
        { "INSTALL_FAILED_MISSING_SHARED_LIBRARY", "缺少所需共享库" },
        { "INSTALL_FAILED_CONFLICTING_PROVIDER", "ContentProvider 冲突" },
        { "INSTALL_FAILED_TEST_ONLY", "testOnly 包：需使用 adb install -t" },
        { "INSTALL_FAILED_USER_RESTRICTED", "安装被用户/系统限制（允许未知来源或 USB 安装）" },
        { "INSTALL_PARSE_FAILED_NO_CERTIFICATES", "APK 未签名" },
        { "INSTALL_FAILED_INVALID_URI", "无效的安装路径/URI" },
        { "device offline", "设备离线" },
        { "device unauthorized", "设备未授权：请在设备上允许 USB 调试" },
        { "no devices", "未找到设备" },
        { "connection reset", "连接被重置" },
        { "error: closed", "连接已关闭" },
        { "Permission denied", "权限不足（部分操作需 root）" },
        { "WRITE_SECURE_SETTINGS", "权限不足：该机型 shell 无 WRITE_SECURE_SETTINGS，global/secure 设置被系统拒绝" },
        { "WRITE_SETTINGS", "权限不足：该机型 shell 无 WRITE_SETTINGS，system 设置被系统拒绝" },
        { "SecurityException", "系统安全策略拒绝（权限不足）" },
        { "not installed", "应用未安装" },
        { "Unknown package", "未知包名" },
        { "Failed", "执行失败：包名不存在或无权限" },
    };
    for (const Map &m : maps) {
        if (raw.contains(QString::fromLatin1(m.needle), Qt::CaseInsensitive)) {
            return QString::fromUtf8(m.zh);
        }
    }
    return raw;
}

void BatchToolDialog::finishTask(DeviceWorker *worker, bool success, const QString &detail)
{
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
    worker->mkdirPhase = false;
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
    if (m_retryRun) {
        int ok = 0;
        int bad = 0;
        for (int row : m_retryRows) {
            if (taskState(row) == TaskState::Success) {
                ++ok;
            } else if (taskState(row) == TaskState::Failed) {
                ++bad;
            }
        }
        QString msg = tr("Retry finished: %1 succeeded, %2 still failed").arg(ok).arg(bad);
        if (m_retrySkipped > 0) {
            msg += "  ·  " + tr("Skipped %1 task(s): device offline").arg(m_retrySkipped);
        }
        m_summaryLabel->setText(msg);
        m_retryRun = false;
    } else {
        m_summaryLabel->setText(tr("Done: %1 succeeded, %2 failed").arg(m_done - m_failed).arg(m_failed));
    }
    QApplication::beep();
    updateDeviceQueueCounts();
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
    updateDeviceQueueCounts();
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
    m_infoBtn->setEnabled(idle);
    m_addFilesBtn->setEnabled(idle);
    m_addFolderBtn->setEnabled(idle);
    m_removeFilesBtn->setEnabled(idle);
    m_clearFilesBtn->setEnabled(idle);
    m_remotePathEdit->setEnabled(idle);
    m_installRCheck->setEnabled(idle);
    m_installGCheck->setEnabled(idle);
    m_installDCheck->setEnabled(idle);
    m_parallelSpin->setEnabled(idle);
    m_pkgCombo->setEnabled(idle);
    m_uninstallKCheck->setEnabled(idle);
    m_setNsCombo->setEnabled(idle);
    m_setKeyCombo->setEnabled(idle);
    m_setValueEdit->setEnabled(idle);
    m_cancelBtn->setEnabled(running);
    updateActionButtons();
}

void BatchToolDialog::updateActionButtons()
{
    const bool hasSelection = !selectedSerials().isEmpty();
    const bool hasFiles = m_fileList->count() > 0;
    const bool hasPkg = !packageList().isEmpty();
    m_pushBtn->setEnabled(!m_running && hasSelection && hasFiles);
    m_installBtn->setEnabled(!m_running && hasSelection && hasApkFiles());
    m_uninstallBtn->setEnabled(!m_running && hasSelection && hasPkg);
    m_clearDataBtn->setEnabled(!m_running && hasSelection && hasPkg);
    m_clearCacheBtn->setEnabled(!m_running && hasSelection && hasPkg);
    m_setBtn->setEnabled(!m_running && hasSelection && !currentSettingKey().isEmpty());
    m_fgPkgBtn->setEnabled(!m_running && hasSelection && !m_fgAdb);
    m_exportResultBtn->setEnabled(m_resultTable->rowCount() > 0);
    updateRetryButton();
}

void BatchToolDialog::updateDeviceCount()
{
    int total = 0;
    int sel = 0;
    for (int i = 0; i < m_deviceList->count(); ++i) {
        QListWidgetItem *item = m_deviceList->item(i);
        if (item->flags() & Qt::ItemIsEnabled) {
            ++total;
            if (item->checkState() == Qt::Checked) {
                ++sel;
            }
        }
    }
    m_deviceCountLabel->setText(total == 0 ? tr("No device, click Refresh")
                                           : tr("Selected %1 / %2").arg(sel).arg(total));
}

void BatchToolDialog::updateDeviceQueueCounts()
{
    QHash<QString, int> pending;
    for (DeviceWorker *worker : m_workers) {
        pending.insert(worker->serial, worker->queue.size() + (worker->busy ? 1 : 0));
    }
    for (int i = 0; i < m_deviceList->count(); ++i) {
        QListWidgetItem *item = m_deviceList->item(i);
        const QString serial = item->data(Qt::UserRole).toString();
        QString text = item->data(Qt::UserRole + 1).toString();
        const DeviceInfo info = m_info.value(serial);
        if (!info.android.isEmpty()) {
            text += "  ·  Android " + info.android;
        }
        if (!info.battery.isEmpty()) {
            text += "  ·  " + tr("Battery %1%").arg(info.battery);
        }
        const int n = pending.value(serial, 0);
        if (n > 0) {
            text += "  ·  " + tr("Pending %1").arg(n);
        }
        item->setText(text);
    }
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
    applyResultFilter();
    updateActionButtons();
}

BatchToolDialog::TaskState BatchToolDialog::taskState(int row) const
{
    QTableWidgetItem *statusItem = m_resultTable->item(row, 3);
    if (!statusItem) {
        return TaskState::Waiting;
    }
    return static_cast<TaskState>(statusItem->data(Qt::UserRole).toInt());
}

void BatchToolDialog::applyResultFilter()
{
    const int statusIdx = m_filterStatusCombo->currentIndex(); // 0=all,1waiting,2running,3success,4failed,5canceled
    const QString devFilter = m_filterDeviceCombo->currentIndex() <= 0 ? QString() : m_filterDeviceCombo->currentText();
    for (int row = 0; row < m_resultTable->rowCount(); ++row) {
        bool hide = false;
        if (statusIdx > 0) {
            // combo 1..5 maps to TaskState Waiting(0)..Canceled(4)
            hide = (static_cast<int>(taskState(row)) != statusIdx - 1);
        }
        if (!hide && !devFilter.isEmpty()) {
            hide = (m_resultTable->item(row, 0)->text() != devFilter);
        }
        m_resultTable->setRowHidden(row, hide);
    }
    updateRetryButton(); // the retry count follows the current filter
}

void BatchToolDialog::exportResultCsv()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("Export Result CSV"), "batch_result.csv", tr("CSV (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, tr("Batch Tools"), tr("Cannot write file: %1").arg(path));
        return;
    }
    QTextStream ts(&f);
    ts.setCodec("UTF-8");
    ts.setGenerateByteOrderMark(true);
    ts << "Device,File/Target,Action,Status,Detail,Tries\n";
    for (int row = 0; row < m_resultTable->rowCount(); ++row) {
        ts << csvEscape(m_resultTable->item(row, 0)->text()) << ','
           << csvEscape(m_resultTable->item(row, 1)->text()) << ','
           << csvEscape(m_resultTable->item(row, 2)->text()) << ','
           << csvEscape(m_resultTable->item(row, 3)->text()) << ','
           << csvEscape(m_fullDetail.value(row, m_resultTable->item(row, 4)->text())) << ','
           << csvEscape(m_resultTable->item(row, 5) ? m_resultTable->item(row, 5)->text() : QString()) << '\n';
    }
    f.close();
    m_summaryLabel->setText(tr("Exported: %1").arg(path));
}

void BatchToolDialog::fillTaskOptions(Task *task) const
{
    if (!task) {
        return;
    }
    if (task->type == TaskType::Push || task->type == TaskType::Install) {
        QString dir = m_remotePathEdit->text().trimmed();
        if (dir.isEmpty()) {
            dir = "/sdcard/";
        }
        if (!dir.endsWith('/')) {
            dir += '/';
        }
        task->remoteDir = dir;
        task->installFlags.clear();
        if (m_installRCheck->isChecked()) {
            task->installFlags << "-r";
        }
        if (m_installGCheck->isChecked()) {
            task->installFlags << "-g";
        }
        if (m_installDCheck->isChecked()) {
            task->installFlags << "-d";
        }
    } else if (task->type == TaskType::Settings) {
        task->setNs = m_setNsCombo->currentText().trimmed();
        task->setKey = currentSettingKey();
        task->setValue = m_setValueEdit->text().trimmed();
    } else {
        task->keepData = m_uninstallKCheck->isChecked();
    }
}

QList<int> BatchToolDialog::failedRows(bool visibleOnly) const
{
    QList<int> rows;
    for (int row = 0; row < m_resultTable->rowCount(); ++row) {
        if (taskState(row) != TaskState::Failed || !m_rowTask.contains(row)) {
            continue;
        }
        if (visibleOnly && m_resultTable->isRowHidden(row)) {
            continue;
        }
        rows << row;
    }
    return rows;
}

void BatchToolDialog::updateRetryButton()
{
    const int n = failedRows(true).size();
    m_retryBtn->setText(tr("Retry Failed (%1)").arg(n));
    m_retryBtn->setEnabled(!m_running && !anyBusy() && n > 0);
}

void BatchToolDialog::onRetryFailed()
{
    retryRows(failedRows(true));
}

void BatchToolDialog::retryRows(const QList<int> &rows)
{
    if (m_running || anyBusy()) {
        return;
    }
    QList<int> wanted;
    for (int row : rows) {
        if (row >= 0 && row < m_resultTable->rowCount() && taskState(row) == TaskState::Failed
            && m_rowTask.contains(row) && !wanted.contains(row)) {
            wanted << row;
        }
    }
    if (wanted.isEmpty()) {
        m_summaryLabel->setText(tr("No failed task to retry."));
        return;
    }
    QSet<QString> online;
    for (int i = 0; i < m_deviceList->count(); ++i) {
        QListWidgetItem *item = m_deviceList->item(i);
        if (item->flags() & Qt::ItemIsEnabled) {
            online.insert(item->data(Qt::UserRole).toString());
        }
    }
    // watching a "failed only" filter would hide the rows as soon as they re-run
    if (m_filterStatusCombo->currentIndex() == 4) {
        m_filterStatusCombo->setCurrentIndex(0);
    }

    qDeleteAll(m_workers);
    m_workers.clear();
    QHash<QString, DeviceWorker *> bySerial;
    QList<int> queued;
    int skipped = 0;
    for (int row : wanted) {
        Task task = m_rowTask.value(row);
        if (!online.contains(task.serial)) {
            // keep the row failed and say why, instead of failing again blindly
            ++skipped;
            const QString hint = tr("Device offline, not retried");
            QString detail = m_resultTable->item(row, 4) ? m_resultTable->item(row, 4)->text() : QString();
            if (!detail.contains(hint)) {
                detail = detail.isEmpty() ? hint : detail + "  ·  " + hint;
            }
            setTaskState(row, TaskState::Failed, detail);
            continue;
        }
        // same device + same file/package, options re-read so a corrected
        // directory or a newly ticked install flag takes effect on the retry
        fillTaskOptions(&task);
        if (task.type == TaskType::Settings && m_resultTable->item(row, 1)) {
            m_resultTable->item(row, 1)->setText(task.setNs + "/" + task.setKey);
        }
        --m_done;
        --m_failed;
        m_rowTask.insert(row, task);
        DeviceWorker *worker = bySerial.value(task.serial, nullptr);
        if (!worker) {
            worker = new DeviceWorker();
            worker->serial = task.serial;
            bySerial.insert(task.serial, worker);
            m_workers.append(worker);
        }
        worker->queue.enqueue(task);
        queued << row;
        setTaskState(row, TaskState::Waiting, "");
    }
    m_retrySkipped = skipped;
    m_retryRows = queued;
    if (queued.isEmpty()) {
        m_retryRun = false;
        m_summaryLabel->setText(tr("Skipped %1 task(s): device offline").arg(skipped));
        updateRetryButton();
        return;
    }
    m_retryRun = true;
    m_progress->setRange(0, m_total);
    m_progress->setValue(m_done);
    setRunning(true);
    m_summaryLabel->setText(tr("Retrying %1 task(s)...").arg(queued.size()));
    updateDeviceQueueCounts();
    pumpWorkers();
}

void BatchToolDialog::showRowDetail(int row)
{
    if (row < 0 || row >= m_resultTable->rowCount()) {
        return;
    }
    QMessageBox box(this);
    box.setWindowTitle(tr("Task Detail"));
    box.setText(QString("%1  %2  %3")
                    .arg(m_resultTable->item(row, 0)->text(),
                         m_resultTable->item(row, 2)->text(),
                         m_resultTable->item(row, 3)->text()));
    box.setDetailedText(m_fullDetail.value(row));
    box.exec();
}

void BatchToolDialog::showResultMenu(const QPoint &pos)
{
    QTableWidgetItem *item = m_resultTable->itemAt(pos);
    if (!item) {
        return;
    }
    const int row = item->row();
    const bool idle = !m_running && !anyBusy();
    QMenu menu(this);
    QAction *retryOne = menu.addAction(tr("Retry this row"));
    retryOne->setEnabled(idle && taskState(row) == TaskState::Failed);

    QList<int> selRows;
    for (QTableWidgetItem *s : m_resultTable->selectedItems()) {
        if (!selRows.contains(s->row())) {
            selRows << s->row();
        }
    }
    int selFailed = 0;
    for (int r : selRows) {
        if (taskState(r) == TaskState::Failed) {
            ++selFailed;
        }
    }
    QAction *retrySel = menu.addAction(tr("Retry selected failed rows (%1)").arg(selFailed));
    retrySel->setEnabled(idle && selFailed > 0);

    const QString serial = m_resultTable->item(row, 0)->text();
    QList<int> devRows;
    for (int r = 0; r < m_resultTable->rowCount(); ++r) {
        if (m_resultTable->item(r, 0)->text() == serial && taskState(r) == TaskState::Failed) {
            devRows << r;
        }
    }
    QAction *retryDev = menu.addAction(tr("Retry failed rows of this device (%1)").arg(devRows.size()));
    retryDev->setEnabled(idle && !devRows.isEmpty());
    menu.addSeparator();
    QAction *detailAct = menu.addAction(tr("View full output"));
    QAction *copyAct = menu.addAction(tr("Copy detail"));

    QAction *chosen = menu.exec(m_resultTable->viewport()->mapToGlobal(pos));
    if (!chosen) {
        return;
    }
    if (chosen == retryOne) {
        retryRows(QList<int>() << row);
    } else if (chosen == retrySel) {
        retryRows(selRows);
    } else if (chosen == retryDev) {
        retryRows(devRows);
    } else if (chosen == copyAct) {
        QApplication::clipboard()->setText(m_fullDetail.value(row, m_resultTable->item(row, 4)->text()));
    } else if (chosen == detailAct) {
        showRowDetail(row);
    }
}

QString BatchToolDialog::currentSettingKey() const
{
    const QString txt = m_setKeyCombo->currentText().trimmed();
    const int idx = m_setKeyCombo->currentIndex();
    if (idx >= 0 && m_setKeyCombo->itemText(idx) == txt) {
        return m_setKeyCombo->itemData(idx).toString();
    }
    const int f = m_setKeyCombo->findText(txt);
    if (f >= 0) {
        return m_setKeyCombo->itemData(f).toString();
    }
    return txt; // custom key typed by the user
}

void BatchToolDialog::applySettingsPreset(int index)
{
    const QString key = currentSettingKey();
    for (int i = 0; i < kSettingsPresetCount; ++i) {
        if (key == QString::fromLatin1(kSettingsPresets[i].key)) {
            m_setNsCombo->setCurrentText(QString::fromLatin1(kSettingsPresets[i].ns));
            m_setValueEdit->setText(QString::fromLatin1(kSettingsPresets[i].value));
            refreshSettingDesc();
            updateActionButtons();
            return;
        }
    }
    Q_UNUSED(index);
    refreshSettingDesc();
    updateActionButtons();
}

QString BatchToolDialog::namespaceHint(const QString &ns) const
{
    if (ns == QLatin1String("global")) {
        return tr("global: device-wide, applies to all users; most general switches live here");
    }
    if (ns == QLatin1String("system")) {
        return tr("system: system UI/display preferences such as brightness and screen timeout");
    }
    if (ns == QLatin1String("secure")) {
        return tr("secure: security-sensitive settings; plain adb shell is often denied");
    }
    return ns;
}

void BatchToolDialog::refreshSettingDesc()
{
    const QString key = currentSettingKey();
    QString desc;
    for (int i = 0; i < kSettingsPresetCount; ++i) {
        if (key == QString::fromLatin1(kSettingsPresets[i].key)) {
            desc = tr(kSettingsPresets[i].desc);
            break;
        }
    }
    if (desc.isEmpty()) {
        desc = tr("Custom key: choose namespace and value manually");
    }
    // purpose of the value plus what the chosen namespace means, both in Chinese
    m_setDescLabel->setText(QString("%1\n%2").arg(desc).arg(namespaceHint(m_setNsCombo->currentText())));
}

void BatchToolDialog::onFetchForegroundPkg()
{
    if (m_fgAdb) {
        return;
    }
    const QStringList sel = selectedSerials();
    if (sel.isEmpty()) {
        m_summaryLabel->setText(tr("Check one device first to read its foreground package"));
        return;
    }
    const QString serial = sel.first();
    m_fgAdb = new qsc::AdbProcess(this);
    m_fgPkgBtn->setEnabled(false);
    connect(m_fgAdb, &qsc::AdbProcess::adbProcessResult, this,
            [this, serial](qsc::AdbProcess::ADB_EXEC_RESULT result) {
        if (result == qsc::AdbProcess::AER_SUCCESS_START) {
            return;
        }
        QString pkg;
        if (result == qsc::AdbProcess::AER_SUCCESS_EXEC) {
            const QString out = m_fgAdb->getStdOut();
            // ROMs differ: mResumedActivity / topResumedActivity / ResumedActivity,
            // plus window focus and the top-activity stack as fallbacks.
            QRegularExpression re("(?:ResumedActivity|mCurrentFocus|mFocusedApp)[^\\n]*?\\s"
                                  "([A-Za-z][A-Za-z0-9_]*(?:\\.[A-Za-z0-9_]+)+)/");
            QRegularExpressionMatch m = re.match(out);
            if (!m.hasMatch()) {
                re = QRegularExpression("ACTIVITY\\s+([A-Za-z][A-Za-z0-9_]*(?:\\.[A-Za-z0-9_]+)+)/");
                m = re.match(out);
            }
            if (m.hasMatch()) {
                pkg = m.captured(1);
            }
        }
        if (!pkg.isEmpty() && pkg != QLatin1String("android") && !pkg.contains(QLatin1String("systemui"))) {
            m_pkgCombo->setEditText(pkg);
            rememberPackage(pkg);
            m_summaryLabel->setText(tr("Foreground package: %1").arg(pkg));
        } else if (!pkg.isEmpty()) {
            m_summaryLabel->setText(tr("Foreground is system UI (%1); open the target app on device first").arg(pkg));
        } else {
            m_summaryLabel->setText(tr("Cannot detect foreground package on %1 (launcher/lock screen?)").arg(serial));
        }
        m_fgAdb->deleteLater();
        m_fgAdb = nullptr;
        updateActionButtons();
    });
    m_fgAdb->execute(serial, QStringList() << "shell"
                     << "dumpsys activity activities | grep -E \"ResumedActivity\"; "
                        "dumpsys window | grep -E \"mCurrentFocus|mFocusedApp\"; "
                        "dumpsys activity top | grep ACTIVITY");
}

void BatchToolDialog::collectDeviceInfo()
{
    for (int i = 0; i < m_deviceList->count(); ++i) {
        QListWidgetItem *item = m_deviceList->item(i);
        if (!(item->flags() & Qt::ItemIsEnabled)) {
            continue;
        }
        const QString serial = item->data(Qt::UserRole).toString();
        if (m_infoAdb.contains(serial)) {
            continue;
        }
        qsc::AdbProcess *adb = new qsc::AdbProcess(this);
        m_infoAdb.insert(serial, adb);
        connect(adb, &qsc::AdbProcess::adbProcessResult, this, [this, serial, adb](qsc::AdbProcess::ADB_EXEC_RESULT result) {
            if (result == qsc::AdbProcess::AER_SUCCESS_START) {
                return;
            }
            if (result == qsc::AdbProcess::AER_SUCCESS_EXEC) {
                const QString out = adb->getStdOut();
                QRegularExpression::PatternOptions opt = QRegularExpression::DotMatchesEverythingOption;
                DeviceInfo info = m_info.value(serial);
                QRegularExpressionMatch m;
                m = QRegularExpression("M=(.*?)V=", opt).match(out);
                if (m.hasMatch()) info.model = m.captured(1).trimmed();
                m = QRegularExpression("V=(.*?)I=", opt).match(out);
                if (m.hasMatch()) info.android = m.captured(1).trimmed();
                m = QRegularExpression("I=(.*?)B=", opt).match(out);
                if (m.hasMatch()) info.ip = m.captured(1).trimmed();
                m = QRegularExpression("B=.*?(\\d+)", opt).match(out);
                if (m.hasMatch()) info.battery = m.captured(1).trimmed();
                if (info.ip.isEmpty() && serial.contains(':')) {
                    info.ip = serial.section(':', 0, 0);
                }
                m_info.insert(serial, info);
            }
            m_infoAdb.remove(serial);
            adb->deleteLater();
            updateDeviceQueueCounts();
        });
        const QString cmd = "echo M=$(getprop ro.product.model); echo V=$(getprop ro.build.version.release); "
                            "echo I=$(getprop dhcp.wlan0.ipaddress); echo B=$(dumpsys battery | grep level)";
        adb->execute(serial, QStringList() << "shell" << cmd);
    }
}

void BatchToolDialog::showDeviceInfo()
{
    collectDeviceInfo();
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Device Info"));
    dlg.resize(760, 420);
    QVBoxLayout *lay = new QVBoxLayout(&dlg);
    QTableWidget *table = new QTableWidget(0, 6, &dlg);
    table->setHorizontalHeaderLabels(QStringList() << tr("Serial") << tr("Model") << tr("Android")
                                                   << tr("IP") << tr("Battery") << tr("State"));
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setStretchLastSection(true);
    table->setAlternatingRowColors(true);
    auto fill = [this, table]() {
        table->setRowCount(0);
        for (int i = 0; i < m_deviceList->count(); ++i) {
            const QString serial = m_deviceList->item(i)->data(Qt::UserRole).toString();
            const DeviceInfo info = m_info.value(serial);
            const int row = table->rowCount();
            table->insertRow(row);
            table->setItem(row, 0, new QTableWidgetItem(serial));
            table->setItem(row, 1, new QTableWidgetItem(info.model));
            table->setItem(row, 2, new QTableWidgetItem(info.android));
            table->setItem(row, 3, new QTableWidgetItem(info.ip));
            table->setItem(row, 4, new QTableWidgetItem(info.battery));
            table->setItem(row, 5, new QTableWidgetItem(info.state));
        }
    };
    fill();
    lay->addWidget(table, 1);
    auto writeInfoCsv = [this](const QString &path) {
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return;
        }
        QTextStream ts(&f);
        ts.setCodec("UTF-8");
        ts.setGenerateByteOrderMark(true);
        ts << "Serial,Model,Android,IP,Battery,State\n";
        for (int i = 0; i < m_deviceList->count(); ++i) {
            const QString serial = m_deviceList->item(i)->data(Qt::UserRole).toString();
            const DeviceInfo info = m_info.value(serial);
            ts << csvEscape(serial) << ',' << csvEscape(info.model) << ',' << csvEscape(info.android) << ','
               << csvEscape(info.ip) << ',' << csvEscape(info.battery) << ',' << csvEscape(info.state) << '\n';
        }
        f.close();
    };
    QHBoxLayout *btns = new QHBoxLayout();
    QPushButton *refreshBtn = new QPushButton(tr("Refresh"), &dlg);
    QPushButton *exportBtn = new QPushButton(tr("Export CSV"), &dlg);
    QPushButton *closeBtn = new QPushButton(tr("Close"), &dlg);
    btns->addStretch();
    btns->addWidget(refreshBtn);
    btns->addWidget(exportBtn);
    btns->addWidget(closeBtn);
    lay->addLayout(btns);
    connect(refreshBtn, &QPushButton::clicked, &dlg, [this, fill, &dlg]() {
        collectDeviceInfo();
        QTimer::singleShot(1500, &dlg, fill);
    });
    connect(exportBtn, &QPushButton::clicked, &dlg, [this, &dlg, &writeInfoCsv]() {
        const QString path = QFileDialog::getSaveFileName(&dlg, tr("Export Device Info CSV"), "device_info.csv", tr("CSV (*.csv)"));
        if (path.isEmpty()) {
            return;
        }
        writeInfoCsv(path);
    });
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    dlg.exec();
}

void BatchToolDialog::saveUiState()
{
    if (m_restoringUi) {
        // applying the restored parallel/splitter emits change signals; writing
        // back here would clobber the not-yet-restored fields with defaults
        return;
    }
    Config &c = Config::getInstance();
    c.setBatchUiValue("Size", size());
    QVariantList sizes;
    for (int s : m_splitter->sizes()) {
        sizes << s;
    }
    c.setBatchUiValue("Split", sizes);
    c.setBatchUiValue("Parallel", m_parallelSpin->value());
    c.setBatchUiValue("RemoteDir", m_remotePathEdit->text());
    c.setBatchUiValue("SetNs", m_setNsCombo->currentText());
    c.setBatchUiValue("SetKey", currentSettingKey());
    c.setBatchUiValue("SetValue", m_setValueEdit->text());
}

void BatchToolDialog::restoreUiState()
{
    m_restoringUi = true;
    Config &c = Config::getInstance();
    // snapshot everything first: widgets emit change signals while being filled
    const QSize sz = c.getBatchUiValue("Size").toSize();
    const QVariantList sizes = c.getBatchUiValue("Split").toList();
    const int parallel = c.getBatchUiValue("Parallel", 4).toInt();
    const QStringList hist = c.getBatchUiValue("PkgHistory").toStringList();
    const QString remote = c.getBatchUiValue("RemoteDir").toString();
    const QString ns = c.getBatchUiValue("SetNs").toString();
    const QString key = c.getBatchUiValue("SetKey").toString();
    const QString val = c.getBatchUiValue("SetValue").toString();
    if (sz.isValid() && sz.width() >= 700 && sz.height() >= 500) {
        // migrate pre-layout-rework sizes: the option panel needs more room now
        const int availH2 = QGuiApplication::primaryScreen()->availableGeometry().height();
        resize(qMax(sz.width(), 820), qBound(700, qMax(sz.height(), 1000), availH2 - 20));
    }
    if (sizes.size() == 2) {
        // never restore a top pane so short that the primary action buttons fold away
        QScrollArea *sa = qobject_cast<QScrollArea *>(m_splitter->widget(0));
        const int need = (sa && sa->widget()) ? sa->widget()->sizeHint().height() : 640;
        const int top = qMax(sizes.at(0).toInt(), need);
        m_splitter->setSizes(QList<int>() << top << sizes.at(1).toInt());
    }
    m_parallelSpin->setValue(qBound(1, parallel, 16));
    for (const QString &h : hist) {
        if (!h.isEmpty() && m_pkgCombo->findText(h) < 0) {
            m_pkgCombo->addItem(h);
        }
    }
    if (!remote.isEmpty()) {
        m_remotePathEdit->setText(remote);
    }
    if (!ns.isEmpty()) {
        m_setNsCombo->setCurrentText(ns);
    }
    if (!key.isEmpty()) {
        const int ki = m_setKeyCombo->findData(key);
        if (ki >= 0) {
            m_setKeyCombo->setCurrentIndex(ki);
        } else {
            m_setKeyCombo->setEditText(key);
        }
    }
    if (!val.isEmpty()) {
        m_setValueEdit->setText(val);
    }
    m_restoringUi = false;
}