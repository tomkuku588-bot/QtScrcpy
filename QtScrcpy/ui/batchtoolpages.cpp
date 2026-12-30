#include "batchtooldialog.h"
#include "apklibrary.h"
#include "apkpicker.h"
#include "config.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QTableWidget>
#include <QTextDocument>
#include <QVBoxLayout>

using namespace batch;
namespace
{
    // Keep Qt's checkbox, selection and keyboard handling. Give device identity
    // and connection details separate lines so long serial numbers can elide.
    class DeviceDelegate final : public QStyledItemDelegate
    {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;
        QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const override
        {
            return QSize(0, 2 * option.fontMetrics.height() + 22);
        }
        void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
        {
            QStyleOptionViewItem opt(option);
            initStyleOption(&opt, index);
            const auto lines = index.data(Qt::DisplayRole).toString();
            const auto title = lines.section('\n', 0, 0);
            const auto detail = lines.section('\n', 1);
            auto style = opt.widget->style();
            const bool checked = opt.checkState == Qt::Checked;
            const bool enabled = opt.state & QStyle::State_Enabled;
            if (checked)
                opt.state |= QStyle::State_Selected;
            auto area = opt.rect.adjusted(0, 0, -8, 0);
            area.setLeft(style->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &opt, opt.widget).right() + 9);
            opt.text.clear();
            style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);
            painter->save();
            painter->setClipRect(area);
            const bool selected = opt.state & QStyle::State_Selected;
            const auto fg = opt.palette.color(enabled ? QPalette::Active : QPalette::Disabled, selected ? QPalette::HighlightedText : QPalette::Text);
            QFont titleFont = opt.font;
            titleFont.setBold(checked);
            painter->setFont(titleFont);
            painter->setPen(fg);
            auto top = area;
            top.setBottom(area.center().y() - 1);
            painter->drawText(top, Qt::AlignLeft | Qt::AlignBottom, QFontMetrics(titleFont).elidedText(title, Qt::ElideRight, area.width()));
            auto bottom = area;
            bottom.setTop(area.center().y() + 3);
            painter->setFont(opt.font);
            auto secondary = fg;
            if (enabled)
                secondary.setAlpha(200);
            painter->setPen(secondary);
            painter->drawText(bottom, Qt::AlignLeft | Qt::AlignTop, opt.fontMetrics.elidedText(detail, Qt::ElideMiddle, area.width()));
            painter->restore();
        }
    };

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
        { "auto_time", "global", "1", "Automatic time", "1 = on, 0 = off" },
        { "auto_time_zone", "global", "1", "Automatic time zone", "1 = on, 0 = off" },
        { "accelerometer_rotation", "system", "1", "Auto-rotate screen", "1 = on, 0 = off" },
        { "screen_brightness_mode", "system", "1", "Automatic brightness", "1 = on, 0 = off" },
        { "screen_off_timeout", "system", "60000", "Screen timeout", "Screen off timeout (ms)" },
        { "screen_brightness", "system", "128", "Brightness", "Screen brightness (0-255)" },
        { "window_animation_scale", "global", "1.0", "Window anim", "Window animation scale" },
        { "transition_animation_scale", "global", "1.0", "Transition anim", "Transition animation scale" },
        { "animator_duration_scale", "global", "1.0", "Animator anim", "Animator duration scale" },
        { "stay_on_while_plugged_in", "global", "3", "Stay awake", "Stay awake while plugged (bitmask)" },
        { "http_proxy", "global", "127.0.0.1:8888", "HTTP proxy", "HTTP proxy (host:port)" },
    };
    const int kSettingsPresetCount = int(sizeof(kSettingsPresets) / sizeof(kSettingsPresets[0]));

    class PageStack : public QStackedWidget
    {
    public:
        // QStackedLayout computes wrapped heights across hidden pages too.
        // Only the active page should decide whether the outer area needs scrolling.
        bool hasHeightForWidth() const override
        {
            return false;
        }
        QSize minimumSizeHint() const override
        {
            return currentWidget() ? currentWidget()->minimumSizeHint() : QSize();
        }
        QSize sizeHint() const override
        {
            return currentWidget() ? currentWidget()->sizeHint() : QSize();
        }
    };
} // namespace

QWidget *BatchToolDialog::buildDevices()
{
    auto pane = new QFrame;
    pane->setObjectName("deviceSidebar");
    pane->setMinimumWidth(286);
    pane->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
    auto layout = new QVBoxLayout(pane);
    layout->setSpacing(10);
    layout->setContentsMargins(12, 12, 12, 12);
    auto title = new QHBoxLayout;
    auto heading = new QLabel(tr("Device list"));
    heading->setObjectName("deviceTitle");
    title->addWidget(heading, 1);
    m_deviceCount = new QLabel;
    m_deviceCount->setObjectName("selection");
    m_refresh = new QPushButton(tr("Refresh"));
    m_refresh->setIcon(QIcon(":/image/center/refresh.svg"));
    title->addWidget(m_refresh);
    layout->addLayout(title);
    auto groupRow = m_groupRow = new QHBoxLayout;
    m_groupFilter = new QComboBox;
    m_groupFilter->setObjectName("deviceGroup");
    m_groupFilter->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_groupFilter->setMinimumContentsLength(6);
    fillGroupFilter(m_groupFilter);
    auto manage = new QPushButton(tr("Manage"));
    manage->setObjectName("manageDevices");
    groupRow->addWidget(m_groupFilter, 1);

    connect(manage, &QPushButton::clicked, this, &BatchToolDialog::showDeviceManager);
    connect(m_groupFilter, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &BatchToolDialog::filterDevices);
    m_search = new QLineEdit;
    m_search->setPlaceholderText(tr("Alias, tag, model, serial or IP"));
    m_search->setClearButtonEnabled(true);
    auto searchRow = m_searchRow = new QHBoxLayout;
    m_connectionFilter = new QComboBox;
    m_connectionFilter->setObjectName("deviceConnection");
    m_connectionFilter->addItem(tr("All links"), QString());
    for (const auto &kind : { "USB", "Wi-Fi", "EMU" })
        m_connectionFilter->addItem(kind, kind);
    m_search->setObjectName("deviceSearch");
    m_search->setAccessibleName(tr("Search devices"));
    m_groupFilter->setAccessibleName(tr("Group"));
    m_connectionFilter->setAccessibleName(tr("Link"));
    groupRow->addWidget(m_connectionFilter);
    searchRow->addWidget(m_search, 1);
    layout->addLayout(searchRow);
    layout->addLayout(groupRow);
    auto selection = new QHBoxLayout;
    m_selectAll = new QPushButton(tr("Select All"));
    m_selectAll->setObjectName("checkVisible");
    auto clear = new QPushButton(tr("Clear Selection"));
    clear->setObjectName("clearDevices");
    selection->addWidget(m_deviceCount, 1);
    selection->addWidget(m_selectAll);
    selection->addWidget(clear);
    layout->addLayout(selection);
    connect(m_connectionFilter, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &BatchToolDialog::filterDevices);
    m_deviceList = new QListWidget;
    m_deviceList->setObjectName("devices");
    m_deviceList->setTextElideMode(Qt::ElideMiddle);
    m_deviceList->setAcceptDrops(false);
    m_deviceList->setItemDelegate(new DeviceDelegate(m_deviceList));
    m_deviceList->setAccessibleName(tr("Device list"));
    m_deviceList->setUniformItemSizes(true);
    m_deviceList->setSelectionMode(QAbstractItemView::NoSelection);
    m_deviceList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_deviceList->setSpacing(1);
    layout->addWidget(m_deviceList, 1);
    auto buttons = new QHBoxLayout;
    auto info = new QPushButton(tr("Device Info"));
    info->setToolTip(tr("Device Info / Export"));
    info->setObjectName("showDeviceInfo");
    buttons->addWidget(manage);
    buttons->addWidget(info);
    layout->addLayout(buttons);
    connect(m_selectAll, &QPushButton::clicked, this, &BatchToolDialog::onSelectAllDevices);
    connect(clear, &QPushButton::clicked, this, &BatchToolDialog::onClearDeviceSelection);
    connect(info, &QPushButton::clicked, this, &BatchToolDialog::showDeviceInfo);
    connect(m_refresh, &QPushButton::clicked, this, &BatchToolDialog::onRefreshDevices);
    connect(m_search, &QLineEdit::textChanged, this, &BatchToolDialog::filterDevices);
    connect(m_deviceList, &QListWidget::itemChanged, this, &BatchToolDialog::updateActionButtons);
    connect(m_deviceList, &QListWidget::itemDoubleClicked, this, [](QListWidgetItem *item) {
        if (item->flags() & Qt::ItemIsEnabled)
            item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    });
    auto select = new QShortcut(QKeySequence::SelectAll, m_deviceList);
    select->setContext(Qt::WidgetShortcut);
    connect(select, &QShortcut::activated, this, &BatchToolDialog::onSelectAllDevices);
    auto enter = new QShortcut(QKeySequence(Qt::Key_Return), m_deviceList);
    enter->setContext(Qt::WidgetShortcut);
    connect(enter, &QShortcut::activated, this, [this]() {
        auto item = m_deviceList->currentItem();
        if (item && item->flags() & Qt::ItemIsEnabled)
            item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    });
    return pane;
}

QWidget *BatchToolDialog::buildPages()
{
    auto pane = new QWidget;
    auto layout = new QVBoxLayout(pane);
    layout->setSpacing(10);
    layout->setContentsMargins(0, 0, 0, 0);
    m_tabs = new QTabBar;
    m_tabs->setObjectName("sections");
    m_tabs->setElideMode(Qt::ElideRight);
    m_tabs->setDrawBase(false);
    m_tabs->setExpanding(false);
    m_tabs->setAccessibleName(tr("Device Center"));
    m_tabs->addTab(QIcon(":/image/center/overview.svg"), tr("Overview"));
    m_tabs->addTab(QIcon(":/image/center/apps.svg"), tr("App management"));
    m_tabs->addTab(QIcon(":/image/center/folder.svg"), tr("File manager"));
    m_tabs->addTab(QIcon(":/image/center/checks.svg"), tr("Device checks"));
    m_tabs->addTab(QIcon(":/image/center/settings.svg"), tr("System settings"));

    m_fileNavigation = new QWidget;
    auto fileHeader = new QHBoxLayout(m_fileNavigation);
    fileHeader->setContentsMargins(0, 0, 0, 0);
    m_fileTabs = new QTabBar;
    m_fileTabs->setDrawBase(false);
    m_fileTabs->setObjectName("filePages");
    m_fileTabs->setExpanding(false);
    m_fileTabs->addTab(tr("Browse files"));
    m_fileTabs->addTab(tr("Quick push"));
    fileHeader->addWidget(m_fileTabs, 1);
    m_fileActions = new QWidget;
    fileHeader->addWidget(m_fileActions);
    layout->addWidget(m_fileNavigation);

    m_appNavigation = new QWidget;
    auto appHeader = new QHBoxLayout(m_appNavigation);
    appHeader->setContentsMargins(0, 0, 0, 0);
    m_appTabs = new QTabBar;
    m_appTabs->setObjectName("appPages");
    m_appTabs->setDrawBase(false);
    m_appTabs->setExpanding(false);
    m_appTabs->setElideMode(Qt::ElideRight);
    m_appTabs->addTab(tr("Installed apps"));
    m_appTabs->setTabData(0, Catalog);
    m_appTabs->addTab(tr("APK installation"));
    m_appTabs->setTabData(1, Install);
    m_appTabs->addTab(tr("By package name"));
    m_appTabs->setTabData(2, Packages);
    appHeader->addWidget(m_appTabs, 1);
    m_compareApps = new QPushButton(tr("Compare devices"));
    m_compareApps->setObjectName("compareApps");
    m_compareApps->setToolTip(tr("Select at least two devices to compare installed apps"));
    appHeader->addWidget(m_compareApps);
    connect(m_compareApps, &QPushButton::clicked, this, &BatchToolDialog::compareApps);
    layout->addWidget(m_appNavigation);

    m_scroll = new QScrollArea;
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    auto content = new QWidget;
    auto body = new QVBoxLayout(content);
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(10);

    m_filePane = new QWidget;
    auto fileLayout = new QVBoxLayout(m_filePane);
    fileLayout->setContentsMargins(0, 0, 0, 0);
    auto fileButtons = new QHBoxLayout;
    auto add = new QPushButton(tr("Add Files..."));
    m_addFolder = new QPushButton(tr("Add Folder..."));
    m_apkToggle = new QPushButton(tr("Common APKs"));
    m_apkToggle->setObjectName("toggleApkPicker");
    m_apkToggle->setCheckable(true);
    m_apkToggle->setChecked(Config::getInstance().getBatchUiValue("ShowApkPicker", true).toBool());
    m_recentApks = new QPushButton(tr("Quick add"));
    m_recentApks->setObjectName("recentApks");
    m_recentApks->setToolTip(tr("Add a whole group, folder or recent APK to the list"));
    auto *history = new QMenu(m_recentApks);
    history->setToolTipsVisible(true);
    m_recentApks->setMenu(history);
    connect(history, &QMenu::aboutToShow, this, &BatchToolDialog::populateApkHistory);
    auto remove = new QPushButton(tr("Remove"));
    auto clear = new QPushButton(tr("Clear"));
    for (auto btn : { add, m_addFolder, m_apkToggle, m_recentApks, remove, clear })
        fileButtons->addWidget(btn);
    fileButtons->addStretch();
    fileLayout->addLayout(fileButtons);
    m_apkPicker = new ApkPicker;
    fileLayout->addWidget(m_apkPicker);
    connect(m_apkToggle, &QPushButton::toggled, this, [this](bool checked) {
        Config::getInstance().setBatchUiValue("ShowApkPicker", checked);
        m_apkPicker->setVisible(checked);
        if (checked)
            m_apkPicker->showSource();
    });
    connect(m_apkPicker, &ApkPicker::addRequested, this, [this](const QStringList &paths) {
        if (!isBusy()) {
            addLocalPaths(paths);
            m_fileList->scrollToBottom();
        }
    });
    connect(m_apkPicker, &ApkPicker::notice, this, [this](const QString &message) { m_summary->setText(message); });
    connect(m_apkPicker, &ApkPicker::refreshRequested, this, &BatchToolDialog::refreshQueuedApks);
    m_fileList = new QListWidget;
    m_fileList->setObjectName("files");
    m_fileList->setMinimumHeight(55);
    m_fileList->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    m_fileList->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_fileList->setAcceptDrops(false);
    m_fileList->setTextElideMode(Qt::ElideMiddle);
    m_fileList->setAlternatingRowColors(true);
    m_fileList->setSpacing(2);
    fileLayout->addWidget(m_fileList, 1);
    m_fileCount = new QLabel;
    m_fileCount->setObjectName("fileHint");
    m_fileCount->setWordWrap(true);
    m_fileCount->setTextFormat(Qt::PlainText);
    auto fileHint = new QHBoxLayout;
    fileHint->addWidget(m_fileCount, 1);
    m_clearPackageFilter = new QPushButton(tr("Clear package filter"));
    m_clearPackageFilter->setObjectName("clearPackageFilter");
    m_clearPackageFilter->hide();
    fileHint->addWidget(m_clearPackageFilter);
    m_favoriteApks = new QPushButton(tr("Favorite selected"));
    m_favoriteApks->setObjectName("favoriteApks");
    m_favoriteApks->setToolTip(tr("Select one or more APKs in the file list to favorite them"));
    m_saveApkGroup = new QPushButton(tr("Save as group"));
    m_saveApkGroup->setObjectName("saveApkGroup");
    fileHint->addWidget(m_favoriteApks);
    fileHint->addWidget(m_saveApkGroup);
    connect(m_fileList, &QListWidget::itemSelectionChanged, this, [this]() {
        m_favoriteApks->setEnabled(!selectedApks().isEmpty());
    });
    connect(m_favoriteApks, &QPushButton::clicked, this, [this]() {
        m_apkToggle->setChecked(true);
        m_apkPicker->addFavorites(selectedApks());
    });
    connect(m_saveApkGroup, &QPushButton::clicked, this, [this]() {
        m_apkToggle->setChecked(true);
        m_apkPicker->saveGroup(files(true));
    });
    fileLayout->addLayout(fileHint);
    connect(m_clearPackageFilter, &QPushButton::clicked, this, [this]() {
        m_installPackage.clear();
        updateActionButtons();
    });
    body->addWidget(m_filePane, 1);
    connect(add, &QPushButton::clicked, this, &BatchToolDialog::onAddFiles);
    connect(m_addFolder, &QPushButton::clicked, this, &BatchToolDialog::onAddFolder);
    connect(remove, &QPushButton::clicked, this, &BatchToolDialog::onRemoveFiles);
    connect(clear, &QPushButton::clicked, this, &BatchToolDialog::onClearFiles);
    auto del = new QShortcut(QKeySequence::Delete, m_fileList);
    del->setContext(Qt::WidgetShortcut);
    connect(del, &QShortcut::activated, this, &BatchToolDialog::onRemoveFiles);

    m_options = new PageStack;
    m_options->setObjectName("operations");
    m_options->setFrameShape(QFrame::NoFrame);
    auto page = [this]() {
        auto w = new QWidget;
        auto box = new QVBoxLayout(w);
        box->setContentsMargins(0, 2, 0, 2);
        m_options->addWidget(w);
        return box;
    };
    auto push = page();
    auto path = new QHBoxLayout;
    m_remotePathEdit = new QLineEdit(Config::getInstance().getPushFilePath());
    m_remotePathEdit->setObjectName("targetDirectory");
    m_remotePathEdit->setPlaceholderText("/sdcard/");
    path->addWidget(new QLabel(tr("Push target directory:")));
    path->addWidget(m_remotePathEdit, 1);
    push->addLayout(path);

    auto install = page();
    auto flags = new QHBoxLayout;
    m_installRCheck = new QCheckBox(tr("-r Replace existing"));
    m_installRCheck->setChecked(true);
    m_installGCheck = new QCheckBox(tr("-g Grant all permissions"));
    m_installDCheck = new QCheckBox(tr("-d Allow downgrade"));
    for (auto flag : { m_installRCheck, m_installGCheck, m_installDCheck })
        flags->addWidget(flag);
    install->addLayout(flags);
    auto versionRow = new QHBoxLayout;
    m_smartInstall = new QCheckBox(tr("Skip same version and verify installation"));
    m_smartInstall->setObjectName("smartInstall");
    m_smartInstall->setChecked(false);
    m_smartInstall->setEnabled(ApkInfo::supported());
    m_checkVersions = new QPushButton(tr("Check APK versions"));
    m_checkVersions->setObjectName("checkVersions");
    m_checkVersions->setToolTip(tr("Compare version codes without installing"));
    versionRow->addWidget(m_smartInstall);
    versionRow->addStretch();
    versionRow->addWidget(m_checkVersions);
    install->addLayout(versionRow);
    connect(m_checkVersions, &QPushButton::clicked, this, [this]() { startFilesOrApps(true); });

    auto pkgBlock = page();
    pkgBlock->addWidget(new QLabel(tr("Package name(s):")));
    QHBoxLayout *pkgRow = new QHBoxLayout();
    m_pkgCombo = new QComboBox(this);
    m_pkgCombo->setEditable(true);
    m_pkgCombo->setInsertPolicy(QComboBox::NoInsert); // history is managed explicitly
    m_pkgCombo->setDuplicatesEnabled(false);
    m_pkgCombo->setMaxCount(11); // room for a new entry before trimming to 10
    m_pkgCombo->lineEdit()->setPlaceholderText(tr("com.example.app (comma/space separated for multiple)"));
    m_pkgCombo->setMinimumWidth(220);
    m_pkgCombo->setToolTip(tr("Recent package inputs are remembered; pick one from the drop-down"));
    m_fgPkgBtn = new QPushButton(tr("Foreground pkg"), this);
    pkgRow->addWidget(m_pkgCombo, 1);
    pkgRow->addWidget(m_fgPkgBtn);
    pkgBlock->addLayout(pkgRow);

    m_pkgCombo->setObjectName("packages");
    m_appAction = new QComboBox;
    m_appAction->setObjectName("appAction");
    m_appAction->addItem(tr("Choose an action"));
    for (auto a : { Action::ClearCache, Action::ClearData, Action::Uninstall, Action::Launch, Action::ForceStop, Action::Enable, Action::Disable })
        m_appAction->addItem(actionName(a), int(a));
    auto ops = new QHBoxLayout;
    ops->addWidget(m_appAction);
    m_uninstallKCheck = new QCheckBox(tr("-k Keep data"));
    ops->addWidget(m_uninstallKCheck);
    ops->addStretch();
    pkgBlock->addLayout(ops);
    m_risk = new QLabel;
    m_risk->setObjectName("appWarning");
    m_risk->setWordWrap(true);
    pkgBlock->addWidget(m_risk);
    pkgBlock->addStretch();
    connect(m_fgPkgBtn, &QPushButton::clicked, this, &BatchToolDialog::onFetchForegroundPkg);
    connect(m_pkgCombo, &QComboBox::editTextChanged, this, &BatchToolDialog::updateActionButtons);
    connect(m_appAction, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &BatchToolDialog::changePage);

    auto setBlock = page();
    setBlock->setSpacing(5);
    QHBoxLayout *setRow = new QHBoxLayout();
    m_setNsCombo = new QComboBox(this);
    m_setNsCombo->setObjectName("settingNamespace");
    m_setNsCombo->addItems(QStringList() << "global" << "system" << "secure");
    for (int i = 0; i < m_setNsCombo->count(); ++i) {
        m_setNsCombo->setItemData(i, namespaceHint(m_setNsCombo->itemText(i)), Qt::ToolTipRole);
    }
    m_setNsCombo->setToolTip(namespaceHint(m_setNsCombo->currentText()));
    m_setNsCombo->setMinimumWidth(90);
    m_setKeyCombo = new QComboBox(this);
    m_setKeyCombo->setEditable(true);
    m_setKeyCombo->setInsertPolicy(QComboBox::NoInsert);
    m_setKeyCombo->setMinimumWidth(200);
    for (int i = 0; i < kSettingsPresetCount; ++i) {
        // display Chinese purpose + raw key; the real key lives in itemData
        const QString key = QString::fromLatin1(kSettingsPresets[i].key);
        m_setKeyCombo->addItem(QString("%1（%2）").arg(tr(kSettingsPresets[i].label)).arg(key), key);
        m_setKeyCombo->setItemData(i, tr(kSettingsPresets[i].desc), Qt::ToolTipRole);
    }
    setRow->addWidget(m_setNsCombo);
    setRow->addWidget(m_setKeyCombo, 1);
    m_lastSetting = new QPushButton(tr("Last setting"));
    m_lastSetting->setObjectName("lastSetting");
    setRow->addWidget(m_lastSetting);
    connect(m_lastSetting, &QPushButton::clicked, this, [this]() {
        auto &c = Config::getInstance();
        const QString key = c.getBatchUiValue("SetKey").toString();
        const int index = m_setKeyCombo->findData(key);
        m_setKeyCombo->setCurrentIndex(index);
        if (index < 0)
            m_setKeyCombo->setEditText(key);
        const QString ns = c.getBatchUiValue("SetNs").toString();
        if (m_setNsCombo->findText(ns) >= 0)
            m_setNsCombo->setCurrentText(ns);
        m_setValueEdit->setText(c.getBatchUiValue("SetValue").toString());
    });
    setBlock->addLayout(setRow);
    QHBoxLayout *setValueRow = new QHBoxLayout();
    m_setValueEdit = new QLineEdit(this);
    m_setValueEdit->setMinimumWidth(140);
    setValueRow->addWidget(new QLabel(tr("Value:")));
    setValueRow->addWidget(m_setValueEdit, 1);
    setBlock->addLayout(setValueRow);
    m_setDescLabel = new QLabel;
    m_setDescLabel->setObjectName("settingHelp");
    m_setDescLabel->setWordWrap(true);
    m_scroll->installEventFilter(this);

    m_setDescLabel->setTextFormat(Qt::PlainText);
    m_setValueEdit->setObjectName("settingValue");
    m_setKeyCombo->setObjectName("settingKey");
    setBlock->addWidget(m_setDescLabel);
    setBlock->addWidget(buildSettingTools(), 1);
    connect(m_setKeyCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &BatchToolDialog::applySettingsPreset);
    connect(m_setKeyCombo, QOverload<int>::of(&QComboBox::activated), this, &BatchToolDialog::applySettingsPreset);
    connect(m_setValueEdit, &QLineEdit::textEdited, this, [this](const QString &value) {
        if (currentSettingKey() == "ntp_server" && m_setNsCombo->currentText() == "global")
            m_ntpServer = value.trimmed();
    });
    connect(m_setKeyCombo, &QComboBox::editTextChanged, this, [this]() {
        refreshSettingDesc();
        updateActionButtons();
    });
    connect(m_setNsCombo, &QComboBox::currentTextChanged, this, [this]() {
        m_setNsCombo->setToolTip(namespaceHint(m_setNsCombo->currentText()));
        refreshSettingDesc();
        updateActionButtons();
    });
    connect(m_setValueEdit, &QLineEdit::textChanged, this, &BatchToolDialog::updateActionButtons);
    m_options->addWidget(buildCatalog());
    m_options->addWidget(buildAudit());
    m_options->addWidget(buildFileManager());
    m_options->addWidget(buildOverview());
    body->addWidget(m_options);
    m_scroll->setWidget(content);
    layout->addWidget(m_scroll, 1);

    m_runRow = new QWidget;
    auto run = new QHBoxLayout(m_runRow);
    run->setContentsMargins(0, 0, 0, 0);
    m_parallelSpin = new QSpinBox;
    m_parallelSpin->setRange(1, 16);
    m_parallelSpin->setValue(4);
    m_parallelControls = new QWidget;
    m_parallelControls->setObjectName("parallelControls");
    auto parallel = new QHBoxLayout(m_parallelControls);
    parallel->setContentsMargins(0, 0, 0, 0);
    parallel->addWidget(new QLabel(tr("Parallel devices:")));
    m_parallelSpin->setAccessibleName(tr("Parallel devices:"));
    parallel->addWidget(m_parallelSpin);
    m_preview = new QLabel;
    m_preview->setObjectName("planCount");
    m_preview->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_execute = new QPushButton;
    m_execute->setObjectName("execute");
    m_execute->setMinimumHeight(34);
    run->addWidget(m_preview, 1);
    run->addWidget(m_execute);
    layout->addWidget(m_runRow);
    connect(m_fileTabs, &QTabBar::currentChanged, this, [this](int index) { m_options->setCurrentIndex(index ? Transfer : Files); });
    connect(m_tabs, &QTabBar::currentChanged, this, [this](int index) {
        const int page = index == 0   ? Overview
                         : index == 2 ? Files
                         : index == 4 ? Settings
                         : index == 3 ? Audit
                                      : m_appTabs->tabData(m_appTabs->currentIndex()).toInt();
        m_options->setCurrentIndex(page);
    });
    connect(m_appTabs, &QTabBar::currentChanged, this, [this](int index) { m_options->setCurrentIndex(m_appTabs->tabData(index).toInt()); });
    connect(m_options, &QStackedWidget::currentChanged, this, &BatchToolDialog::changePage);
    connect(m_execute, &QPushButton::clicked, this, &BatchToolDialog::startCurrent);
    return pane;
}

void BatchToolDialog::changePage()
{
    const int tab = m_options->currentIndex();
    const bool appPage = tab == Catalog || tab == Install || tab == Packages;
    {
        QSignalBlocker section(m_tabs), page(m_appTabs), files(m_fileTabs);
        m_fileTabs->setCurrentIndex(tab == Transfer ? 1 : 0);
        m_tabs->setCurrentIndex(appPage ? 1 : tab == Settings ? 4 : tab == Audit ? 3 : tab == Overview ? 0 : 2);
        if (appPage) {
            for (int i = 0; i < m_appTabs->count(); ++i)
                if (m_appTabs->tabData(i).toInt() == tab)
                    m_appTabs->setCurrentIndex(i);
        }
    }
    m_appNavigation->setVisible(appPage);
    m_fileNavigation->setVisible(tab == Transfer || tab == Files);
    m_fileActions->setVisible(tab == Files);
    m_runRow->setVisible(tab != Overview && tab != Files && tab != Catalog);
    m_pickingDevices = false;
    placeDeviceFilters();
    compactLayout();
    if (!m_resultsPreference && m_results.rowCount())
        m_resultsToggle->setChecked(tab != Audit && tab != Files && tab != Overview && tab != Catalog);
    m_filePane->setVisible(tab == Transfer || tab == Install);
    m_addFolder->setVisible(tab == Transfer);
    for (auto *button : {m_recentApks, m_apkToggle, m_favoriteApks, m_saveApkGroup})
        button->setVisible(tab == Install);
    m_apkPicker->setVisible(tab == Install && m_apkToggle->isChecked());
    if (tab == Install) {
        syncApkPicker();
        if (m_apkToggle->isChecked())
            m_apkPicker->showSource();
    }
    m_execute->setVisible(tab != Catalog && tab != Files && tab != Overview);
    m_options->setSizePolicy(
        QSizePolicy::Expanding, tab == Catalog || tab == Audit || tab == Files || tab == Overview ? QSizePolicy::Expanding : QSizePolicy::Preferred);
    m_options->updateGeometry();
    m_scroll->verticalScrollBar()->setValue(0);
    m_uninstallKCheck->setVisible(tab == Packages && currentAction() == Action::Uninstall);
    if (tab == Packages) {
        QString hint;
        if (m_appAction->currentIndex() > 0) {
            if (currentAction() == Action::ClearCache)
                hint = tr("Only clear cache on supported devices.");
            if (currentAction() == Action::ClearData)
                hint = tr("This removes all local app data.");
            if (currentAction() == Action::Uninstall)
                hint = tr("The selected app will be uninstalled.");
            if (currentAction() == Action::Launch)
                hint = tr("Apps without a launcher activity cannot be opened.");
            if (currentAction() == Action::ForceStop)
                hint = tr("Force stopping may discard unsaved changes.");
            if (currentAction() == Action::Disable)
                hint = tr("Disabling system apps can interrupt essential services. Applies to the primary user.");
            if (currentAction() == Action::Enable)
                hint = tr("Enable the selected package for the primary user.");
        } else {
            hint = tr("Select devices, then choose installed apps or enter package names.");
        }
        m_risk->setText(hint);
    }
    updateActionButtons();
}

QStringList BatchToolDialog::selectedApks() const
{
    QStringList paths;
    const auto selected = m_fileList->selectedItems();
    for (const auto *item : selected) {
        const auto path = item->data(Qt::UserRole).toString();
        if (ApkLibrary::available(path))
            paths.append(path);
    }
    return paths;
}

void BatchToolDialog::syncApkPicker()
{
    if (m_options->currentIndex() != Install)
        return;
    m_apkPicker->setQueuedPaths(files(false));
    m_favoriteApks->setEnabled(!selectedApks().isEmpty());
}

void BatchToolDialog::populateApkHistory()
{
    auto *menu = m_recentApks->menu();
    menu->clear();
    m_apkPicker->addShortcuts(menu);
    const auto history = ApkLibrary::entries("history");
    if (history.isEmpty()) {
        if (menu->isEmpty())
            menu->addAction(tr("No recent installations"))->setEnabled(false);
        return;
    }
    if (!menu->isEmpty())
        menu->addSeparator();
    QStringList available;
    const auto metrics = menu->fontMetrics();
    for (const auto &path : history) {
        const QFileInfo info(path);
        const bool valid = ApkLibrary::available(path);
        const QString folder = metrics.elidedText(QDir::toNativeSeparators(info.absolutePath()), Qt::ElideLeft, 240);
        const QString name = metrics.elidedText(info.fileName(), Qt::ElideMiddle, 260);
        QString label = name + "    ·    " + folder;
        if (!valid)
            label = tr("%1 (unavailable)").arg(label);
        auto *entry = menu->addAction(label.replace("&", "&&"));
        entry->setData(path);
        entry->setToolTip(Qt::convertFromPlainText(QDir::toNativeSeparators(path)));
        entry->setEnabled(valid);
        if (!valid)
            continue;
        available.append(path);
        connect(entry, &QAction::triggered, this, [this, path]() {
            if (isBusy())
                return;
            for (int i = 0; i < m_fileList->count(); ++i) {
                auto *item = m_fileList->item(i);
                if (ApkLibrary::pathKey(item->data(Qt::UserRole).toString()) == ApkLibrary::pathKey(path)) {
                    m_fileList->setCurrentItem(item);
                    m_fileList->scrollToItem(item);
                    refreshQueuedApks();
                    return;
                }
            }
            addLocalPaths({path});
            m_fileList->scrollToBottom();
        });
    }
    menu->addSeparator();
    if (available.size() != history.size()) {
        auto *prune = menu->addAction(tr("Remove unavailable entries"));
        prune->setObjectName("pruneApkHistory");
        connect(prune, &QAction::triggered, this, [this, available]() {
            ApkLibrary::setHistory(available);
            m_apkPicker->refresh();
        });
    }
    auto *clear = menu->addAction(tr("Clear installation history"));
    clear->setObjectName("clearApkHistory");
    connect(clear, &QAction::triggered, this, [this]() {
        ApkLibrary::setHistory({});
        m_apkPicker->refresh();
    });
}

void BatchToolDialog::onAddFiles()
{
    const bool install = m_options->currentIndex() == Install;
    QStringList paths = QFileDialog::getOpenFileNames(this, tr("Select Files"), m_lastDir, install ? QString("APK (*.apk *.APK)") : tr("All Files (*)"));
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
    if (isBusy())
        return;
    qDeleteAll(m_fileList->selectedItems());
    syncApkPicker();
    updateActionButtons();
}

void BatchToolDialog::onClearFiles()
{
    m_fileList->clear();
    syncApkPicker();
    updateActionButtons();
}

void BatchToolDialog::updateFileItem(QListWidgetItem *item, const QString &path)
{
    const QFileInfo info(path);
    QString text = info.fileName() + "   ·   " + (info.isDir() ? tr("Folder") : QLocale().formattedDataSize(info.size()));
    item->setData(Qt::UserRole, path);
    if (info.isFile() && info.suffix().compare("apk", Qt::CaseInsensitive) == 0 && ApkInfo::supported()) {
        const auto apk = ApkInfo::read(path);
        item->setData(Qt::UserRole + 1, QVariant::fromValue(apk));
        text += "   ·   " + (apk.valid() ? apk.description() : tr("Cannot read APK metadata"));
    }
    item->setText(text);
    item->setToolTip(Qt::convertFromPlainText(text + "\n" + QDir::toNativeSeparators(path)));
}

void BatchToolDialog::refreshQueuedApks()
{
    if (isBusy())
        return;
    for (int i = 0; i < m_fileList->count(); ++i) {
        auto *item = m_fileList->item(i);
        const auto path = item->data(Qt::UserRole).toString();
        if (ApkLibrary::available(path) && !item->data(Qt::UserRole + 1).value<ApkInfo>().unchanged(path))
            updateFileItem(item, path);
    }
    syncApkPicker();
    updateActionButtons();
}

void BatchToolDialog::addLocalPaths(const QStringList &paths)
{
    int skipped = 0;
    QSet<QString> existing;
    for (int i = 0; i < m_fileList->count(); ++i) {
        existing.insert(ApkLibrary::pathKey(m_fileList->item(i)->data(Qt::UserRole).toString()));
    }
    for (const QString &path : paths) {
        QFileInfo info(path);
        const QString absPath = QDir::cleanPath(info.absoluteFilePath());
        const auto key = ApkLibrary::pathKey(absPath);
        if (!info.exists() || !info.isReadable() || existing.contains(key)) {
            ++skipped;
            continue;
        }
        existing.insert(key);
        updateFileItem(new QListWidgetItem(m_fileList), absPath);
        m_lastDir = info.absolutePath();
    }
    Config::getInstance().setBatchLastDir(m_lastDir);
    syncApkPicker();
    updateActionButtons();
    if (skipped)
        m_summary->setText(tr("Skipped %1 duplicate or unreadable path(s)").arg(skipped));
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
    m_pkgCombo->setCurrentIndex(0);
    QStringList hist;
    for (int i = 0; i < m_pkgCombo->count(); ++i) {
        hist << m_pkgCombo->itemText(i);
    }
    Config::getInstance().setBatchUiValue("PkgHistory", hist);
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

void BatchToolDialog::defaultToNtp()
{
    auto &c = Config::getInstance();
    const QString key = c.getBatchUiValue("SetKey").toString();
    const bool oldNtp = key == "ntp_server" && c.getBatchUiValue("SetNs", "global").toString() == "global";
    const QString previous = oldNtp ? c.getBatchUiValue("SetValue").toString() : QString();
    m_ntpServer = c.getBatchUiValue("NtpServer", previous).toString().trimmed();
    m_lastSetting->setVisible(!key.isEmpty() && !oldNtp);
    m_lastSetting->setToolTip(Qt::convertFromPlainText(key));
    const int index = m_setKeyCombo->findData(QStringLiteral("ntp_server"));
    const QSignalBlocker block(m_setKeyCombo);
    m_setKeyCombo->setCurrentIndex(index);
    m_setKeyCombo->setEditText(m_setKeyCombo->itemText(index));
    applySettingsPreset(index);
}

void BatchToolDialog::applySettingsPreset(int index)
{
    if (index < 0 || index >= kSettingsPresetCount)
        return;
    const auto &preset = kSettingsPresets[index];
    m_setNsCombo->setCurrentText(QString::fromLatin1(preset.ns));
    const bool ntp = QLatin1String(preset.key) == QLatin1String("ntp_server");
    m_setValueEdit->setText(ntp && !m_ntpServer.isEmpty() ? m_ntpServer : QString::fromLatin1(preset.value));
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
    m_setDescLabel->setText(desc);
    m_setKeyCombo->setToolTip(desc);
    m_setDescLabel->setToolTip(namespaceHint(m_setNsCombo->currentText()));
}

bool BatchToolDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_overview && event->type() == QEvent::Resize)
        updateOverviewColumns();
    if (watched == m_scroll && event->type() == QEvent::Resize)
        m_setDescLabel->setVisible(m_scroll->height() >= 225);
    return QDialog::eventFilter(watched, event);
}
