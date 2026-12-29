#include "appcatalog.h"
#include "batchtooldialog.h"
#include "tablecsv.h"
#include "toolprompt.h"
#include <QComboBox>
#include <QCoreApplication>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QStackedWidget>
#include <QTableView>
#include <QTextDocument>
#include <QVBoxLayout>
#include <algorithm>

namespace
{
    QString text(const char *s)
    {
        return QCoreApplication::translate("BatchToolDialog", s);
    }

    struct Version
    {
        QString code, name;
    };

    class Inventory : public QAbstractTableModel
    {
    public:
        enum Difference
        {
            All,
            Different,
            Missing,
            Extra,
            Changed,
            Unknown,
            Same
        };
        QStringList devices, visible;
        QMap<QString, QString> names;
        QHash<QString, QHash<QString, Version>> packages;
        QHash<QString, QString> warnings;

        void add(const QString &serial, const QVector<QJsonObject> &apps, const QString &warning)
        {
            if (!warning.isEmpty())
                warnings.insert(serial, warning);
            if (apps.isEmpty())
                return;
            auto &inventory = packages[serial];
            for (const auto &app : apps) {
                const auto key = app.value("package").toString();
                auto &label = names[key];
                if (label.isEmpty() || label == key)
                    label = app.value("label").toString();
                inventory.insert(key, { app.value("code").toString(), app.value("versionName").toString() });
            }
        }
        Difference difference(const QString &pkg, const QString &serial) const
        {
            const auto base = packages.constFind(devices.first()), item = packages.constFind(serial);
            if (base == packages.cend() || item == packages.cend())
                return Unknown;
            if (!base->contains(pkg))
                return item->contains(pkg) ? Extra : Same;
            if (!item->contains(pkg))
                return Missing;
            const auto a = base->value(pkg), b = item->value(pkg);
            if (a.code.isEmpty() || b.code.isEmpty())
                return Unknown;
            return a.code != b.code || (!a.name.isEmpty() && !b.name.isEmpty() && a.name != b.name) ? Changed : Same;
        }
        static bool matches(Difference actual, int filter)
        {
            if (filter == Different)
                return actual == Missing || actual == Extra || actual == Changed;
            return filter == All || actual == filter;
        }
        void filter(QStringList order, const QString &base, const QString &query, int kind)
        {
            beginResetModel();
            order.removeAll(base);
            order.prepend(base);
            devices = order;
            visible.clear();
            for (auto it = names.cbegin(); it != names.cend(); ++it) {
                if (!it.key().contains(query, Qt::CaseInsensitive) && !it.value().contains(query, Qt::CaseInsensitive))
                    continue;
                for (int i = 1; i < devices.size(); ++i) {
                    if (matches(difference(it.key(), devices[i]), kind)) {
                        visible << it.key();
                        break;
                    }
                }
            }
            endResetModel();
        }
        int rowCount(const QModelIndex &parent = {}) const override
        {
            return parent.isValid() ? 0 : visible.size();
        }
        int columnCount(const QModelIndex &parent = {}) const override
        {
            return parent.isValid() ? 0 : 2 + devices.size();
        }
        QString header(int col) const
        {
            if (col < 2)
                return col == 0 ? text("App name") : text("Package name");
            return (col == 2 ? text("Baseline") + " · " : QString()) + devices.value(col - 2);
        }
        QVariant headerData(int section, Qt::Orientation orientation, int role) const override
        {
            if (orientation == Qt::Horizontal && (role == Qt::DisplayRole || role == Qt::ToolTipRole))
                return header(section);
            return {};
        }
        QVariant data(const QModelIndex &idx, int role) const override
        {
            if (!idx.isValid())
                return {};
            const auto &pkg = visible.at(idx.row());
            if (idx.column() < 2) {
                const auto s = idx.column() == 0 ? names.value(pkg) : pkg;
                if (role == Qt::ToolTipRole)
                    return Qt::convertFromPlainText(s);
                return role == Qt::DisplayRole ? QVariant(s.isEmpty() ? QStringLiteral("—") : s) : QVariant();
            }
            const auto &serial = devices.at(idx.column() - 2);
            const auto diff = difference(pkg, serial);
            if (role == Qt::ForegroundRole) {
                if (diff == Unknown)
                    return QColor("#a9b5c7");
                if (diff == Missing)
                    return QColor("#ff907e");
                if (diff == Extra)
                    return QColor("#87c7ff");
                if (diff == Changed)
                    return QColor("#ffbf75");
            }
            if (role != Qt::DisplayRole && role != Qt::ToolTipRole)
                return {};
            const auto source = packages.constFind(serial);
            QString value;
            if (source == packages.cend()) {
                value = text("Read failed");
            } else if (!source->contains(pkg)) {
                value = diff == Missing ? text("Missing app") : text("Not installed");
            } else {
                const auto version = source->value(pkg);
                value = version.name;
                if (!version.code.isEmpty())
                    value += " (" + version.code + ")";
                if (diff == Changed || diff == Extra || (diff == Unknown && version.code.isEmpty()))
                    value = (diff == Changed ? text("Version differs") : diff == Extra ? text("Extra app") : text("Unknown version")) + " · " + value;
            }
            return role == Qt::ToolTipRole ? Qt::convertFromPlainText(serial + "\n" + pkg + "\n" + value) : value;
        }
    };
} // namespace

void BatchToolDialog::compareApps()
{
    const auto ids = selectedSerials();
    if (isBusy() || ids.size() < 2)
        return;
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Compare installed apps"));
    dlg.setObjectName("appComparison");
    dlg.setWindowFlags((dlg.windowFlags() | Qt::WindowMaximizeButtonHint) & ~Qt::WindowContextHelpButtonHint);
    dlg.resize(QSize(1090, 660).boundedTo(screen()->availableGeometry().size() - QSize(26, 50)));
    auto layout = new QVBoxLayout(&dlg);
    auto bar = new QHBoxLayout;
    auto baseline = new QComboBox;
    baseline->setObjectName("baseline");
    baseline->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    baseline->setMinimumContentsLength(6);
    QHash<QString, QString> links;
    for (const auto &id : ids) {
        const auto alias = DeviceBook::alias(id);
        baseline->addItem(alias.isEmpty() ? id : alias + " · " + id, id);
        links.insert(id, m_devices.info(id).transport);
    }
    auto search = new QLineEdit;
    search->setObjectName("matrixSearch");
    search->setClearButtonEnabled(true);
    search->setPlaceholderText(tr("Search apps"));
    auto kind = new QComboBox;
    kind->setObjectName("differenceFilter");
    kind->addItems({ tr("All apps"), tr("Differences only"), tr("Missing app"), tr("Extra app"), tr("Version differs"), tr("Not comparable") });
    kind->setCurrentIndex(Inventory::Different);
    auto refresh = new QPushButton(tr("Refresh"));
    auto save = new QPushButton(tr("Export CSV"));
    save->setObjectName("exportComparison");
    bar->addWidget(new QLabel(tr("Baseline")));
    bar->addWidget(baseline, 2);
    bar->addWidget(search, 3);
    bar->addWidget(kind);
    bar->addWidget(refresh);
    bar->addWidget(save);
    layout->addLayout(bar);
    Inventory model;
    auto table = new QTableView;
    table->setObjectName("matrix");
    table->setModel(&model);
    table->verticalHeader()->hide();
    table->setAlternatingRowColors(true);
    table->setWordWrap(false);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->horizontalHeader()->setStretchLastSection(true);
    table->horizontalHeader()->setDefaultSectionSize(219);
    table->setColumnWidth(0, 150);
    table->setColumnWidth(1, 235);
    layout->addWidget(table, 1);
    auto status = new QLabel;
    status->setObjectName("matrixStatus");
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto bottom = new QHBoxLayout;
    auto chosen = new QLabel;
    chosen->setTextFormat(Qt::PlainText);
    chosen->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto apply = new QPushButton;
    apply->setObjectName("selectDifferences");
    auto close = new QPushButton(tr("Close"));
    bottom->addWidget(chosen, 1);
    bottom->addWidget(apply);
    bottom->addWidget(close);
    layout->addLayout(bottom);
    for (auto btn : dlg.findChildren<QPushButton *>())
        btn->setAutoDefault(false);

    batch::AppCatalog reader;
    QStringList targets;
    int next = 0;
    bool reading = false;
    auto select = [&]() {
        targets.clear();
        const auto pkg = model.visible.value(table->currentIndex().row());
        if (!pkg.isEmpty() && !reading) {
            for (const auto &id : ids) {
                const auto diff = model.difference(pkg, id);
                if ((diff == Inventory::Missing || diff == Inventory::Changed) && Inventory::matches(diff, kind->currentIndex()))
                    targets << id;
            }
        }
        chosen->setText(pkg);
        chosen->setToolTip(Qt::convertFromPlainText(targets.join('\n')));
        apply->setText(tr("Select for installation (%1)").arg(targets.size()));
        apply->setEnabled(!targets.isEmpty());
        apply->setToolTip(tr("Select missing or different devices only. No APK will be installed."));
    };
    auto render = [&]() {
        if (reading)
            return;
        const auto base = baseline->currentData().toString();
        if (!model.packages.contains(base)) {
            QSignalBlocker block(kind);
            kind->setCurrentIndex(Inventory::All);
        }
        kind->setEnabled(model.packages.contains(base));
        model.filter(ids, base, search->text().trimmed(), kind->currentIndex());
        QStringList failed, limited;
        for (const auto &s : ids) {
            if (!model.packages.contains(s))
                failed << s;
            else if (model.warnings.contains(s))
                limited << s;
        }
        QString summary = tr("Showing %1 / %2").arg(model.rowCount()).arg(model.names.size());
        if (!failed.isEmpty())
            summary += "   " + tr("Excluded from comparison: %1").arg(failed.join(", "));
        if (!limited.isEmpty())
            summary += "   " + tr("Limited details: %1").arg(limited.join(", "));
        status->setText(summary);
        status->setToolTip(Qt::convertFromPlainText(model.warnings.values().join('\n')));
        save->setEnabled(model.rowCount() > 0);
        if (model.rowCount())
            table->selectRow(0);
        select();
    };
    auto pump = [&]() {
        if (next == ids.size()) {
            reading = false;
            refresh->setEnabled(true);
            render();
        } else {
            status->setText(tr("Reading apps… %1 / %2").arg(next + 1).arg(ids.size()));
            const auto id = ids.at(next++);
            reader.read(id, links.value(id));
        }
    };
    auto run = [&]() {
        reading = true;
        refresh->setEnabled(false);
        save->setEnabled(false);
        model.names.clear();
        model.packages.clear();
        model.warnings.clear();
        model.filter(ids, baseline->currentData().toString(), {}, Inventory::All);
        select();
        next = 0;
        pump();
    };
    QObject events;
    connect(&reader, &batch::AppCatalog::loaded, &events, [&](const QVector<QJsonObject> &apps, const QString &msg) {
        model.add(ids.at(next - 1), apps, msg);
        pump();
    });
    connect(table->selectionModel(), &QItemSelectionModel::currentRowChanged, &events, select);
    for (auto combo : { baseline, kind })
        connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), &events, render);
    connect(search, &QLineEdit::textChanged, &events, render);
    connect(refresh, &QPushButton::clicked, &events, run);
    connect(save, &QPushButton::clicked, &events, [&]() {
        const auto file = QFileDialog::getSaveFileName(&dlg, tr("Export CSV"), "versions.csv", "CSV (*.csv)");
        if (file.isEmpty())
            return;
        QStringList headers;
        for (int col = 0; col < model.columnCount(); ++col)
            headers << "\"" + model.header(col).replace("\"", "\"\"") + "\"";
        const auto error = saveTableCsv(file, headers.join(','), &model);
        if (!error.isEmpty())
            ToolPrompt::show(&dlg, tr("Export CSV"), error);
    });
    connect(close, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(apply, &QPushButton::clicked, &dlg, &QDialog::accept);
    run();
    if (dlg.exec() == QDialog::Accepted && !targets.isEmpty()) {
        const auto package = model.visible.value(table->currentIndex().row());
        useDevices(targets);
        m_installPackage = batch::ApkInfo::supported() ? package : QString();
        m_options->setCurrentIndex(Install);
        m_summary->setText(tr("Check the APK for %1 before installing.").arg(package));
    }
    reader.cancel();
}
