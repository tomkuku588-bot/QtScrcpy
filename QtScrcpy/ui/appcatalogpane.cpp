#include "appcatalog.h"
#include "appinspection.h"
#include "batchtooldialog.h"
#include "config.h"
#include "tablecsv.h"
#include "toolprompt.h"
#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QCache>
#include <QClipboard>
#include <QComboBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QHeaderView>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QStyle>
#include <QTableView>
#include <QTextDocument>
#include <QTimer>
#include <QVBoxLayout>

namespace
{
    enum Column
    {
        Label,
        Package,
        Code,
        Version,
        Type,
        Status,
        Serial,
        Size,
        Installed,
        Updated,
        Min,
        Target,
        Uid,
        Installer,
        Splits,
        Path
    };

    class CatalogTable : public QTableView
    {
    public:
        void fitColumns()
        {
            if (!model())
                return;
            const bool multi = !isColumnHidden(Serial);
            const int w = viewport()->width();
            setColumnHidden(Status, w < (multi ? 930 : 785));
            setColumnHidden(Type, w < (multi ? 850 : 695));
            setColumnWidth(Label, qBound(98, w / 6, 222));
            if (multi)
                setColumnWidth(Serial, qBound(98, w / 6, 185));
            setColumnWidth(Code, qBound(94, w / 5 + 12, 170));
            setColumnWidth(Version, qBound(89, w / 8, 160));
            setColumnWidth(Type, 89);
            setColumnWidth(Status, 78);
        }

    protected:
        void resizeEvent(QResizeEvent *event) override
        {
            QTableView::resizeEvent(event);
            fitColumns();
        }
    };

    // A selectable, single-line field. Keep the full value available for paths and long package names.
    class DetailValue : public QLineEdit
    {
    public:
        DetailValue(const QString &name, QWidget *parent) : QLineEdit(parent)
        {
            setObjectName(name);
            setReadOnly(true);
            setFrame(false);
            setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            setFocusPolicy(Qt::ClickFocus);
        }

        void display(const QString &value)
        {
            if (text() == value)
                return;
            setText(value);
            setCursorPosition(0);
            setToolTip(Qt::convertFromPlainText(value));
        }
    };

    class AppDetails : public QScrollArea
    {
    public:
        AppDetails(QWidget *dialog, const QStringList &headers, QPushButton *more) : QScrollArea(dialog), m_headers(headers), m_more(more)
        {
            setObjectName("appDetails");
            setFrameShape(QFrame::NoFrame);
            setWidgetResizable(true);
            setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            auto panel = new QFrame;
            panel->setObjectName("appSummary");
            auto layout = new QVBoxLayout(panel);
            layout->setContentsMargins(14, 9, 14, 9);
            layout->setSpacing(8);
            auto identity = new QHBoxLayout;
            identity->setSpacing(14);
            for (int i = 0; i <= Path; ++i) {
                m_values[i] = new DetailValue(QString("appField%1").arg(i), panel);
                m_values[i]->setAccessibleName(headers.at(i));
                if (i == Label || i == Package || i == Type || i == Status)
                    continue;
                m_keys[i] = new QLabel(headers.at(i), panel);
                m_keys[i]->setObjectName("appFieldName");
                m_keys[i]->setBuddy(m_values[i]);
            }
            m_values[Label]->setObjectName("appTitle");
            m_values[Package]->setObjectName("appPackage");
            m_values[Status]->setObjectName("appStatus");
            m_values[Path]->setObjectName("appPath");
            m_values[Installer]->setObjectName("appInstaller");
            for (auto key : { Label, Type, Status })
                m_values[key]->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            identity->addWidget(m_values[Label]);
            identity->addWidget(m_values[Package], 1);
            identity->addWidget(m_values[Type]);
            identity->addWidget(m_values[Status]);
            layout->addLayout(identity);
            auto divider = new QFrame;
            divider->setObjectName("appDivider");
            divider->setFixedHeight(1);
            layout->addWidget(divider);
            m_grid = new QGridLayout;
            m_grid->setHorizontalSpacing(12);
            m_grid->setVerticalSpacing(4);
            layout->addLayout(m_grid);
            setWidget(panel);
            dialog->installEventFilter(this);
            connect(m_more, &QPushButton::toggled, this, [this](bool checked) {
                arrange();
                if (checked)
                    QTimer::singleShot(0, this, [this]() { ensureWidgetVisible(m_values[Installer], 0, 6); });
                else
                    verticalScrollBar()->setValue(0);
            });
        }

        void showRow(const QModelIndex &index)
        {
            m_copy.clear();
            m_more->setEnabled(index.isValid());
            setVisible(index.isValid());
            if (!index.isValid())
                return;
            for (int col = 0; col <= Path; ++col) {
                const auto value = index.sibling(index.row(), col).data().toString();
                m_values[col]->display(value);
                m_copy << m_headers.at(col) + "\t" + value;
            }
            auto status = m_values[Status];
            const bool enabled = status->text() == BatchToolDialog::tr("App enabled");
            if (enabled != status->property("enabledApp").toBool()) {
                status->setProperty("enabledApp", enabled);
                status->style()->unpolish(status);
                status->style()->polish(status);
            }
            arrange();
        }

        QString copyText() const
        {
            return m_copy.join('\n');
        }

    protected:
        bool eventFilter(QObject *object, QEvent *event) override
        {
            if (object == parentWidget() && event->type() == QEvent::Resize)
                arrange();
            return QScrollArea::eventFilter(object, event);
        }

        void resizeEvent(QResizeEvent *event) override
        {
            QScrollArea::resizeEvent(event);
            arrange();
        }

    private:
        void arrange()
        {
            const int w = width();
            const int columns = w >= 825 ? 3 : 2;
            const bool expanded = m_more->isChecked();
            if (columns != m_columns || expanded != m_expanded) {
                m_columns = columns;
                m_expanded = expanded;
                while (m_grid->count())
                    delete m_grid->takeAt(0);
                for (int i = 0; i < 3; ++i)
                    m_grid->setColumnStretch(i * 2 + 1, i < columns ? 1 : 0);
                int row = 0, col = 0;
                auto add = [&](Column key, bool full = false) {
                    m_grid->addWidget(m_keys[key], row, col * 2);
                    m_grid->addWidget(m_values[key], row, col * 2 + 1, 1, full ? (columns - col) * 2 - 1 : 1);
                    if (++col == columns || full) {
                        ++row;
                        col = 0;
                    }
                };
                for (auto key : { Version, Code, Size, Serial, Installed, Updated })
                    add(key);
                add(Path, true);
                for (auto key : { Uid, Min, Target, Splits, Installer }) {
                    m_keys[key]->setVisible(expanded);
                    m_values[key]->setVisible(expanded);
                    if (expanded)
                        add(key, key == Installer);
                }
            }
            for (auto key : { Label, Type, Status }) {
                auto field = m_values[key];
                const int needed = field->fontMetrics().horizontalAdvance(field->text()) + 10;
                field->setFixedWidth(key == Label ? qMin(needed, w / 3) : needed);
            }
            widget()->layout()->invalidate();
            const int desired = widget()->sizeHint().height();
            // Keep room for the list even on small screens with large display scaling.
            const int limit = qMax(84, parentWidget()->height() - 210);
            setFixedHeight(qMin(desired, limit));
        }
        QStringList m_headers, m_copy;
        QPushButton *m_more;
        QGridLayout *m_grid;
        QLabel *m_keys[Path + 1] = {};
        DetailValue *m_values[Path + 1] = {};
        int m_columns = 0;
        bool m_expanded = false;
    };
    class Apps : public QAbstractTableModel
    {
    public:
        QStringList headers;
        QVector<QStringList> rows;
        QCache<QString, QIcon> icons{ 256 };
        static QString iconKey(const QString &serial, const QString &pkg)
        {
            return serial + '\n' + pkg;
        }
        int rowCount(const QModelIndex &parent = {}) const override
        {
            return parent.isValid() ? 0 : rows.size();
        }
        int columnCount(const QModelIndex &parent = {}) const override
        {
            return parent.isValid() ? 0 : headers.size();
        }
        QVariant headerData(int section, Qt::Orientation orientation, int role) const override
        {
            if (orientation == Qt::Horizontal && role == Qt::DisplayRole)
                return headers.value(section);
            return {};
        }
        QVariant data(const QModelIndex &idx, int role) const override
        {
            if (!idx.isValid())
                return {};
            const auto &s = rows.at(idx.row()).at(idx.column());
            if (role == Qt::DecorationRole && idx.column() == Label) {
                const auto &row = rows.at(idx.row());
                auto icon = icons.object(iconKey(row[Serial], row[Package]));
                if (icon)
                    return *icon;
            }
            if (role == Qt::DisplayRole)
                return s.isEmpty() ? QStringLiteral("—") : s;
            if (role == Qt::UserRole)
                return s;
            if (role == Qt::ToolTipRole)
                return Qt::convertFromPlainText(s);
            return {};
        }
        void clear()
        {
            beginResetModel();
            rows.clear();
            endResetModel();
        }
        void append(const QVector<QJsonObject> &apps, const QString &serial, const QStringList &types, const QStringList &states)
        {
            if (apps.isEmpty())
                return;
            beginInsertRows({}, rows.size(), rows.size() + apps.size() - 1);
            for (const auto &app : apps) {
                auto field = [&](const QString &key) {
                    auto s = app.value(key).toVariant().toString();
                    static const QRegularExpression controls("[\\x00-\\x1f\\x7f\\x{202a}-\\x{202e}]");
                    return s.replace(controls, " ").trimmed();
                };
                auto time = [&](const QString &key) {
                    auto t = app.value(key).toVariant().toLongLong();
                    return t > 0 ? QDateTime::fromMSecsSinceEpoch(t).toString("yyyy-MM-dd HH:mm:ss") : QString();
                };
                auto flag = [&](const QString &key, const QStringList &values) {
                    return app.value(key).isBool() ? values.at(int(app.value(key).toBool())) : QString();
                };
                const auto bytes = app.value("bytes").toVariant().toLongLong();
                rows.append(QStringList{ field("label"),
                                         field("package"),
                                         field("code"),
                                         field("versionName"),
                                         flag("system", types),
                                         flag("enabled", states),
                                         serial,
                                         bytes > 0 ? QLocale().formattedDataSize(bytes) : QString(),
                                         time("installed"),
                                         time("updated"),
                                         field("min"),
                                         field("target"),
                                         field("uid"),
                                         field("installer"),
                                         field("splits"),
                                         field("path") });
            }
            endInsertRows();
        }
    };

    class AppFilter : public QSortFilterProxyModel
    {
    public:
        QString query, type, status, exact;
        void update()
        {
            invalidateFilter();
        }
        bool filterAcceptsRow(int row, const QModelIndex &) const override
        {
            const auto &fields = static_cast<Apps *>(sourceModel())->rows.at(row);
            if (!exact.isEmpty())
                return fields[Package] == exact;
            if ((!type.isEmpty() && fields[Type] != type) || (!status.isEmpty() && fields[Status] != status))
                return false;
            for (int col : { Label, Package, Code, Version, Serial })
                if (fields[col].contains(query, Qt::CaseInsensitive))
                    return true;
            return false;
        }
        bool lessThan(const QModelIndex &left, const QModelIndex &right) const override
        {
            if (left.column() == Code)
                return left.data(Qt::UserRole).toULongLong() < right.data(Qt::UserRole).toULongLong();
            return QSortFilterProxyModel::lessThan(left, right);
        }
    };
} // namespace

// The same panel lives for the lifetime of the batch window.
class BatchToolDialog::CatalogPane final : public QWidget
{
public:
    explicit CatalogPane(BatchToolDialog *dialog);
    void sync(const QStringList &selection);

private:
    static QString tr(const char *source)
    {
        return BatchToolDialog::tr(source);
    }
    void refreshControls();
    void inspect(const QModelIndex &idx);
    void menuAt(const QPoint &at);
    void scheduleIcons();
    void fetchIcons();
    void selectFirst();
    void filter();
    void next();
    void reset();
    void start();

    BatchToolDialog *owner;
    QComboBox *device, *kind;
    QLineEdit *search;
    CatalogTable *table;
    QPushButton *refresh, *save, *compare, *copy, *actions, *use;
    QAction *copyDetails;
    AppDetails *details;
    QLabel *info, *message, *empty;
    const QStringList types{ tr("User app"), tr("System app") };
    const QStringList states{ tr("App disabled"), tr("App enabled") };
    Apps apps;
    AppFilter model;
    batch::AppCatalog reader, iconReader;
    QTimer iconDelay, loadDelay;
    QStringList serials, pending, warnings, packages, iconPackages;
    QHash<QString, QString> connections;
    QString current, iconSerial;
    int count = 0;
    // Destroy connections before the model and its selection are torn down.
    QObject events;
};

QWidget *BatchToolDialog::buildCatalog()
{
    m_catalog = new CatalogPane(this);
    return m_catalog;
}

void BatchToolDialog::syncCatalog(const QStringList &serials)
{
    m_catalog->sync(serials);
}

BatchToolDialog::CatalogPane::CatalogPane(BatchToolDialog *dialog) : owner(dialog)
{
    setObjectName("installedApps");
#ifdef Q_OS_WIN
    QFont uiFont = font();
    uiFont.setFamily("Microsoft YaHei UI");
    uiFont.setPointSizeF(qMax(9.0, uiFont.pointSizeF()));
    setFont(uiFont);
#endif
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);
    auto top = new QHBoxLayout;
    device = new QComboBox;
    device->setObjectName("catalogDevice");
    device->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    device->setMinimumContentsLength(7);
    connect(device, &QComboBox::currentTextChanged, &events, [this](const QString &label) { device->setToolTip(Qt::convertFromPlainText(label)); });
    connect(&Config::getInstance(), &Config::nickNameChanged, &events, [this](const QString &id) {
        const int index = device->findData(id);
        if (index >= 0) {
            const auto alias = DeviceBook::alias(id);
            device->setItemText(index, alias.isEmpty() ? id : alias + " · " + id);
        }
    });
    search = new QLineEdit;
    search->setMinimumWidth(112);
    search->setObjectName("catalogSearch");
    search->setClearButtonEnabled(true);
    search->setPlaceholderText(tr("Search apps"));
    search->setToolTip(tr("Search name, package, version or device")+"  Ctrl+F");
    search->setAccessibleName(tr("Search apps"));
    kind = new QComboBox;
    kind->setObjectName("catalogFilter");
    kind->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    kind->setMinimumContentsLength(4);
    kind->addItems(QStringList{ tr("All apps") } + types + states);
    refresh = new QPushButton(tr("Refresh"));
    refresh->setObjectName("catalogRefresh");
    save = new QPushButton(tr("Export CSV"));
    top->addWidget(device, 3);
    top->addWidget(search, 4);
    top->addWidget(kind);
    top->addWidget(refresh);
    top->addWidget(save);
    layout->addLayout(top);

    apps.headers = QStringList{ tr("App name"), tr("Package name"), tr("Version code"),    tr("Version name"), tr("Type"), tr("Status"),
                                tr("Device"),   tr("APK size"),     tr("First installed"), tr("Last updated"), "minSdk",   "targetSdk",
                                "UID",          tr("Installer"),    tr("Split APKs"),      tr("APK path") };
    model.setSourceModel(&apps);
    model.setSortCaseSensitivity(Qt::CaseInsensitive);
    model.setSortLocaleAware(true);
    table = new CatalogTable;
    table->setObjectName("catalogTable");
    table->setIconSize(QSize(21, 21));
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    table->setModel(&model);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(qMax(35, table->fontMetrics().height() + 14));
    table->setShowGrid(false);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table->setAlternatingRowColors(true);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->setSortingEnabled(true);
    table->sortByColumn(Label, Qt::AscendingOrder);
    for (int i = Serial + 1; i < apps.columnCount(); ++i)
        table->hideColumn(i);
    table->horizontalHeader()->moveSection(Serial, 1);
    table->horizontalHeader()->setMinimumSectionSize(65);
    table->horizontalHeader()->setSectionResizeMode(Package, QHeaderView::Stretch);
    table->setWordWrap(false);
    table->setMinimumHeight(105);
    table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    layout->addWidget(table, 1);
    info = new QLabel;
    info->setObjectName("selection");
    info->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    compare = new QPushButton(tr("Compare same package"));
    compare->setObjectName("comparePackage");
    compare->hide();
    copy = new QPushButton(tr("Copy package names"));
    copyDetails = new QAction(tr("Copy app details"), this);
    copyDetails->setObjectName("copyAppDetails");
    auto more = new QPushButton(tr("More info"));
    more->setObjectName("appMore");
    more->setCheckable(true);
    connect(more, &QPushButton::toggled, more, [more](bool expanded) { more->setText(expanded ? tr("Less info") : tr("More info")); });
    auto tools = new QHBoxLayout;
    tools->addWidget(info, 1);
    tools->addWidget(compare);
    tools->addWidget(copy);
    use = new QPushButton;
    use->setObjectName("usePackages");
    use->setToolTip(tr("Only package names are copied. Target devices stay selected."));
    tools->addWidget(use);
    actions = new QPushButton(tr("App actions"));
    actions->setObjectName("appActions");
    actions->setToolTip(tr("Double-click for details, or right-click for actions"));
    tools->addWidget(actions);
    tools->addWidget(more);
    layout->addLayout(tools);
    details = new AppDetails(this, apps.headers, more);
    layout->addWidget(details);
    message = new QLabel;
    message->setObjectName("appNotice");
    message->setTextFormat(Qt::PlainText);
    message->setWordWrap(true);
    layout->addWidget(message);
    empty = new QLabel(table->viewport());
    empty->setObjectName("catalogEmpty");
    empty->setAlignment(Qt::AlignCenter);
    empty->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto emptyLayout = new QVBoxLayout(table->viewport());
    emptyLayout->addWidget(empty);
    iconDelay.setSingleShot(true);
    loadDelay.setSingleShot(true);
    loadDelay.setInterval(135);
    connect(&loadDelay, &QTimer::timeout, &events, [this]() { start(); });
    connect(table, &QTableView::doubleClicked, &events, [this](const QModelIndex &index) { inspect(index); });
    connect(actions, &QPushButton::clicked, &events, [this]() { menuAt(actions->mapToGlobal(QPoint(0, actions->height()))); });
    connect(table, &QWidget::customContextMenuRequested, &events, [this](const QPoint &pos) {
        const auto index = table->indexAt(pos);
        if (!index.isValid())
            return;
        if (!table->selectionModel()->isSelected(index))
            table->selectRow(index.row());
        menuAt(table->viewport()->mapToGlobal(pos));
    });
    auto schedule = [this]() { scheduleIcons(); };
    connect(table->verticalScrollBar(), &QScrollBar::valueChanged, &events, schedule);
    connect(table->verticalScrollBar(), &QScrollBar::rangeChanged, &events, schedule);
    connect(table->verticalHeader(), &QHeaderView::geometriesChanged, &events, schedule);
    connect(&model, &QAbstractItemModel::layoutChanged, &events, schedule);
    connect(&iconDelay, &QTimer::timeout, &events, [this]() { fetchIcons(); });
    connect(&iconReader, &batch::AppCatalog::loaded, &events, [this](const QVector<QJsonObject> &rows, const QString &) {
        for (const auto &pkg : iconPackages)
            apps.icons.insert(Apps::iconKey(iconSerial, pkg), new QIcon);
        for (const auto &row : rows) {
            const auto pkg = row.value("package").toString();
            auto bytes = QByteArray::fromBase64(row.value("icon").toString().toLatin1());
            if (!iconPackages.contains(pkg) || bytes.isEmpty() || bytes.size() > 32768)
                continue;
            QBuffer buffer(&bytes);
            buffer.open(QIODevice::ReadOnly);
            QImageReader png(&buffer, "png");
            if (png.size() != QSize(48, 48))
                continue;
            const auto image = png.read();
            if (!image.isNull())
                apps.icons.insert(Apps::iconKey(iconSerial, pkg), new QIcon(QPixmap::fromImage(image)));
        }
        iconSerial.clear();
        iconPackages.clear();
        table->viewport()->update();
        scheduleIcons();
    });
    connect(&reader, &batch::AppCatalog::loaded, &events, [this](const QVector<QJsonObject> &rows, const QString &warning) {
        if (!warning.isEmpty())
            warnings << current + " · " + warning;
        apps.append(rows, current, types, states);
        next();
    });
    connect(table->selectionModel(), &QItemSelectionModel::selectionChanged, &events, [this]() { refreshControls(); });
    connect(table->selectionModel(), &QItemSelectionModel::currentChanged, &events, [this]() { refreshControls(); });
    connect(search, &QLineEdit::textChanged, &events, [this]() { filter(); });
    connect(kind, QOverload<int>::of(&QComboBox::currentIndexChanged), &events, [this]() { filter(); });
    connect(device, QOverload<int>::of(&QComboBox::currentIndexChanged), &events, [this]() {
        filter();
        start();
    });
    connect(refresh, &QPushButton::clicked, &events, [this]() { start(); });
    connect(compare, &QPushButton::clicked, &events, [this]() {
        const auto name = packages.value(0);
        if (name.isEmpty())
            return;
        QSignalBlocker block(device);
        search->setText(name);
        kind->setCurrentIndex(0);
        model.exact = name;
        device->setCurrentIndex(device->count() - 1);
        model.update();
        start();
    });
    connect(copy, &QPushButton::clicked, &events, [this]() { QApplication::clipboard()->setText(packages.join('\n')); });
    connect(copyDetails, &QAction::triggered, &events, [this]() { QApplication::clipboard()->setText(details->copyText()); });
    connect(save, &QPushButton::clicked, &events, [this]() {
        const auto path = QFileDialog::getSaveFileName(this, tr("Export CSV"), "apps.csv", "CSV (*.csv)");
        if (path.isEmpty())
            return;
        const auto error = saveTableCsv(path, apps.headers.join(','), &model, Qt::UserRole);
        if (!error.isEmpty())
            ToolPrompt::show(this, tr("Export CSV"), error);
    });
    connect(use, &QPushButton::clicked, &events, [this]() {
        if (packages.isEmpty())
            return;
        owner->m_appAction->setCurrentIndex(0);
        owner->m_pkgCombo->setEditText(packages.join(", "));
        owner->m_pkgCombo->lineEdit()->setCursorPosition(0);
        owner->m_options->setCurrentIndex(Packages);
    });
    refreshControls();
}

void BatchToolDialog::CatalogPane::sync(const QStringList &selection)
{
    bool changed = serials.size() != selection.size();
    for (int i = 0; !changed && i < selection.size(); ++i) {
        const auto &id = selection.at(i);
        changed = id != serials.at(i) || connections.value(id) != owner->m_devices.info(id).transport;
    }
    if (!changed)
        return;

    const auto previous = device->currentData();
    const bool all = device->count() > 1 && !previous.isValid();
    reset();
    serials = selection;
    connections.clear();
    const QSignalBlocker block(device);
    device->clear();
    for (const auto &s : serials) {
        connections.insert(s, owner->m_devices.info(s).transport);
        const auto name = DeviceBook::alias(s);
        device->addItem(name.isEmpty() ? s : name + " · " + s, s);
    }
    if (serials.size() > 1)
        device->addItem(tr("All selected devices (%1)").arg(serials.size()));
    device->setCurrentIndex(all ? device->count() - 1 : qMax(0, device->findData(previous)));
    device->setToolTip(Qt::convertFromPlainText(device->currentText()));
    compare->setVisible(serials.size() > 1);
    model.exact.clear();
    if (!serials.isEmpty())
        loadDelay.start();
    refreshControls();
}

void BatchToolDialog::CatalogPane::reset()
{
    loadDelay.stop();
    iconDelay.stop();
    reader.cancel();
    iconReader.cancel();
    pending.clear();
    current.clear();
    count = 0;
    iconSerial.clear();
    iconPackages.clear();
    apps.icons.clear();
    warnings.clear();
    apps.clear();
}

void BatchToolDialog::CatalogPane::start()
{
    reset();
    const auto s = device->currentData().toString();
    pending = s.isEmpty() ? serials : QStringList{ s };
    count = pending.size();
    table->setColumnHidden(Serial, count <= 1);
    table->fitColumns();
    next();
}

// Fetch icons only for visible rows, one transport at a time.
void BatchToolDialog::CatalogPane::scheduleIcons()
{
    if (model.rowCount() && current.isEmpty())
        iconDelay.start(180);
}

void BatchToolDialog::CatalogPane::refreshControls()
{
    packages.clear();
    const auto selection = table->selectionModel()->selectedRows(Package);
    for (const auto &idx : selection)
        packages.append(idx.data().toString());
    packages.removeDuplicates();
    const auto index = table->selectionModel()->isSelected(table->currentIndex()) ? table->currentIndex() : selection.value(0);
    const bool selected = !packages.isEmpty();
    details->showRow(selected ? index : QModelIndex());
    info->setText(tr("Showing %1 / %2").arg(model.rowCount()).arg(apps.rowCount()));
    copyDetails->setEnabled(selection.size() == 1 && !details->copyText().isEmpty());
    actions->setEnabled(selected && current.isEmpty());
    copy->setEnabled(selected);
    use->setEnabled(selected && packages.join(", ").size() <= owner->m_pkgCombo->lineEdit()->maxLength());
    use->setText(tr("Use packages (%1)").arg(packages.size()));
    compare->setEnabled(packages.size() == 1 && current.isEmpty());
    save->setEnabled(model.rowCount() && current.isEmpty());
    message->setToolTip(Qt::convertFromPlainText(warnings.join('\n')));
    const bool reading = loadDelay.isActive() || !current.isEmpty();
    device->setEnabled(!serials.isEmpty());
    refresh->setEnabled(!serials.isEmpty());
    empty->setVisible(model.rowCount() == 0);
    empty->setText(
        serials.isEmpty()     ? tr("Select an online device")
        : reading             ? tr("Reading apps…")
        : !warnings.isEmpty() ? tr("Could not read installed apps")
                              : tr("No matching apps"));
    if (loadDelay.isActive() || serials.isEmpty())
        message->clear();
    else if (!current.isEmpty())
        message->setText(tr("Reading apps… %1 / %2").arg(count - pending.size()).arg(count));
    else if (!warnings.isEmpty())
        message->setText(warnings.first().left(80) + (warnings.size() > 1 ? tr(" (+%1 more)").arg(warnings.size() - 1) : QString()));
    else if (!model.exact.isEmpty())
        message->setText(tr("Installed on %1 of %2 devices").arg(model.rowCount()).arg(count));
    else
        message->clear();
    message->setVisible(!message->text().isEmpty());
}

void BatchToolDialog::CatalogPane::inspect(const QModelIndex &idx)
{
    if (!idx.isValid())
        return;
    const auto serial = model.index(idx.row(), Serial).data().toString();
    appui::inspect(this, serial, connections.value(serial), model.index(idx.row(), Package).data().toString());
}

void BatchToolDialog::CatalogPane::menuAt(const QPoint &at)
{
    const auto selected = table->selectionModel()->selectedRows(Package);
    if (selected.isEmpty() || !current.isEmpty())
        return;
    const auto index = selected.first();
    const auto serial = model.index(index.row(), Serial).data().toString();
    QMenu menu(this);
    auto view = menu.addAction(tr("App details"));
    auto exportApk = menu.addAction(tr("Export APK"));
    view->setEnabled(selected.size() == 1);
    exportApk->setEnabled(selected.size() == 1);
    menu.addAction(copyDetails);
    auto copyNames = menu.addAction(tr("Copy package names"));
    menu.addSeparator();
    QMap<QAction *, batch::Action> operations;
    for (auto action : { batch::Action::Launch, batch::Action::ForceStop, batch::Action::Enable, batch::Action::Disable, batch::Action::Uninstall })
        operations.insert(menu.addAction(batch::actionName(action)), action);
    const QPersistentModelIndex anchor(index);
    auto chosen = menu.exec(at);
    if (!anchor.isValid() || owner->isBusy())
        return;
    if (chosen == view)
        inspect(index);
    else if (chosen == exportApk)
        appui::exportApk(this, serial, connections.value(serial), index.data().toString());
    else if (chosen == copyNames)
        copy->click();
    else if (operations.contains(chosen)) {
        QVector<batch::Task> requested;
        // Keep the exact device/package pairs. Never form a Cartesian product from a filtered table.
        for (const auto &row : selected) {
            batch::Task t;
            t.id = owner->m_nextId++;
            t.action = operations.value(chosen);
            t.serial = model.index(row.row(), Serial).data().toString();
            t.target = row.data().toString();
            t.systemApp = model.index(row.row(), Type).data().toString() == types.at(1);
            t.transport = connections.value(t.serial);
            requested.append(t);
        }
        owner->prepare(requested, false);
    }
}

void BatchToolDialog::CatalogPane::fetchIcons()
{
    if (!iconSerial.isEmpty() || !current.isEmpty())
        return;
    const int first = table->rowAt(0);
    for (int i = first; i >= 0 && i < model.rowCount() && table->rowViewportPosition(i) < table->viewport()->height() && iconPackages.size() < 24; ++i) {
        const auto serial = model.index(i, Serial).data().toString();
        const auto pkg = model.index(i, Package).data().toString();
        if ((!iconSerial.isEmpty() && iconSerial != serial) || apps.icons.contains(Apps::iconKey(serial, pkg)))
            continue;
        iconSerial = serial;
        iconPackages << pkg;
    }
    if (!iconSerial.isEmpty())
        iconReader.icons(iconSerial, connections.value(iconSerial), iconPackages);
}

void BatchToolDialog::CatalogPane::selectFirst()
{
    scheduleIcons();
    if (model.rowCount() && !table->selectionModel()->hasSelection())
        table->selectRow(0);
    refreshControls();
}

void BatchToolDialog::CatalogPane::filter()
{
    model.exact.clear();
    model.query = search->text().trimmed();
    model.type = types.value(kind->currentIndex() - 1);
    model.status = states.value(kind->currentIndex() - 3);
    model.update();
    selectFirst();
}

void BatchToolDialog::CatalogPane::next()
{
    current = pending.isEmpty() ? QString() : pending.takeFirst();
    if (!current.isEmpty())
        reader.read(current, connections.value(current));
    selectFirst();
}
