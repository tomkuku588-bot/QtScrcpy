#include "appinspection.h"
#include "apkexport.h"
#include "appcatalog.h"
#include "toolprompt.h"
#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QHeaderView>
#include <QJsonArray>
#include <QLineEdit>
#include <QProgressBar>
#include <QScreen>
#include <QTableWidget>
#include <QTextDocument>

namespace appui
{
    namespace
    {
        QString text(const char *key)
        {
            return QCoreApplication::translate("BatchToolDialog", key);
        }
        void put(QTableWidget *table, int row, int col, const QString &s)
        {
            auto item = new QTableWidgetItem(s.isEmpty() ? QStringLiteral("—") : s);
            item->setToolTip(Qt::convertFromPlainText(s));
            table->setItem(row, col, item);
        }
    } // namespace

    void inspect(QWidget *parent, const QString &serial, const QString &transport, const QString &package)
    {
        QDialog dlg(parent);
        dlg.setObjectName("appInspection");
        dlg.setWindowTitle(text("App details") + " · " + serial);
        dlg.resize(QSize(870, 610).boundedTo(parent->screen()->availableGeometry().size() - QSize(24, 50)));
        auto layout = new QVBoxLayout(&dlg);
        auto title = new QLabel(package);
        title->setTextFormat(Qt::PlainText);
        title->setTextInteractionFlags(Qt::TextSelectableByMouse);
        title->setObjectName("selection");
        title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        layout->addWidget(title);
        auto fields = new QTableWidget(0, 2);
        fields->setObjectName("metadata");
        fields->horizontalHeader()->hide();
        fields->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        fields->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        auto perms = new QTableWidget(0, 2);
        perms->setObjectName("permissions");
        perms->setHorizontalHeaderLabels({ text("Requested permission"), text("Status") });
        perms->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        perms->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        for (auto table : { fields, perms }) {
            table->setEditTriggers(QAbstractItemView::NoEditTriggers);
            table->setSelectionBehavior(QAbstractItemView::SelectRows);
            table->verticalHeader()->hide();
            table->setAlternatingRowColors(true);
            table->setWordWrap(false);
            table->setTextElideMode(Qt::ElideMiddle);
            table->verticalHeader()->setDefaultSectionSize(30);
        }
        fields->setMaximumHeight(7 * fields->verticalHeader()->defaultSectionSize() + 4);
        layout->addWidget(fields, 3);
        auto search = new QLineEdit;
        search->setClearButtonEnabled(true);
        search->setPlaceholderText(text("Search permissions"));
        layout->addWidget(search);
        layout->addWidget(perms, 3);
        auto actions = new QHBoxLayout;
        auto status = new QLabel(text("Reading details…"));
        status->setTextFormat(Qt::PlainText);
        status->setWordWrap(true);
        auto copy = new QPushButton(text("Copy app details"));
        copy->setEnabled(false);
        auto close = new QPushButton(text("Close"));
        actions->addWidget(status, 1);
        actions->addWidget(copy);
        actions->addWidget(close);
        layout->addLayout(actions);
        for (auto btn : { copy, close })
            btn->setAutoDefault(false);
        QStringList lines;
        batch::AppCatalog reader;
        auto filter = [&]() {
            for (int i = 0; i < perms->rowCount(); ++i)
                perms->setRowHidden(i, !perms->item(i, 0)->text().contains(search->text().trimmed(), Qt::CaseInsensitive));
        };
        QObject::connect(search, &QLineEdit::textChanged, &dlg, filter);
        QObject::connect(close, &QPushButton::clicked, &dlg, &QDialog::reject);
        QObject::connect(copy, &QPushButton::clicked, &dlg, [&]() { QApplication::clipboard()->setText(lines.join('\n')); });
        QObject::connect(&reader, &batch::AppCatalog::loaded, &dlg, [&](const QVector<QJsonObject> &rows, const QString &error) {
            if (rows.isEmpty()) {
                status->setText(text("Could not read app details") + " " + error.left(100));
                return;
            }
            const auto row = rows.first();
            title->setText(row.value("label").toString() + "    " + package);
            lines << title->text() << serial;
            auto field = [&](const QString &key, const QString &value) {
                const int i = fields->rowCount();
                fields->insertRow(i);
                put(fields, i, 0, key);
                put(fields, i, 1, value);
                lines << key + "\t" + value;
            };
            field(text("Version name"), row.value("versionName").toString());
            field(text("Version code"), row.value("code").toString());
            field(text("Launch activity"), row.value("launcher").toString());
            field(text("Data directory"), row.value("data").toString());
            field(text("Native ABIs"), row.value("abis").toVariant().toStringList().join(", "));
            field(text("Signing certificate SHA-256"), row.value("certificates").toVariant().toStringList().join(", "));
            field(text("APK path"), row.value("path").toString());
            const auto permissions = row.value("permissions").toArray();
            int granted = 0;
            for (const auto &entry : permissions) {
                auto permission = entry.toObject();
                const auto name = permission["name"].toString();
                auto value = permission.value("granted");
                const auto state = !value.isBool() ? QStringLiteral("—") : value.toBool() ? text("Granted") : text("Not granted");
                granted += value.toBool();
                int i = perms->rowCount();
                perms->insertRow(i);
                put(perms, i, 0, name);
                put(perms, i, 1, state);
                lines << name + "\t" + state;
            }
            filter();
            status->setText(text("%1 requested, %2 granted").arg(permissions.size()).arg(granted));
            copy->setEnabled(true);
        });
        reader.inspect(serial, transport, package);
        dlg.exec();
        reader.cancel();
    }

    void exportApk(QWidget *parent, const QString &serial, const QString &transport, const QString &package)
    {
        const auto dir = QFileDialog::getExistingDirectory(parent, text("Choose APK export folder"));
        if (dir.isEmpty())
            return;
        QDialog dlg(parent);
        dlg.setWindowTitle(text("Export APK"));
        dlg.resize(440, 128);
        auto layout = new QVBoxLayout(&dlg);
        auto status = new QLabel(package);
        status->setTextFormat(Qt::PlainText);
        status->setWordWrap(true);
        auto progress = new QProgressBar;
        progress->setRange(0, 0);
        auto cancel = new QPushButton(text("Cancel"));
        layout->addWidget(status);
        layout->addWidget(progress);
        layout->addWidget(cancel, 0, Qt::AlignRight);
        batch::ApkExport job;
        QString result, error;
        QObject::connect(&job, &batch::ApkExport::progress, &dlg, [&](int part, int count) {
            status->setText(package + "    " + text("APK file %1 / %2").arg(part).arg(count));
            progress->setRange(0, count);
            progress->setValue(part - 1);
        });
        QObject::connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
        QObject::connect(&job, &batch::ApkExport::finished, &dlg, [&](const QString &folder, const QString &reason) {
            result = folder;
            error = reason;
            dlg.accept();
        });
        QTimer::singleShot(0, &dlg, [&]() { job.start(serial, transport, package, dir); });
        if (dlg.exec() != QDialog::Accepted) {
            job.cancel();
            return;
        }
        ToolPrompt::show(
            parent, text("Export APK"), error.isEmpty() ? text("Exported base and split APKs to %1").arg(QDir::toNativeSeparators(result)) : error);
    }
} // namespace appui
