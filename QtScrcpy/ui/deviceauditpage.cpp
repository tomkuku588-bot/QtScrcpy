#include "batchtooldialog.h"
#include "config.h"
#include "toolprompt.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTextDocument>
#include <QVBoxLayout>
#include <algorithm>

using namespace batch;

namespace
{
    QString trAudit(const char *s)
    {
        return BatchToolDialog::tr(s);
    }

    QColor healthColor(Health status, bool dark)
    {
        switch (status) {
        case Health::Normal:
            return QColor(dark ? "#72d9ad" : "#14734b");
        case Health::Warning:
            return QColor(dark ? "#ffc071" : "#905100");
        case Health::Error:
            return QColor(dark ? "#ff8888" : "#b82424");
        default:
            return QColor(dark ? "#b4bdca" : "#555e6a");
        }
    }

    void fillRow(QTableWidget *table, int index, const QStringList &cells, Health status)
    {
        for (int col = 0; col < cells.size(); ++col) {
            auto item = new QTableWidgetItem(cells.at(col));
            item->setToolTip(Qt::convertFromPlainText(cells.at(col)));
            if (col == 1)
                item->setForeground(healthColor(status, table->palette().base().color().lightness() < 128));
            table->setItem(index, col, item);
        }
    }

    QTableWidget *makeTable(const QString &name, const QStringList &headers)
    {
        auto table = new QTableWidget(0, headers.size());
        table->setObjectName(name);
        table->setHorizontalHeaderLabels(headers);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        table->verticalHeader()->hide();
        table->setShowGrid(false);
        table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        table->verticalHeader()->setDefaultSectionSize(qMax(34, table->fontMetrics().height() + 12));
        table->horizontalHeader()->setMinimumSectionSize(60);
        table->setColumnWidth(1, 74);
        table->setAlternatingRowColors(true);
        table->setWordWrap(false);
        table->setMinimumHeight(100);
        table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
        return table;
    }

    bool configure(QWidget *parent, AuditProfile &profile)
    {
        QDialog dlg(parent);
        dlg.setObjectName("auditOptions");
        dlg.setWindowTitle(trAudit("Check rules"));
        auto layout = new QVBoxLayout(&dlg);
        auto scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto body = new QWidget;
        auto form = new QGridLayout(body);
        form->setContentsMargins(4, 4, 8, 4);
        form->setHorizontalSpacing(10);
        form->setVerticalSpacing(8);
        form->setColumnStretch(1, 1);
        form->setColumnStretch(3, 1);
        scroll->setWidget(body);
        layout->addWidget(scroll, 1);
        auto toggle = [&](int row, const QString &title, bool checked) {
            auto group = new QCheckBox(title);
            group->setChecked(checked);
            form->addWidget(group, row, 0, 1, 4);
            return group;
        };
        auto field = [&](int row, int col, const QString &label, QWidget *widget, QCheckBox *group) {
            auto key = new QLabel(label);
            key->setBuddy(widget);
            form->addWidget(key, row, col);
            form->addWidget(widget, row, col + 1);
            if (group) {
                widget->setEnabled(group->isChecked());
                QObject::connect(group, &QCheckBox::toggled, widget, &QWidget::setEnabled);
            }
        };
        auto number = [&](int row, int col, const QString &label, int value, int min, int max, const QString &unit, QCheckBox *group) {
            auto spin = new QSpinBox;
            spin->setRange(min, max);
            spin->setValue(value);
            spin->setSuffix(unit);
            if (min <= 0)
                spin->setSpecialValueText(trAudit("Observe only"));
            field(row, col, label, spin, group);
            return spin;
        };
        auto hardware = toggle(0, trAudit("Battery and capacity"), profile.hardware);
        auto battery = number(1, 0, trAudit("Min battery"), profile.battery, 1, 100, " %", hardware);
        battery->setObjectName("auditBattery");
        auto temperature = number(1, 2, trAudit("Max temperature"), profile.temperature, 1, 100, " °C", hardware);
        auto ram = number(2, 0, trAudit("Min free RAM"), profile.freeRamMiB, 1, 1048576, " MiB", hardware);
        auto data = number(2, 2, trAudit("Min free storage"), profile.freeDataMiB, 1, 1048576, " MiB", hardware);
        auto time = toggle(3, trAudit("Time and automatic synchronization"), profile.time);
        auto offset = number(4, 0, trAudit("Max clock offset"), profile.offset, 1, 86400, " s", time);
        auto ntp = new QLineEdit(profile.ntp);
        ntp->setObjectName("auditNtp");
        auto zone = new QLineEdit(profile.zone);
        for (auto input : { ntp, zone })
            input->setPlaceholderText(trAudit("Observe only"));
        field(4, 2, trAudit("NTP server"), ntp, time);
        field(5, 0, trAudit("Time zone"), zone, time);
        auto settings = toggle(6, trAudit("System settings and proxy"), profile.settings);
        auto brightness = number(7, 0, trAudit("Brightness"), profile.brightness, -1, 255, {}, settings);
        auto timeout = number(7, 2, trAudit("Screen timeout"), profile.timeoutMs, 0, 2147483647, " ms", settings);
        auto animation = new QComboBox;
        animation->addItems({ trAudit("Observe only"), "0×", "1×" });
        animation->setCurrentIndex(profile.animation + 1);
        field(8, 0, trAudit("Animation scale"), animation, settings);
        auto network = toggle(9, trAudit("Active IPv4 interface"), profile.network);
        auto app = toggle(10, trAudit("Installed app (primary user)"), !profile.package.isEmpty());
        app->setObjectName("auditAppCheck");
        auto package = new QLineEdit(profile.package);
        package->setObjectName("auditPackage");
        package->setPlaceholderText("com.example.app");
        auto version = new QLineEdit(profile.version);
        version->setObjectName("auditVersion");
        version->setPlaceholderText(trAudit("Same across devices"));
        field(11, 0, trAudit("Package name"), package, app);
        field(11, 2, trAudit("Version code"), version, app);
        auto hint
            = new QLabel(trAudit("Connections are always checked. Blank targets show the current value. Clock offset is estimated against this computer."));
        hint->setWordWrap(true);
        hint->setObjectName("fileHint");
        form->addWidget(hint, 12, 0, 1, 4);
        form->setRowStretch(13, 1);
        auto error = new QLabel;
        error->setObjectName("appWarning");
        error->setWordWrap(true);
        error->hide();
        layout->addWidget(error);
        auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        buttons->button(QDialogButtonBox::Ok)->setText(trAudit("Save rules"));
        buttons->button(QDialogButtonBox::Cancel)->setText(trAudit("Cancel"));
        layout->addWidget(buttons);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, [&]() {
            AuditProfile next;
            next.hardware = hardware->isChecked();
            next.time = time->isChecked();
            next.settings = settings->isChecked();
            next.network = network->isChecked();
            next.battery = battery->value();
            next.temperature = temperature->value();
            next.freeRamMiB = ram->value();
            next.freeDataMiB = data->value();
            next.brightness = brightness->value();
            next.timeoutMs = timeout->value();
            next.animation = animation->currentIndex() - 1;
            next.offset = offset->value();
            next.ntp = ntp->text().trimmed();
            next.zone = zone->text().trimmed();
            if (app->isChecked()) {
                next.package = package->text().trimmed();
                next.version = version->text().trimmed();
            }
            const auto reason = app->isChecked() && next.package.isEmpty() ? trAudit("Invalid package name") : next.validationError();
            if (!reason.isEmpty()) {
                error->setText(reason);
                error->show();
                return;
            }
            profile = next;
            dlg.accept();
        });
        dlg.resize(QSize(650, 565).boundedTo(parent->screen()->availableGeometry().size() - QSize(30, 50)));
        return dlg.exec() == QDialog::Accepted;
    }
} // namespace

class BatchToolDialog::AuditPane final : public QWidget
{
public:
    explicit AuditPane(BatchToolDialog *dialog);
    void updateControls();
    void run(bool repeat);

private:
    static QString tr(const char *s)
    {
        return BatchToolDialog::tr(s);
    }
    QVector<DeviceInfo> targets() const;
    void render();
    void showDetails();
    void filterRows();
    void handoff();
    void exportCsv();
    QString destination(const Finding &check) const;
    BatchToolDialog *owner;
    DeviceAudit &audit;
    AuditProfile rules;
    QComboBox *scope, *filter, *issue;
    QPushButton *configureRules, *save, *repeat, *apply;
    QLabel *summary, *empty, *detailsTitle, *issueLabel;
    QTableWidget *table, *details;
    QWidget *report;
    QMap<QString, QStringList> affected;
};

QWidget *BatchToolDialog::buildAudit()
{
    m_auditPane = new AuditPane(this);
    return m_auditPane;
}

void BatchToolDialog::updateAuditControls()
{
    m_auditPane->updateControls();
}
void BatchToolDialog::startAudit()
{
    m_auditPane->run(false);
}

BatchToolDialog::AuditPane::AuditPane(BatchToolDialog *dialog) : owner(dialog), audit(dialog->m_audit)
{
    setObjectName("auditPage");
    rules = AuditProfile::load(Config::getInstance().getBatchUiValue("AuditRulesV1").toMap());
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    auto tools = new QHBoxLayout;
    scope = new QComboBox;
    scope->setObjectName("auditScope");
    scope->addItems({ tr("Checked devices"), tr("Visible devices (incl. offline)") });
    configureRules = new QPushButton(tr("Check rules"));
    configureRules->setObjectName("auditConfigure");
    save = new QPushButton(tr("Export CSV"));
    save->setObjectName("auditExport");
    save->setToolTip(tr("Export all checks for the filtered devices"));
    repeat = new QPushButton(tr("Recheck"));
    repeat->setObjectName("auditRepeat");
    repeat->setToolTip(tr("Use the devices and rules from this report, regardless of the current selection."));
    repeat->hide();
    save->setEnabled(false);
    tools->addWidget(scope);
    tools->addWidget(configureRules);
    tools->addStretch();
    tools->addWidget(repeat);
    tools->addWidget(save);
    layout->addLayout(tools);
    empty = new QLabel;
    empty->setObjectName("auditIntro");
    empty->setWordWrap(true);
    empty->setTextFormat(Qt::PlainText);
    empty->setAlignment(Qt::AlignCenter);
    layout->addWidget(empty, 1);
    report = new QWidget;
    auto result = new QVBoxLayout(report);
    result->setContentsMargins(0, 0, 0, 0);
    result->setSpacing(9);
    auto stats = new QHBoxLayout;
    summary = new QLabel;
    summary->setObjectName("auditSummary");
    summary->setTextFormat(Qt::RichText);
    summary->setWordWrap(true);
    filter = new QComboBox;
    filter->setObjectName("auditFilter");
    filter->addItem(tr("All devices"), -1);
    filter->addItem(tr("Issues only"), -2);
    for (auto level : { Health::Error, Health::Warning, Health::Unknown, Health::Normal })
        filter->addItem(healthName(level), int(level));
    stats->addWidget(summary, 1);
    stats->addWidget(filter);
    result->addLayout(stats);
    table = makeTable("auditTable", { tr("Device"), tr("Status"), tr("Findings"), tr("Battery"), tr("Free storage"), tr("Clock offset") });
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    table->setColumnWidth(0, 132);
    table->setColumnWidth(3, 66);
    table->setColumnWidth(4, 100);
    table->setColumnWidth(5, 82);
    result->addWidget(table, 5);
    detailsTitle = new QLabel;
    detailsTitle->setObjectName("selection");
    detailsTitle->setTextFormat(Qt::PlainText);
    detailsTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    result->addWidget(detailsTitle);
    details = makeTable("auditDetails", { tr("Check item"), tr("Status"), tr("Current value"), tr("Expected") });
    details->setColumnWidth(0, 150);
    details->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    details->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    result->addWidget(details, 6);
    auto transfer = new QHBoxLayout;
    issue = new QComboBox;
    issue->setObjectName("auditIssue");
    issue->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    issue->setMinimumContentsLength(10);
    apply = new QPushButton(tr("Review affected devices"));
    apply->setObjectName("auditReview");
    apply->setToolTip(tr("Select matching devices and open the relevant page. No changes are applied."));
    issueLabel = new QLabel(tr("Batch review"));
    transfer->addWidget(issueLabel);
    transfer->addWidget(issue, 1);
    transfer->addWidget(apply);
    result->addLayout(transfer);
    layout->addWidget(report, 1);
    report->hide();

    connect(scope, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() { updateControls(); });
    connect(configureRules, &QPushButton::clicked, this, [this]() {
        if (configure(this, rules)) {
            Config::getInstance().setBatchUiValue("AuditRulesV1", rules.save());
            updateControls();
        }
    });
    connect(save, &QPushButton::clicked, this, &AuditPane::exportCsv);
    connect(repeat, &QPushButton::clicked, this, [this]() { run(true); });
    connect(table, &QTableWidget::currentCellChanged, this, &AuditPane::showDetails);
    connect(filter, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &AuditPane::filterRows);
    connect(apply, &QPushButton::clicked, this, &AuditPane::handoff);
    connect(&audit, &DeviceAudit::progress, this, [this](int done, int total) {
        owner->m_progress->setRange(0, total);
        owner->m_progress->setFormat("%v/%m (%p%)");
        owner->m_progress->setValue(done);
        owner->m_summary->setText(tr("Checking devices…"));
        empty->setText(tr("Reading devices (%1/%2)").arg(done).arg(total));
    });
    connect(&audit, &DeviceAudit::finished, this, [this]() {
        render();
        owner->m_progress->setValue(audit.rows().size());
        if (audit.canceled())
            owner->m_progress->setFormat(tr("Canceled"));
        owner->updateActionButtons();
        if (owner->m_closePending)
            QTimer::singleShot(0, owner, &QDialog::close);
        else if (owner->m_refreshPending)
            owner->requestRefresh();
        emit owner->idle();
    });
}

QVector<DeviceInfo> BatchToolDialog::AuditPane::targets() const
{
    QVector<DeviceInfo> result;
    if (scope->currentIndex() == 0) {
        for (const auto &serial : owner->selectedSerials())
            result.append(owner->m_devices.info(serial));
    } else {
        for (int i = 0; i < owner->m_deviceList->count(); ++i) {
            auto item = owner->m_deviceList->item(i);
            if (!item->isHidden())
                result.append(owner->m_devices.info(item->data(Qt::UserRole).toString()));
        }
    }
    return result;
}

void BatchToolDialog::AuditPane::updateControls()
{
    const auto count = targets().size();
    const bool ready = !owner->isBusy() && !owner->m_foreground;
    owner->m_execute->setEnabled(ready && count);
    owner->m_execute->setText(tr("Run checks (%1)").arg(count));
    const auto visible = scope->currentIndex() ? tr("Visible devices (incl. offline)") : tr("Checked devices");
    owner->m_preview->setText(visible + " · " + tr("Read only"));
    repeat->setEnabled(ready && !audit.rows().isEmpty());
    if (owner->isBusy())
        return;
    if (audit.rows().isEmpty()) {
        QStringList checks{ tr("Connection") };
        if (rules.hardware)
            checks << tr("Battery and capacity");
        if (rules.time)
            checks << tr("Time and automatic synchronization");
        if (rules.settings)
            checks << tr("System settings and proxy");
        if (rules.network)
            checks << tr("Network");
        if (!rules.package.isEmpty())
            checks << rules.package;
        empty->setText(
            (count ? tr("Ready to check %1 devices").arg(count) : tr("Select devices or choose the visible list")) + "\n\n" + checks.join("   ·   "));
        owner->m_summary->setText(tr("Choose devices and review the check rules."));
    } else {
        owner->m_summary->setText(
            (audit.canceled() ? tr("Canceled") : tr("Check report")) + "  " + audit.started().toString("MM-dd HH:mm:ss")
            + (rules.save() == audit.profile().save() ? QString() : "  · " + tr("Rules changed since this report")));
    }
}

void BatchToolDialog::AuditPane::run(bool again)
{
    if (owner->isBusy() || owner->m_foreground)
        return;
    QVector<DeviceInfo> devices;
    AuditProfile selected = rules;
    if (again) {
        selected = audit.profile();
        for (const auto &row : audit.rows())
            devices.append(row.device);
    } else {
        devices = targets();
    }
    if (devices.isEmpty() || !selected.validationError().isEmpty())
        return;
    owner->m_devices.stop();
    owner->m_refresh->setEnabled(true);
    report->hide();
    empty->show();
    save->setEnabled(false);
    audit.start(devices, selected, owner->m_parallelSpin->value());
    owner->updateActionButtons();
}

void BatchToolDialog::AuditPane::render()
{
    QSignalBlocker guard(table);
    table->setCurrentCell(-1, -1);
    table->setRowCount(audit.rows().size());
    QMap<int, int> counts;
    for (int i = 0; i < audit.rows().size(); ++i) {
        const auto &row = audit.rows().at(i);
        const auto status = row.status();
        ++counts[int(status)];
        QStringList findings;
        for (const auto &check : row.checks)
            if (check.status != Health::Normal)
                findings << (check.key == "link" || check.key == "read" ? check.value : check.name);
        const auto name = row.alias.isEmpty() ? row.device.serial : row.alias;
        fillRow(
            table,
            i,
            { name,
              healthName(status),
              findings.isEmpty() ? QStringLiteral("—") : findings.join(" · "),
              row.value("battery"),
              row.value("data"),
              row.value("clock") },
            status);
        table->item(i, 0)->setToolTip(Qt::convertFromPlainText(row.device.serial));
    }
    table->setColumnHidden(3, !audit.profile().hardware);
    table->setColumnHidden(4, !audit.profile().hardware);
    table->setColumnHidden(5, !audit.profile().time);
    QStringList parts;
    for (auto level : { Health::Normal, Health::Warning, Health::Error, Health::Unknown })
        parts << QString("<span style='color:%1'>%2 <b>%3</b></span>")
                     .arg(healthColor(level, table->palette().base().color().lightness() < 128).name(), healthName(level).toHtmlEscaped())
                     .arg(counts.value(int(level)));
    summary->setText(parts.join("&nbsp;&nbsp;&nbsp;&nbsp; "));
    empty->hide();
    report->show();
    repeat->show();
    QSignalBlocker filterGuard(filter);
    filter->setCurrentIndex(0);
    filterRows();
}

void BatchToolDialog::AuditPane::showDetails()
{
    const int index = table->currentRow();
    details->setRowCount(0);
    if (index < 0 || index >= audit.rows().size() || table->isRowHidden(index)) {
        detailsTitle->setText(tr("No matching devices"));
        return;
    }
    const auto &row = audit.rows().at(index);
    const auto title = (row.alias.isEmpty() ? QString() : row.alias + " · ") + row.device.serial;
    detailsTitle->setText(title);
    detailsTitle->setToolTip(Qt::convertFromPlainText(title));
    auto checks = row.checks;
    std::stable_sort(checks.begin(), checks.end(), [](const Finding &a, const Finding &b) { return a.status > b.status; });
    details->setRowCount(checks.size());
    for (int i = 0; i < checks.size(); ++i) {
        const auto &c = checks.at(i);
        fillRow(details, i, { c.name, healthName(c.status), c.value, c.expected }, c.status);
    }
    details->scrollToTop();
}

QString BatchToolDialog::AuditPane::destination(const Finding &c) const
{
    if (c.status != Health::Error && c.status != Health::Warning)
        return {};
    if (c.key == "app")
        return tr("Enable app");
    if (c.key == "missing" || c.key == "version")
        return tr("APK installation");
    if (c.key == "clock" || owner->m_setKeyCombo->findData(c.key) >= 0)
        return tr("System settings");
    return {};
}

void BatchToolDialog::AuditPane::filterRows()
{
    if (audit.busy())
        return;
    QSignalBlocker guard(table);
    const int mode = filter->currentData().toInt();
    int first = -1;
    affected.clear();
    QMap<QString, QString> names;
    for (int i = 0; i < audit.rows().size(); ++i) {
        const auto &row = audit.rows().at(i);
        const auto status = row.status();
        const bool show = mode == -1 || (mode == -2 && status != Health::Normal) || int(status) == mode;
        table->setRowHidden(i, !show);
        if (!show)
            continue;
        if (first < 0)
            first = i;
        for (const auto &check : row.checks) {
            const auto page = destination(check);
            if (page.isEmpty())
                continue;
            affected[check.key] << row.device.serial;
            names[check.key] = check.name + " → " + page;
        }
    }
    table->setCurrentCell(first, first < 0 ? -1 : 0);
    showDetails();
    save->setEnabled(first >= 0);
    issue->clear();
    for (auto it = names.cbegin(); it != names.cend(); ++it)
        issue->addItem(it.value() + QString(" (%1)").arg(affected.value(it.key()).size()), it.key());
    issue->setVisible(!names.isEmpty());
    issueLabel->setVisible(!names.isEmpty());
    apply->setVisible(!names.isEmpty());
}

void BatchToolDialog::AuditPane::handoff()
{
    if (owner->isBusy())
        return;
    const auto key = issue->currentData().toString();
    const auto serials = affected.value(key);
    if (serials.isEmpty())
        return;
    const QSet<QString> wanted(serials.cbegin(), serials.cend());
    for (const auto &row : audit.rows()) {
        const auto &d = row.device;
        if (!wanted.contains(d.serial))
            continue;
        const auto live = owner->m_devices.info(d.serial);
        if (!live.online() || live.transport != d.transport) {
            ToolPrompt::show(this, tr("Device checks"), tr("Connection changed. Read the device again."));
            return;
        }
    }
    owner->useDevices(serials);
    const auto &p = audit.profile();
    if (key == "missing" || key == "version") {
        owner->m_installPackage = ApkInfo::supported() ? p.package : QString();
        owner->m_options->setCurrentIndex(Install);
        owner->m_summary->setText(tr("Check the APK for %1 before installing.").arg(p.package));
    } else if (key == "app") {
        owner->m_pkgCombo->setEditText(p.package);
        owner->m_appAction->setCurrentIndex(owner->m_appAction->findData(int(Action::Enable)));
        owner->m_options->setCurrentIndex(Packages);
    } else {
        const auto preset = key == "clock" ? QString("ntp_server") : key;
        const int index = owner->m_setKeyCombo->findData(preset);
        owner->m_setKeyCombo->setCurrentIndex(index);
        owner->applySettingsPreset(index);
        QString value;
        if (preset == "ntp_server")
            value = p.ntp.isEmpty() ? owner->m_setValueEdit->text() : p.ntp;
        else if (key == "auto_time")
            value = "1";
        else if (key == "screen_brightness")
            value = QString::number(p.brightness);
        else if (key == "screen_off_timeout")
            value = QString::number(p.timeoutMs);
        else if (key.endsWith("_scale"))
            value = QString::number(p.animation);
        owner->m_setValueEdit->setText(value);
        owner->m_options->setCurrentIndex(Settings);
    }
}

void BatchToolDialog::AuditPane::exportCsv()
{
    const auto path = QFileDialog::getSaveFileName(this, tr("Export CSV"), "device-checks.csv", "CSV (*.csv)");
    if (path.isEmpty())
        return;
    QVector<int> visible;
    for (int i = 0; i < audit.rows().size(); ++i)
        if (!table->isRowHidden(i))
            visible.append(i);
    const auto error = audit.saveCsv(path, visible);
    if (!error.isEmpty())
        ToolPrompt::show(this, tr("Export CSV"), error);
}
