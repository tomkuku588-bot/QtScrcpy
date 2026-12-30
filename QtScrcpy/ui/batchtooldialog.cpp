#include "batchtooldialog.h"
#include "apklibrary.h"
#include "apkpicker.h"
#include "config.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabBar>
#include <QTextDocument>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

using namespace batch;

BatchToolDialog::BatchToolDialog(QWidget *parent) : QDialog(parent), m_devices(this), m_audit(this), m_scheduler(this), m_results(this), m_filter(&m_results)
{
    initUi();
    setAcceptDrops(true);
    m_lastDir = Config::getInstance().getBatchLastDir();
    if (!QFileInfo(m_lastDir).isDir())
        m_lastDir.clear();
    connect(&m_devices, &DeviceInfoProvider::refreshed, this, [this](bool ok, const QString &error) {
        m_refresh->setEnabled(true);
        if (!ok) {
            m_summary->setText(tr("Failed to list devices: %1").arg(error.left(100)));
            m_summary->setToolTip(Qt::convertFromPlainText(error));
            cancelPending();
            return;
        }
        populateDevices();
        if (m_preparing) {
            QSet<QString> planned;
            QSet<QString> kinds;
            for (const auto &task : m_plan) {
                if (m_devices.info(task.serial).online() && !planned.contains(task.serial)) {
                    planned.insert(task.serial);
                    kinds.insert(DeviceInfo::connection(task.serial));
                }
            }
            m_checkConnections = kinds.contains("Wi-Fi") && kinds.contains("USB");
            if (m_checkConnections)
                m_devices.collect(planned.values());
            else
                dispatchPrepared();
        } else
            m_devices.collect();
    });
    m_deviceUpdate.setSingleShot(true);
    m_deviceUpdate.setInterval(50);
    connect(&m_deviceUpdate, &QTimer::timeout, this, [this]() {
        updateDevices();
        if (!isBusy())
            updateActionButtons();
        if (isBusy() && m_options->currentIndex() == Settings)
            updateSettingView();
        if (!m_search->text().trimmed().isEmpty() && !isBusy())
            filterDevices();
    });
    connect(&m_devices, &DeviceInfoProvider::infoUpdated, this, [this]() {
        if (m_checkConnections && !m_devices.pending()) {
            m_checkConnections = false;
            dispatchPrepared();
        }
        if (!m_deviceUpdate.isActive())
            m_deviceUpdate.start();
    });
    connect(&m_scheduler, &Scheduler::dispatched, &m_results, &ResultModel::dispatch);
    connect(&m_scheduler, &Scheduler::settingObserved, this, &BatchToolDialog::recordSetting);
    connect(&Config::getInstance(), &Config::nickNameChanged, this, [this]() {
        updateDevices();
        filterDevices();
    });
    connect(&m_scheduler, &Scheduler::settled, &m_results, &ResultModel::settle);
    connect(&m_scheduler, &Scheduler::transferred, &m_results, &ResultModel::transferProgress);
    connect(&m_scheduler, &Scheduler::transferred, this, [this](quint64 id, qint64 bytes, qint64 total, int done, int count) {
        if (m_scheduler.canceling() || m_scheduler.total() != 1)
            return;
        const int row = m_results.rowFor(id);
        if (row < 0)
            return;
        m_progress->setRange(0, 100);
        m_progress->setFormat("%p%");
        m_progress->setValue(total ? int(100.0 * bytes / total) : (done == count ? 100 : 0));
        m_summary->setText(m_results.record(row).detail);
    });
    connect(&m_scheduler, &Scheduler::progress, this, &BatchToolDialog::updateProgress);
    connect(&m_scheduler, &Scheduler::finished, this, &BatchToolDialog::finished);
    m_autoRefresh.setInterval(15000);
    connect(&m_autoRefresh, &QTimer::timeout, this, [this]() {
        if (isVisible() && !isBusy() && !m_devices.refreshing() && !m_devices.pending() && !QApplication::activeModalWidget()) {
            m_refresh->setEnabled(false);
            m_devices.refresh(DeviceInfoProvider::Background);
        }
    });
    restoreUiState();
    changePage();
    updateRetryButton();
}

void BatchToolDialog::initUi()
{
    setWindowFlags(Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint | Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint);
    setWindowTitle(tr("Device Center"));
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 12, 16, 12);
    layout->setSpacing(12);
    auto header = new QFrame;
    header->setObjectName("centerHeader");
    auto navigation = new QHBoxLayout(header);
    navigation->setContentsMargins(0, 0, 8, 0);
    navigation->setSpacing(8);
    layout->addWidget(header);
    m_toggle = new QPushButton;
    m_toggle->setObjectName("deviceToggle");
    m_toggle->setIcon(QIcon(":/image/center/sidebar.svg"));
    m_toggle->setToolTip(tr("Show or hide devices (Ctrl+B)"));
    m_toggle->setCheckable(true);
    m_toggle->hide();

    m_splitter = new QSplitter(Qt::Vertical);
    m_top = new QSplitter;
    m_devicePane = buildDevices();
    m_top->addWidget(m_devicePane);
    m_top->addWidget(buildPages());
    m_top->setChildrenCollapsible(false);
    m_top->setStretchFactor(1, 1);
    m_top->setObjectName("centerColumns");
    m_splitter->setObjectName("centerRows");
    m_top->setHandleWidth(14);
    m_splitter->setHandleWidth(10);
    m_splitter->addWidget(m_top);
    auto results = buildResults();
    m_splitter->addWidget(results);
    m_splitter->setChildrenCollapsible(false);
    navigation->addWidget(m_tabs, 1);
    navigation->addWidget(m_toggle);
    layout->addWidget(m_splitter, 1);
    auto footer = new QFrame;
    footer->setObjectName("centerFooter");
    auto foot = new QHBoxLayout(footer);
    foot->setContentsMargins(10, 7, 10, 7);
    foot->setSpacing(12);
    m_progress = new QProgressBar;
    m_progress->setRange(0, 1);
    m_progress->setValue(0);
    m_progress->setFormat(tr("Ready"));
    m_summary = new QLabel(tr("Select an online device"));
    m_summary->setObjectName("taskSummary");
    m_summary->setTextFormat(Qt::PlainText);
    m_summary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_summary->setWordWrap(true);
    m_cancel = new QPushButton(tr("Cancel"));
    m_cancel->setObjectName("cancelBatch");
    m_cancel->setEnabled(false);
    m_resultsToggle = new QPushButton(tr("Task results"));
    m_resultsToggle->setObjectName("toggleResults");
    m_resultsToggle->setIcon(QIcon(":/image/center/results.svg"));
    m_resultsToggle->setCheckable(true);
    m_resultsToggle->setToolTip(tr("Show or hide results (Ctrl+J)"));
    m_resultsToggle->setShortcut(QKeySequence(Qt::CTRL + Qt::Key_J));
    results->hide();
    connect(m_resultsToggle, &QPushButton::clicked, this, [this]() { m_resultsPreference = true; });
    connect(m_resultsToggle, &QPushButton::toggled, this, [this, results](bool expanded) {
        if (!expanded)
            m_expandedLayout = m_splitter->saveState();
        results->setVisible(expanded);
        if (expanded && !m_splitter->restoreState(m_expandedLayout))
            m_splitter->setSizes({ 500, 205 });
        m_splitter->setHandleWidth(10);
        compactLayout();
    });
    foot->addWidget(m_resultsToggle);
    foot->addWidget(m_progress, 2);
    foot->addWidget(m_summary, 4);
    foot->addWidget(m_parallelControls);
    foot->addWidget(m_cancel);
    layout->addWidget(footer);
    connect(m_toggle, &QPushButton::clicked, this, [this]() {
        if (singlePane())
            m_pickingDevices = !m_pickingDevices;
        else
            m_sidebarHidden = !m_sidebarHidden;
        compactLayout();
        if (m_pickingDevices)
            m_deviceList->setFocus();
    });
    connect(new QShortcut(QKeySequence(Qt::CTRL + Qt::Key_B), this), &QShortcut::activated, this, [this]() {
        if (m_toggle->isVisible())
            m_toggle->click();
    });
    connect(new QShortcut(QKeySequence(Qt::CTRL + Qt::SHIFT + Qt::Key_F), this), &QShortcut::activated, this, [this]() {
        if (isBusy())
            return;
        if (!m_devicePane->isVisible() && m_options->currentIndex() != Overview)
            m_toggle->click();
        m_search->setFocus();
        m_search->selectAll();
    });
    m_search->setToolTip(tr("Search devices") + "  Ctrl+Shift+F");
    connect(new QShortcut(QKeySequence::Find, this), &QShortcut::activated, this, [this]() {
        if (isBusy())
            return;
        auto field = m_options->currentIndex() == Catalog && !m_pickingDevices ? m_options->findChild<QLineEdit *>("catalogSearch") : m_search;
        if (field && field->isVisible()) {
            field->setFocus();
            field->selectAll();
        }
    });
    for (int i = 0; i < m_tabs->count(); ++i) {
        const QKeySequence shortcut(Qt::CTRL + Qt::Key_1 + i);
        m_tabs->setTabToolTip(i, m_tabs->tabText(i) + "  " + shortcut.toString(QKeySequence::NativeText));
        connect(new QShortcut(shortcut, this), &QShortcut::activated, this, [this, i]() {
            if (m_tabs->isEnabled())
                m_tabs->setCurrentIndex(i);
        });
    }
    connect(m_cancel, &QPushButton::clicked, this, &BatchToolDialog::cancelPending);
    connect(new QShortcut(QKeySequence(Qt::CTRL + Qt::Key_Return), this), &QShortcut::activated, this, [this]() {
        if (m_execute->isVisible())
            m_execute->click();
    });
    connect(new QShortcut(QKeySequence(Qt::CTRL + Qt::Key_R), this), &QShortcut::activated, m_retryBtn, &QPushButton::click);
    for (auto b : findChildren<QPushButton *>())
        b->setAutoDefault(false);
}

bool BatchToolDialog::singlePane() const
{
    return width() < 1020 || (height() < 620 && m_resultsToggle->isChecked());
}

void BatchToolDialog::updateDeviceToggle()
{
    const bool open = singlePane() ? m_pickingDevices : !m_sidebarHidden;
    m_toggle->setChecked(open);
    auto label = !open ? tr("Select devices") : singlePane() ? tr("Back to workspace") : tr("Hide sidebar");
    if (!open || singlePane())
        label += "  " + QString::number(m_selectedCount) + "/" + QString::number(m_deviceList->count());
    if (m_hiddenCount)
        label += tr(" (%1 hidden)").arg(m_hiddenCount);
    m_toggle->setText(label);
    m_toggle->setAccessibleName(label);
}

void BatchToolDialog::compactLayout()
{
    const bool compact = singlePane();
    const bool overview = m_options->currentIndex() == Overview;
    if (!compact || overview)
        m_pickingDevices = false;
    const int gutter = width() < 900 ? 8 : width() < 1200 ? 12 : 16;
    const int gap = height() < 650 ? 6 : 12;
    m_apkPicker->setCompact(height() < 600);
    layout()->setContentsMargins(gutter, gap, gutter, gap);
    layout()->setSpacing(gap);
    m_toggle->setVisible(!overview);
    updateDeviceToggle();
    m_devicePane->setMaximumWidth(compact ? QWIDGETSIZE_MAX : qBound(324, width() - 706, 480));
    m_devicePane->setVisible(!overview && (compact ? m_pickingDevices : !m_sidebarHidden));
    m_top->widget(1)->setVisible(!m_pickingDevices);
    m_splitter->widget(1)->setVisible(m_resultsToggle->isChecked() && !m_pickingDevices);
    m_resultsToggle->setEnabled(!m_pickingDevices);
    m_tabs->setIconSize(width() < 800 ? QSize(16, 16) : QSize(18, 18));
    if (overview)
        updateOverviewColumns();
}

void BatchToolDialog::resizeEvent(QResizeEvent *event)
{
    QDialog::resizeEvent(event);
    compactLayout();
}

void BatchToolDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    compactLayout();
    m_autoRefresh.start();
    if (m_options->currentIndex() == Files)
        syncFileManager({});
    requestRefresh();
}

void BatchToolDialog::reject()
{
    close();
}

void BatchToolDialog::closeEvent(QCloseEvent *event)
{
    if (isBusy()) {
        event->ignore();
        if (m_closePending)
            return;
        QDialog prompt(this);
        prompt.setWindowTitle(tr("Device Center"));
        auto layout = new QVBoxLayout(&prompt);
        layout->addWidget(new QLabel(tr("Closing will cancel the running tasks.")));
        auto buttons = new QDialogButtonBox(QDialogButtonBox::Yes | QDialogButtonBox::No);
        buttons->button(QDialogButtonBox::Yes)->setText(tr("Cancel tasks and close"));
        buttons->button(QDialogButtonBox::No)->setText(tr("Keep running"));
        buttons->button(QDialogButtonBox::No)->setDefault(true);
        buttons->button(QDialogButtonBox::No)->setFocus();
        connect(buttons, &QDialogButtonBox::accepted, &prompt, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &prompt, &QDialog::reject);
        layout->addWidget(buttons);
        if (!prompt.exec())
            return;
        if (isBusy()) {
            m_closePending = true;
            cancelPending();
            return;
        }
    }
    m_autoRefresh.stop();
    m_deviceUpdate.stop();
    m_devices.stop();
    if (m_foreground) {
        m_foreground->disconnect(this);
        m_foreground->cancel();
        m_foreground->deleteLater();
        m_foreground = nullptr;
    }
    saveUiState();
    // The main window reuses this dialog. Reset only after an accepted close.
    defaultToNtp();
    // Resetting the settings can emit edit signals and update the current page.
    // Stop catalog readers last so a hidden window never starts another query.
    syncCatalog({});
    syncFileManager({});
    m_closePending = false;
    event->accept();
}

void BatchToolDialog::dragEnterEvent(QDragEnterEvent *event)
{
    if (isBusy() || !m_filePane->isVisible() || !event->mimeData()->hasUrls()) {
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
    if (isBusy() || !m_filePane->isVisible())
        return;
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

void BatchToolDialog::requestRefresh()
{
    if (!isVisible())
        return;
    if (isBusy() || m_devices.refreshing()) {
        m_refreshPending = true;
        return;
    }
    onRefreshDevices();
}

void BatchToolDialog::onRefreshDevices()
{
    if (isBusy() || m_devices.refreshing())
        return;
    m_refreshPending = false;
    m_refresh->setEnabled(false);
    m_devices.refresh();
}

void BatchToolDialog::populateDevices()
{
    m_book.observe(m_devices);
    checkSettingConnections();
    fillGroupFilter(m_groupFilter);
    const auto selection = selectedSerials();
    const QSet<QString> checked(selection.cbegin(), selection.cend());
    const int scroll = m_deviceList->verticalScrollBar()->value();
    const QString focus = m_deviceList->currentItem() ? m_deviceList->currentItem()->data(Qt::UserRole).toString() : QString();
    QSignalBlocker guard(m_deviceList);
    m_deviceList->clear();
    for (const auto &serial : m_devices.order()) {
        const auto d = m_devices.info(serial);
        auto item = new QListWidgetItem(m_deviceList);
        item->setData(Qt::UserRole, serial);
        item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsUserCheckable | (d.online() ? Qt::ItemIsEnabled : Qt::NoItemFlags));
        item->setCheckState(d.online() && checked.contains(serial) ? Qt::Checked : Qt::Unchecked);
        if (focus == serial)
            m_deviceList->setCurrentItem(item);
    }
    updateDevices();
    filterDevices();
    m_deviceList->verticalScrollBar()->setValue(scroll);
    if (!isBusy() && !m_results.rowCount() && !m_deviceList->count())
        m_summary->setText(tr("No devices connected"));
    if (!isBusy() && m_refreshPending)
        QTimer::singleShot(0, this, &BatchToolDialog::requestRefresh);
}

void BatchToolDialog::updateDevices()
{
    QSignalBlocker guard(m_deviceList);
    for (int i = 0; i < m_deviceList->count(); ++i) {
        auto item = m_deviceList->item(i);
        const auto d = m_devices.info(item->data(Qt::UserRole).toString());
        const int pending = m_scheduler.pending(d.serial);
        QString title = d.model.isEmpty() ? d.serial : QString(d.model).replace('_', ' ');
        const auto saved = m_book.entry(d.serial);
        const auto name = DeviceBook::alias(d.serial);
        if (!name.isEmpty())
            title = name + " · " + title;
        if (!saved.group.isEmpty())
            title += " · " + saved.group;
        if (saved.favorite)
            title.prepend(QStringLiteral("★ "));
        const auto peer = m_devices.usbPeer(d.serial);
        if (!peer.isEmpty())
            title = tr("Also on USB") + " · " + title;
        if (!d.online()) {
            const QString state = d.state == "unauthorized" ? tr("Awaiting authorization") : d.state == "offline" ? tr("Offline") : d.state;
            title += " · " + state;
        }
        if (pending)
            title += " · " + tr("Pending %1").arg(pending);
        QStringList details{ DeviceInfo::connection(d.serial) };
        if (!d.model.isEmpty())
            details << d.serial;
        if (!d.android.isEmpty())
            details << "Android " + d.android;
        if (!d.battery.isEmpty())
            details << tr("Battery %1%").arg(d.battery);
        if (!details.isEmpty())
            title += "\n" + details.join(" · ");
        item->setText(title);
        auto hint = title;
        if (!peer.isEmpty())
            hint += "\n" + tr("Same device as %1. USB wins when both are selected.").arg(peer);
        if (!saved.tags.isEmpty())
            hint += "\n" + saved.tags.join("  ");
        if (!saved.lastResult.isEmpty())
            hint += "\n" + saved.operated.toLocalTime().toString("yyyy-MM-dd HH:mm") + "  " + saved.lastResult;
        item->setToolTip(Qt::convertFromPlainText(hint));
    }
}

void BatchToolDialog::filterDevices()
{
    const auto search = m_search->text().trimmed();
    const auto group = m_groupFilter->currentData().toString();
    QSignalBlocker guard(m_deviceList);
    for (int i = 0; i < m_deviceList->count(); ++i) {
        auto item = m_deviceList->item(i);
        const auto d = m_devices.info(item->data(Qt::UserRole).toString());
        const auto link = m_connectionFilter->currentData().toString();
        const bool included = m_book.matches(d.serial, group) && (link.isEmpty() || link == DeviceInfo::connection(d.serial));
        if (!included)
            item->setCheckState(Qt::Unchecked);
        const QString haystack = d.serial + " " + d.model + " " + d.ip + " " + DeviceBook::alias(d.serial) + " " + m_book.entry(d.serial).tags.join(' ');
        item->setHidden(!included || !haystack.contains(search, Qt::CaseInsensitive));
    }
    m_selectAll->setText(!search.isEmpty() || m_connectionFilter->currentIndex() ? tr("Visible") : group.isEmpty() ? tr("Select All") : tr("Select group"));
    updateActionButtons();
}

void BatchToolDialog::onSelectAllDevices()
{
    QSignalBlocker guard(m_deviceList);
    for (int i = 0; i < m_deviceList->count(); ++i) {
        QListWidgetItem *item = m_deviceList->item(i);
        if (!item->isHidden() && item->flags() & Qt::ItemIsEnabled) {
            item->setCheckState(Qt::Checked);
        }
    }
    updateActionButtons();
}

void BatchToolDialog::onClearDeviceSelection()
{
    QSignalBlocker guard(m_deviceList);
    for (int i = 0; i < m_deviceList->count(); ++i) {
        m_deviceList->item(i)->setCheckState(Qt::Unchecked);
    }
    updateActionButtons();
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
    return m_devices.preferred(serials);
}

void BatchToolDialog::onFetchForegroundPkg()
{
    const auto serials = selectedSerials();
    if (serials.isEmpty() || m_foreground || isBusy())
        return;
    const QString serial = serials.size() == 1 ? serials.first() : QInputDialog::getItem(this, tr("Foreground pkg"), tr("Read from device"), serials, 0, false);
    if (serial.isEmpty())
        return;
    const QString original = m_pkgCombo->currentText();
    auto cmd = new ToolCommand(this);
    m_foreground = cmd;
    updateActionButtons();
    connect(cmd, &ToolCommand::completed, this, [this, cmd, serial, original](ToolCommand::Outcome result) {
        m_foreground = nullptr;
        cmd->deleteLater();
        updateActionButtons();
        if (!isBusy() && m_pkgCombo->currentText() == original && selectedSerials().contains(serial)) {
            const auto pkg = DeviceInfoProvider::foregroundPackage(cmd->output());
            if (result == ToolCommand::Success && !pkg.isEmpty() && !pkg.contains("systemui")) {
                rememberPackage(pkg);
                m_pkgCombo->setEditText(pkg);
                m_summary->setText(serial + " · " + pkg);
            } else {
                m_summary->setText(tr("Cannot detect foreground package on %1 (launcher/lock screen?)").arg(serial));
            }
        }
    });
    cmd->startOnDevice(
        serial,
        m_devices.info(serial).transport,
        { "shell",
          "dumpsys activity activities | grep -E \"ResumedActivity\"; "
          "dumpsys window | grep -E \"mCurrentFocus|mFocusedApp\"; "
          "dumpsys activity top | grep ACTIVITY" },
        10000);
}

Action BatchToolDialog::currentAction() const
{
    switch (m_options->currentIndex()) {
    case Transfer:
        return Action::Push;
    case Install:
        return Action::Install;
    case Packages:
        return Action(m_appAction->currentData().toInt());
    default:
        return Action::Settings;
    }
}

QStringList BatchToolDialog::files(bool apkOnly) const
{
    QStringList paths;
    for (int i = 0; i < m_fileList->count(); ++i) {
        const auto path = m_fileList->item(i)->data(Qt::UserRole).toString();
        if (apkOnly && !m_installPackage.isEmpty() && m_fileList->item(i)->data(Qt::UserRole + 1).value<ApkInfo>().package != m_installPackage)
            continue;
        if (!apkOnly || (path.endsWith(".apk", Qt::CaseInsensitive) && QFileInfo(path).isFile()))
            paths << path;
    }
    return paths;
}

QStringList BatchToolDialog::targets() const
{
    switch (m_options->currentIndex()) {
    case Transfer:
        return files(false);
    case Install:
        return files(true);
    case Packages:
        return m_appAction->currentIndex() > 0 ? packageList() : QStringList();
    case Catalog:
    case Audit:
    case Files:
    case Overview:
        return {};
    default:
        if (currentSettingKey().isEmpty() || m_setValueEdit->text().trimmed().isEmpty())
            return {};
        return { m_setNsCombo->currentText() + "/" + currentSettingKey() };
    }
}

void BatchToolDialog::setOptions(Task &task) const
{
    if (task.action == Action::Push) {
        task.directory = m_remotePathEdit->text().trimmed();
        if (task.directory.isEmpty())
            task.directory = "/sdcard/";
        if (!task.directory.endsWith('/'))
            task.directory += '/';
    } else if (task.action == Action::Install) {
        task.flags.clear();
        if (m_installRCheck->isChecked())
            task.flags << "-r";
        if (m_installGCheck->isChecked())
            task.flags << "-g";
        if (m_installDCheck->isChecked())
            task.flags << "-d";
    } else if (task.action == Action::Settings) {
        task.settingValue = m_setValueEdit->text().trimmed();
    } else if (task.action == Action::Uninstall) {
        task.keepData = m_uninstallKCheck->isChecked();
    }
}

void BatchToolDialog::updateActionButtons()
{
    const bool idleNow = !isBusy();
    const auto chosen = selectedSerials();
    const QSet<QString> selected(chosen.cbegin(), chosen.cend());
    const int n = chosen.size();
    QSignalBlocker checking(m_deviceList);
    int hidden = 0;
    for (int i = 0; i < m_deviceList->count(); ++i) {
        auto item = m_deviceList->item(i);
        if (item->checkState() == Qt::Checked && !selected.contains(item->data(Qt::UserRole).toString()))
            item->setCheckState(Qt::Unchecked);
        if (item->isHidden() && item->checkState() == Qt::Checked)
            ++hidden;
    }
    const QString count = tr("Selected %1 / %2").arg(n).arg(m_deviceList->count());
    m_deviceCount->setText(count);
    m_selectedCount = n;
    m_hiddenCount = hidden;
    updateDeviceToggle();
    const int payloads = targets().size();
    m_saveApkGroup->setEnabled(m_options->currentIndex() == Install && payloads > 0);
    m_preview->setText(QString("%1 × %2").arg(n).arg(payloads) + (hidden ? tr(" (%1 hidden)").arg(hidden) : QString()));
    m_fileCount->setText(
        m_options->currentIndex() == Install ? tr("%1 APK(s), %2 ignored").arg(payloads).arg(m_fileList->count() - payloads)
                                             : tr("Files (drag && drop supported)"));
    const bool filtered = m_options->currentIndex() == Install && !m_installPackage.isEmpty();
    m_clearPackageFilter->setVisible(filtered);
    if (filtered)
        m_fileCount->setText(tr("Only %1").arg(m_installPackage) + "   " + m_fileCount->text());
    const bool noAction = m_options->currentIndex() == Packages && !m_appAction->currentIndex();
    m_execute->setText(noAction ? tr("Choose an action") : actionName(currentAction()) + QString(" (%1)").arg(n * payloads));
    if (m_options->currentIndex() == Settings) {
        m_preview->setText(tr("Check %1 devices").arg(n) + (hidden ? tr(" (%1 hidden)").arg(hidden) : QString()));
        m_execute->setText(actionName(Action::Settings));
    }
    m_execute->setEnabled(idleNow && n && payloads && !m_foreground);
    if (m_options->currentIndex() == Settings)
        updateSettingView();
    if (!m_results.rowCount() && idleNow && m_deviceList->count() && !m_foreground) {
        m_summary->setText(
            !n ? tr("Select an online device")
               : (payloads || m_options->currentIndex() == Catalog || m_options->currentIndex() == Files || m_options->currentIndex() == Overview ? tr("Ready")
                  : m_options->currentIndex() < 2 ? tr("Add files to continue")
                                                  : tr("Check the operation parameters")));
    }
    m_fgPkgBtn->setEnabled(idleNow && n && !m_foreground);
    const bool catalog = m_options->currentIndex() == Catalog;
    m_appNavigation->setEnabled(idleNow && !m_foreground);
    syncCatalog(catalog && idleNow && isVisible() && !m_foreground ? chosen : QStringList());
    m_compareApps->setEnabled(idleNow && n > 1 && !m_foreground);
    m_checkVersions->setEnabled(ApkInfo::supported() && m_options->currentIndex() == Install && m_execute->isEnabled());
    m_devicePane->setEnabled(idleNow);
    m_scroll->setEnabled(idleNow);
    m_tabs->setEnabled(idleNow);
    m_fileNavigation->setEnabled(idleNow);
    if (m_options->currentIndex() == Overview)
        updateOverview();
    const bool browsing = m_options->currentIndex() == Files;
    syncFileManager(browsing && idleNow && isVisible() && !m_closePending ? chosen : QStringList());
    if (!idleNow && m_pickingDevices) {
        m_pickingDevices = false;
        compactLayout();
    }
    m_parallelControls->setVisible(idleNow && m_options->currentIndex() != Overview);
    m_progress->setVisible(!idleNow);
    m_cancel->setVisible(!idleNow);
    if (m_preparing)
        m_progress->setRange(0, 0);
    m_toggle->setEnabled(idleNow);
    m_parallelSpin->setEnabled(idleNow);
    m_cancel->setEnabled(!idleNow && !m_scheduler.canceling());
    m_export->setEnabled(m_results.rowCount() > 0);
    m_retryBtn->setEnabled(idleNow && m_retryBtn->property("available").toBool());
    if (m_options->currentIndex() == Audit)
        updateAuditControls();
}

void BatchToolDialog::startCurrent()
{
    if (m_options->currentIndex() == Audit) {
        startAudit();
        return;
    }
    startFilesOrApps(false);
}

void BatchToolDialog::startFilesOrApps(bool checkOnly)
{
    if (isBusy() || !m_execute->isEnabled() || (checkOnly && m_options->currentIndex() != Install))
        return;
    const auto list = targets();
    QVector<Task> plan;
    QSet<QString> names;
    QHash<QString, ApkInfo> apks;
    const bool smart = currentAction() == Action::Install && (checkOnly || m_smartInstall->isChecked());
    if (smart) {
        for (int i = 0; i < m_fileList->count(); ++i) {
            const auto item = m_fileList->item(i);
            const auto apk = item->data(Qt::UserRole + 1).value<ApkInfo>();
            apks.insert(item->data(Qt::UserRole).toString(), apk);
        }
    }
    for (const auto &target : list) {
        if (currentAction() == Action::Push) {
            const auto name = QFileInfo(target).fileName();
            if (names.contains(name)) {
                m_summary->setText(tr("Duplicate destination: %1").arg(name));
                return;
            }
            names.insert(name);
        } else if (smart && !checkOnly) {
            const auto package = apks.value(target).package;
            if (!package.isEmpty() && names.contains(package)) {
                m_summary->setText(tr("Choose one APK per package") + " · " + package);
                return;
            }
            names.insert(package);
        }
    }
    for (const auto &serial : selectedSerials()) {
        for (const auto &target : list) {
            Task t;
            t.id = m_nextId++;
            t.action = checkOnly ? Action::CheckApk : currentAction();
            t.smartInstall = smart && !checkOnly;
            t.apk = apks.value(target);
            t.target = target;
            t.serial = serial;
            t.transport = m_devices.info(serial).transport;
            setOptions(t);
            plan.append(t);
        }
    }
    prepare(plan, false);
}

void BatchToolDialog::prepare(QVector<Task> tasks, bool retry)
{
    if (isBusy() || tasks.isEmpty())
        return;
    // Capture any permitted edits once, before the asynchronous device check.
    for (auto &t : tasks) {
        if (retry && (t.action == Action::Push || t.action == Action::Install))
            setOptions(t);
        const auto error = t.validationError();
        if (!error.isEmpty()) {
            m_summary->setText(error + " · " + t.target);
            m_summary->setToolTip(Qt::convertFromPlainText(error + "\n" + t.target));
            return;
        }
    }
    m_preparing = true;
    m_retry = retry;
    m_plan.swap(tasks);
    m_summary->setToolTip({});
    m_summary->setText(tr("Checking devices…"));
    updateActionButtons();
    m_devices.refresh();
}

bool BatchToolDialog::confirm(const QVector<Task> &tasks, const QString &changes)
{
    const auto &first = tasks.first();
    if (!first.needsConfirmation() && changes.isEmpty())
        return true;
    QStringList pairs;
    for (const auto &t : tasks) {
        const auto name = DeviceBook::alias(t.serial);
        const auto id = name.isEmpty() ? t.serial : name + " · " + t.serial;
        pairs << id + "   " + t.target + "   " + (t.systemApp ? tr("System app") + "   " : QString()) + t.options();
    }
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Confirm operation"));
    dlg.resize(530, 280);
    auto layout = new QVBoxLayout(&dlg);
    const auto scope = first.action == Action::Settings ? " · " + tr("Check %1 devices").arg(tasks.size()) : QString(" (%1)").arg(tasks.size());
    auto title = new QLabel((m_retry ? tr("Retry") + " · " : QString()) + actionName(first.action) + scope);
    layout->addWidget(title);
    auto details = new QPlainTextEdit;
    details->setReadOnly(true);
    details->setPlainText((changes.isEmpty() ? QString() : changes + "\n\n") + pairs.join('\n'));
    layout->addWidget(details);
    auto note = new QLabel(
        first.action == Action::Disable || first.action == Action::Uninstall || first.action == Action::ForceStop
            ? tr("Check every package and device. Changing system apps may interrupt essential services.")
        : first.action == Action::Remove         ? tr("Permanently delete the selected items and all contents of selected folders. This cannot be undone.")
        : first.action == Action::Upload         ? tr("Existing files and folders will not be replaced. Check every destination.")
        : first.action == Action::Settings       ? tr("Each value will be read again. Matching and unreadable values will not be written.")
        : first.action == Action::RestoreSetting ? tr("Previously unset keys will be removed. Externally changed values will be skipped.")
                                                 : tr("Check all targets before continuing."));
    note->setWordWrap(true);
    layout->addWidget(note);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Yes | QDialogButtonBox::No);
    buttons->button(QDialogButtonBox::No)->setText(tr("Cancel"));
    buttons->button(QDialogButtonBox::No)->setDefault(true);
    buttons->button(QDialogButtonBox::No)->setFocus();
    buttons->button(QDialogButtonBox::Yes)->setText(actionName(first.action));
    buttons->button(QDialogButtonBox::Yes)->setAutoDefault(false);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    layout->addWidget(buttons);
    return dlg.exec() == QDialog::Accepted;
}

void BatchToolDialog::dispatchPrepared()
{
    QVector<Task> ready;
    QStringList changes;
    QSet<QString> ids;
    for (const auto &t : m_plan)
        ids.insert(t.serial);
    if (m_devices.preferred(ids.values()).size() != ids.size()) {
        updateActionButtons();
        m_summary->setText(tr("Duplicate connection found. Review USB selection and run again."));
        cancelPending();
        return;
    }
    bool usb = false, wifi = false, incomplete = false;
    for (const auto &id : ids) {
        const auto info = m_devices.info(id);
        if (!info.online())
            continue;
        const auto link = DeviceInfo::connection(id);
        usb |= link == "USB";
        wifi |= link == "Wi-Fi";
        incomplete |= link != "EMU" && info.bootId.isEmpty();
    }
    if (usb && wifi && incomplete && m_plan.first().action != Action::CheckApk && m_plan.first().action != Action::ReadSetting)
        changes << tr("Mixed USB and wireless targets could not be uniquely identified. Check for duplicate devices.");
    m_skipped = 0;
    for (const auto &task : m_plan) {
        const auto device = m_devices.info(task.serial);
        const bool changed = (task.isSetting() || task.isFileJob() || !task.transport.isEmpty()) && task.transport != device.transport;
        if (!device.online() || changed) {
            if (!m_retry) {
                m_summary->setText(tr("Selection changed. Check devices again."));
                cancelPending();
                return;
            }
            ++m_skipped;
            m_results.skipped(task.id, changed ? tr("Connection changed. Read the device again.") : tr("Device offline, not retried"));
            continue;
        }
        if (m_retry && !task.needsConfirmation()) {
            const auto &original = m_results.record(m_results.rowFor(task.id)).task;
            if (original.options() != task.options()) {
                const QString diff = original.options() + " → " + task.options();
                if (!changes.contains(diff))
                    changes << diff;
            }
        }
        ready.append(task);
    }
    if (ready.isEmpty()) {
        m_summary->setText(tr("Skipped %1 task(s): device offline").arg(m_skipped));
        cancelPending();
        return;
    }
    if (!confirm(ready, changes.join('\n')) || !m_preparing) {
        m_summary->setText(tr("Canceled"));
        cancelPending();
        return;
    }
    if (!m_retry) {
        if (m_options->currentIndex() == Packages && packageList().contains(ready.first().target))
            rememberPackage(m_pkgCombo->currentText());
        m_filterDeviceCombo->clear();
        m_filterDeviceCombo->addItem(tr("All devices"));
        for (const auto &task : ready) {
            if (m_filterDeviceCombo->findData(task.serial) < 0)
                m_filterDeviceCombo->addItem(task.serial, task.serial);
        }
        m_filterStatusCombo->setCurrentIndex(0);
        m_results.resetTasks(ready);
    } else {
        m_filterStatusCombo->setCurrentIndex(0);
        for (const auto &task : ready)
            m_results.retry(task);
    }
    m_plan.clear();
    m_preparing = false;
    m_settingWrites = m_settingMatches = 0;
    m_runIds.clear();
    for (const auto &t : ready)
        m_runIds.insert(t.id);
    if (!m_resultsPreference)
        m_resultsToggle->setChecked(true);
    m_scheduler.start(ready, m_parallelSpin->value());
    updateActionButtons();
}

void BatchToolDialog::cancelPending()
{
    if (m_audit.busy()) {
        m_audit.cancel();
        return;
    }
    if (m_scheduler.busy()) {
        m_cancel->setEnabled(false);
        m_summary->setText(tr("Canceling…"));
        m_scheduler.cancel();
        return;
    }
    if (m_preparing) {
        m_checkConnections = false;
        m_devices.stop();
        m_plan.clear();
        m_preparing = false;
        if (m_summary->text() == tr("Checking devices…"))
            m_summary->setText(tr("Canceled"));
    }
    m_refresh->setEnabled(true);
    const auto text = m_summary->text();
    updateActionButtons();
    m_summary->setText(text);
    updateRetryButton();
    if (m_closePending)
        QTimer::singleShot(0, this, &QDialog::close);
    emit idle();
}

void BatchToolDialog::updateProgress()
{
    m_progress->setFormat("%v/%m (%p%)");
    m_progress->setRange(0, m_scheduler.total());
    m_progress->setValue(m_scheduler.done());
    if (!m_deviceUpdate.isActive())
        m_deviceUpdate.start();
    if (!m_scheduler.canceling())
        m_summary->setText(tr("Running: %1/%2, failed %3").arg(m_scheduler.done()).arg(m_scheduler.total()).arg(m_scheduler.count(State::Failed)));
}

void BatchToolDialog::finished()
{
    QMap<QString, QMap<int, int>> totals;
    QMap<QString, QString> summaries;
    QStringList installed;
    for (int i = 0; i < m_results.rowCount(); ++i) {
        const auto &r = m_results.record(i);
        if (m_runIds.contains(r.task.id)) {
            summaries[r.task.serial] = actionName(r.task.action);
            ++totals[r.task.serial][int(r.state)];
            if (r.task.action == Action::Install && r.state == State::Success)
                installed.append(r.task.target);
        }
    }
    if (!installed.isEmpty()) {
        ApkLibrary::remember(installed);
        m_apkPicker->refresh();
    }
    for (auto d = totals.cbegin(); d != totals.cend(); ++d)
        for (auto n = d.value().cbegin(); n != d.value().cend(); ++n)
            summaries[d.key()] += "  " + stateName(State(n.key())) + " " + QString::number(n.value());
    m_book.recordResults(summaries);
    QStringList parts;
    for (auto state : { State::Success, State::Skipped, State::Failed, State::Canceled, State::Uncertain }) {
        if (state == State::Success && (m_settingWrites || m_settingMatches)) {
            parts << tr("Written and verified %1 · Already matched %2").arg(m_settingWrites).arg(m_settingMatches);
            continue;
        }
        if (m_scheduler.count(state))
            parts << stateName(state) + " " + QString::number(m_scheduler.count(state));
    }
    if (m_skipped)
        parts << tr("Skipped %1 task(s): device offline").arg(m_skipped);
    m_summary->setText((m_retry ? tr("Retry finished") + " · " : QString()) + parts.join(" · "));
    updateDevices();
    updateActionButtons();
    updateRetryButton();
    QApplication::beep();
    if (m_closePending)
        QTimer::singleShot(0, this, &QDialog::close);
    else if (m_refreshPending)
        requestRefresh();
    else
        m_devices.collect();
    emit idle();
}

void BatchToolDialog::saveUiState()
{
    if (m_restoringUi) {
        // applying the restored parallel/splitter emits change signals; writing
        // back here would clobber the not-yet-restored fields with defaults
        return;
    }
    Config &c = Config::getInstance();
    c.setBatchUiValue("Size", isMaximized() ? normalGeometry().size() : size());
    c.setBatchUiValue("WideCenter", true);
    c.setBatchUiValue("SidebarHidden", m_sidebarHidden);
    if (m_resultsToggle->isChecked() && !m_pickingDevices)
        m_expandedLayout = m_splitter->saveState();
    c.setBatchUiValue("LayoutV2", m_expandedLayout);
    if (m_resultsPreference)
        c.setBatchUiValue("ShowResults", m_resultsToggle->isChecked());
    if (!singlePane() && !m_devicePane->isHidden())
        c.setBatchUiValue("ColumnsV2", m_top->saveState());
    c.setBatchUiValue("Page", m_options->currentIndex());
    c.setBatchUiValue("Parallel", m_parallelSpin->value());
    c.setBatchUiValue("RemoteDir", m_remotePathEdit->text());
    const QString key = currentSettingKey();
    if (key == "ntp_server" && m_setNsCombo->currentText() == "global") {
        m_ntpServer = m_setValueEdit->text().trimmed();
    } else if (!key.isEmpty()) {
        c.setBatchUiValue("SetNs", m_setNsCombo->currentText());
        c.setBatchUiValue("SetKey", key);
        c.setBatchUiValue("SetValue", m_setValueEdit->text());
    }
    c.setBatchUiValue("NtpServer", m_ntpServer);
}

void BatchToolDialog::restoreUiState()
{
    m_restoringUi = true;
    Config &c = Config::getInstance();
    // snapshot everything first: widgets emit change signals while being filled
    const QSize defaultSize(1440, 850);
    QSize sz = c.getBatchUiValue("Size").toSize();
    const bool oldDefault = sz == QSize(1060, 710) || sz == QSize(1210, 760);
    if (!sz.isValid() || (oldDefault && !c.getBatchUiValue("WideCenter", false).toBool()))
        sz = defaultSize;
    m_sidebarHidden = c.getBatchUiValue("SidebarHidden", false).toBool();
    const int parallel = c.getBatchUiValue("Parallel", 4).toInt();
    const QStringList hist = c.getBatchUiValue("PkgHistory").toStringList();
    const QString remote = c.getBatchUiValue("RemoteDir").toString();
    const auto available = (parentWidget() ? parentWidget()->screen() : screen())->availableGeometry().size() - QSize(32, 56);
    resize(sz.expandedTo(QSize(620, 400)).boundedTo(available));
    m_expandedLayout = c.getBatchUiValue("LayoutV2").toByteArray();
    const auto results = c.getBatchUiValue("ShowResults");
    m_resultsPreference = results.isValid();
    m_resultsToggle->setChecked(results.toBool());
    if (!m_top->restoreState(c.getBatchUiValue("ColumnsV2").toByteArray()))
        m_top->setSizes({ 324, 1060 });
    m_top->setHandleWidth(14);
    m_splitter->setHandleWidth(10);
    m_options->setCurrentIndex(qBound(0, c.getBatchUiValue("Page", int(Overview)).toInt(), int(Overview)));
    defaultToNtp();
    m_parallelSpin->setValue(qBound(1, parallel, 16));
    for (const QString &h : hist) {
        if (!h.isEmpty() && m_pkgCombo->findText(h) < 0) {
            m_pkgCombo->addItem(h);
        }
    }
    if (!remote.isEmpty()) {
        m_remotePathEdit->setText(remote);
    }

    m_restoringUi = false;
}
