#include "apkpicker.h"
#include "apklibrary.h"
#include "config.h"
#include "toolprompt.h"

#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QTextDocument>
#include <QVBoxLayout>

using batch::ApkLibrary;

namespace
{
    // Keep normal keyboard / accessibility behavior, and make the whole tile clickable.
    class CheckDelegate : public QStyledItemDelegate
    {
    public:
        explicit CheckDelegate(QListView *view) : QStyledItemDelegate(view), m_view(view) {}
        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
        {
            return m_view->gridSize();
        }
        bool editorEvent(QEvent *event, QAbstractItemModel *model, const QStyleOptionViewItem &option, const QModelIndex &index) override
        {
            if (event->type() == QEvent::MouseButtonRelease && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton
                && index.flags().testFlag(Qt::ItemIsEnabled) && index.flags().testFlag(Qt::ItemIsUserCheckable)) {
                const bool checked = index.data(Qt::CheckStateRole).toInt() == Qt::Checked;
                return model->setData(index, checked ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);
            }
            return QStyledItemDelegate::editorEvent(event, model, option, index);
        }
    private:
        QListView *m_view;
    };

    class Choices : public QListWidget
    {
    public:
        Choices()
        {
            setItemDelegate(new CheckDelegate(this));
            setFlow(QListView::LeftToRight);
            setWrapping(true);
            setResizeMode(QListView::Adjust);
            setUniformItemSizes(true);
            setSelectionMode(QAbstractItemView::NoSelection);
            setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
            setTextElideMode(Qt::ElideMiddle);
            setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        }

        void resizeEvent(QResizeEvent *e) override
        {
            QListWidget::resizeEvent(e);
            layoutItems();
        }

        void layoutItems()
        {
            // Keep the column count stable while the vertical scrollbar appears or disappears.
            const int available = qMax(1, width() - frameWidth() * 2 - verticalScrollBar()->sizeHint().width() - 2);
            const int cols = qBound(1, available / qMax(190, fontMetrics().height() * 11), 4);
            const int height = qMax(32, fontMetrics().height() + 13);
            const QSize cell(available / cols, height);
            if (cell != gridSize())
                setGridSize(cell);
            const int rows = qBound(1, (count() + cols - 1) / cols, maxRows);
            if (minimumHeight() != rows * height + 6)
                setFixedHeight(rows * height + 6);
        }
        int maxRows = 3;
    };

    QString displayPath(const QString &path)
    {
        return QDir::toNativeSeparators(path);
    }

    QString menuText(QString text)
    {
        return text.replace('&', "&&");
    }
}

ApkPicker::ApkPicker(QWidget *parent) : QFrame(parent)
{
    setObjectName("apkPicker");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(9, 8, 9, 8);
    layout->setSpacing(6);
    auto *bar = new QHBoxLayout;
    m_source = new QComboBox;
    m_source->setObjectName("apkSource");
    m_source->setAccessibleName(tr("APK source"));
    m_source->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_source->setMinimumContentsLength(7);
    m_source->setMinimumWidth(115);
    bar->addWidget(m_source, 1);
    auto *reload = new QPushButton(tr("Refresh"));
    reload->setObjectName("refreshApks");
    auto *manage = new QPushButton(tr("Manage"));
    manage->setObjectName("manageApks");
    m_menu = new QMenu(manage);
    manage->setMenu(m_menu);
    m_select = new QPushButton(tr("Select all"));
    m_select->setObjectName("selectApks");
    m_add = new QPushButton;
    m_add->setObjectName("addPickedApks");
    for (auto *button : {reload, manage, m_select, m_add})
        bar->addWidget(button);
    layout->addLayout(bar);
    m_choices = new Choices;
    m_choices->setObjectName("apkChoices");
    m_choices->setAccessibleName(tr("Available APKs"));
    layout->addWidget(m_choices);
    m_empty = new QLabel;
    m_empty->setObjectName("apkEmpty");
    m_empty->setWordWrap(true);
    m_empty->setTextFormat(Qt::PlainText);
    layout->addWidget(m_empty);
    connect(m_source, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        Config::getInstance().setBatchUiValue("ApkSource", source());
        populate(true);
    });
    connect(m_menu, &QMenu::aboutToShow, this, &ApkPicker::buildMenu);
    connect(reload, &QPushButton::clicked, this, [this]() {
        emit refreshRequested();
        populate(source().startsWith("dir:") || source().startsWith("group:"));
    });
    connect(m_choices, &QListWidget::itemChanged, this, &ApkPicker::updateSelection);
    connect(m_select, &QPushButton::clicked, this, [this]() {
        const bool all = m_select->property("all").toBool();
        const QSignalBlocker blocker(m_choices);
        for (int i = 0; i < m_choices->count(); ++i) {
            auto *item = m_choices->item(i);
            if (item->flags() & Qt::ItemIsEnabled)
                item->setCheckState(all ? Qt::Unchecked : Qt::Checked);
        }
        updateSelection();
    });
    connect(m_add, &QPushButton::clicked, this, [this]() {
        QStringList picked;
        for (int i = 0; i < m_choices->count(); ++i) {
            auto *item = m_choices->item(i);
            if ((item->flags() & Qt::ItemIsEnabled) && item->checkState() == Qt::Checked)
                picked << item->data(Qt::UserRole).toString();
        }
        addPaths(picked);
    });
}

QString ApkPicker::source() const
{
    return m_source->currentData().toString();
}

void ApkPicker::showSource(const QString &requested)
{
    const QString preferred = requested.isEmpty() ? Config::getInstance().getBatchUiValue("ApkSource").toString() : requested;
    const QSignalBlocker blocker(m_source);
    m_source->clear();
    m_source->addItem(tr("Favorites"), "favorites");
    m_source->addItem(tr("Recent installations"), "history");
    for (const auto &name : ApkLibrary::groups())
        m_source->addItem(tr("Group · %1").arg(name), "group:" + name);
    const auto folders = ApkLibrary::folders();
    for (const auto &folder : folders) {
        const auto name = QDir(folder).dirName();
        const auto path = folders.size() > 1 || name.isEmpty() ? m_source->fontMetrics().elidedText(displayPath(folder), Qt::ElideLeft, 310) : name;
        m_source->addItem(tr("Folder · %1").arg(path), "dir:" + folder);
        m_source->setItemData(m_source->count() - 1, displayPath(folder), Qt::ToolTipRole);
    }
    int index = m_source->findData(preferred);
    if (index < 0)
        index = ApkLibrary::entries("favorites").isEmpty() && !ApkLibrary::entries("history").isEmpty() ? 1 : 0;
    m_source->setCurrentIndex(index);
    if (source() != preferred || !requested.isEmpty())
        Config::getInstance().setBatchUiValue("ApkSource", source());
    populate(true);
}

void ApkPicker::setQueuedPaths(const QStringList &paths)
{
    QSet<QString> queued;
    for (const auto &path : paths)
        queued.insert(ApkLibrary::pathKey(path));
    if (queued == m_queued)
        return;
    m_queued = queued;
    if (!isHidden() && m_source->count())
        populate(false);
}

void ApkPicker::setCompact(bool compact)
{
    auto *choices = static_cast<Choices *>(m_choices);
    choices->maxRows = compact ? 2 : 3;
    choices->layoutItems();
}

void ApkPicker::refresh()
{
    if (!isHidden() && source() == "history")
        populate(false);
}

void ApkPicker::populate(bool selectGroup)
{
    const auto key = source();
    const bool folder = key.startsWith("dir:");
    const bool preset = folder || key.startsWith("group:");
    const auto paths = ApkLibrary::entries(key);
    m_source->setToolTip(Qt::convertFromPlainText(folder ? displayPath(key.mid(4)) : m_source->currentText()));
    const QSignalBlocker blocker(m_choices);
    QSet<QString> checked;
    if (!selectGroup) {
        for (int i = 0; i < m_choices->count(); ++i) {
            const auto *item = m_choices->item(i);
            if ((item->flags() & Qt::ItemIsEnabled) && item->checkState() == Qt::Checked)
                checked.insert(item->data(Qt::UserRole).toString());
        }
    }
    m_choices->clear();
    m_unavailable.clear();
    for (const QString &path : paths) {
        const bool valid = ApkLibrary::available(path);
        const bool queued = m_queued.contains(ApkLibrary::pathKey(path));
        auto label = QFileInfo(path).fileName();
        if (!valid) {
            m_unavailable << path;
            label = tr("Missing · %1").arg(label);
        } else if (queued) {
            label = tr("Added · %1").arg(label);
        }
        auto *item = new QListWidgetItem(label, m_choices);
        item->setData(Qt::UserRole, path);
        item->setToolTip(Qt::convertFromPlainText(displayPath(path)));
        item->setCheckState(valid && (queued || (preset && selectGroup) || checked.contains(path)) ? Qt::Checked : Qt::Unchecked);
        if (!valid || queued)
            item->setFlags(Qt::NoItemFlags);
    }
    m_choices->setVisible(!paths.isEmpty());
    static_cast<Choices *>(m_choices)->layoutItems();
    m_empty->setVisible(paths.isEmpty() || !m_unavailable.isEmpty());
    if (!m_unavailable.isEmpty())
        m_empty->setText(tr("%1 missing. Use Manage to locate the files.").arg(m_unavailable.size()));
    else if (folder)
        m_empty->setText(QFileInfo(key.mid(4)).isDir() ? tr("No APKs in this folder. Refresh after adding files.")
                                                     : tr("Folder unavailable. Use Manage to bind a different folder."));
    else if (key == "history")
        m_empty->setText(tr("Successfully installed APKs will appear here."));
    else
        m_empty->setText(tr("Select files in the queue and click Favorite, or bind a folder under Manage."));
    updateSelection();
}

void ApkPicker::updateSelection()
{
    int checked = 0, total = 0;
    for (int i = 0; i < m_choices->count(); ++i) {
        const auto *item = m_choices->item(i);
        if (item->flags() & Qt::ItemIsEnabled) {
            ++total;
            if (item->checkState() == Qt::Checked)
                ++checked;
        }
    }
    const bool all = total && total == checked;
    m_select->setEnabled(total > 0);
    m_select->setProperty("all", all);
    m_select->setText(all ? tr("Deselect all") : tr("Select all"));
    m_add->setText(tr("Add to list (%1)").arg(checked));
    m_add->setEnabled(checked > 0);
}

void ApkPicker::addPaths(const QStringList &paths)
{
    QStringList ready;
    int missing = 0;
    for (const auto &path : paths) {
        if (!ApkLibrary::available(path))
            ++missing;
        else if (!m_queued.contains(ApkLibrary::pathKey(path)))
            ready << path;
    }
    if (!ready.isEmpty())
        emit addRequested(ready);
    if (missing)
        populate(false);
    emit notice(tr("Added %1 APK(s), %2 already in list, %3 unavailable.").arg(ready.size()).arg(paths.size() - ready.size() - missing).arg(missing));
}

void ApkPicker::addShortcuts(QMenu *menu)
{
    auto addShortcut = [this, menu](const QString &label, const QString &key) {
        auto *action = menu->addAction(menuText(menu->fontMetrics().elidedText(label, Qt::ElideMiddle, 520)));
        action->setToolTip(Qt::convertFromPlainText(label));
        action->setData(key);
        connect(action, &QAction::triggered, this, [this, key]() {
            emit refreshRequested();
            const auto paths = ApkLibrary::entries(key);
            if (source() == key && !isHidden())
                populate(false);
            if (paths.isEmpty())
                emit notice(tr("No readable APKs in this folder."));
            else
                addPaths(paths);
        });
    };
    for (const auto &name : ApkLibrary::groups())
        addShortcut(tr("Group · %1").arg(name), "group:" + name);
    for (const auto &folder : ApkLibrary::folders())
        addShortcut(tr("Folder · %1").arg(displayPath(folder)), "dir:" + folder);
}

void ApkPicker::addFavorites(const QStringList &paths)
{
    if (paths.isEmpty())
        return;
    ApkLibrary::setFavorites(paths + ApkLibrary::entries("favorites"));
    showSource("favorites");
    emit notice(tr("Favorites updated."));
}

void ApkPicker::saveGroup(const QStringList &paths)
{
    if (!paths.isEmpty())
        editList({}, paths);
}

void ApkPicker::editList(const QString &key, QStringList paths)
{
    const bool favorites = key == "favorites";
    const QString previous = key.mid(6);
    QDialog dialog(this);
    dialog.setObjectName("apkGroupEditor");
    dialog.setWindowTitle(favorites ? tr("Edit favorites") : previous.isEmpty() ? tr("Save as group") : tr("Edit installation group"));
    dialog.resize(540, 360);
    auto *layout = new QVBoxLayout(&dialog);
    auto *name = new QLineEdit(previous);
    name->setObjectName("apkGroupName");
    name->setPlaceholderText(tr("Group name"));
    name->setMaxLength(48);
    layout->addWidget(name);
    name->setVisible(!favorites);
    auto *list = new QListWidget;
    list->setObjectName("apkGroupFiles");
    list->setTextElideMode(Qt::ElideMiddle);
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layout->addWidget(list, 1);
    auto *bar = new QHBoxLayout;
    auto *add = new QPushButton(tr("Add files…"));
    auto *remove = new QPushButton(tr("Remove selected"));
    remove->setObjectName("removeGroupFiles");
    bar->addWidget(add);
    bar->addWidget(remove);
    bar->addStretch();
    layout->addLayout(bar);
    auto *warning = new QLabel;
    warning->setWordWrap(true);
    layout->addWidget(warning);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Save)->setText(tr("Save"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Cancel"));
    layout->addWidget(buttons);
    auto reload = [&]() {
        list->clear();
        for (const auto &path : paths) {
            auto *item = new QListWidgetItem(ApkLibrary::available(path) ? displayPath(path) : tr("Missing · %1").arg(displayPath(path)), list);
            item->setToolTip(Qt::convertFromPlainText(displayPath(path)));
        }
    };
    reload();
    connect(add, &QPushButton::clicked, &dialog, [&]() {
        const auto files = QFileDialog::getOpenFileNames(&dialog, tr("Choose APK files"), Config::getInstance().getBatchLastDir(), "APK (*.apk *.APK)");
        paths = ApkLibrary::unique(paths + files);
        reload();
    });
    connect(remove, &QPushButton::clicked, &dialog, [&]() {
        for (int i = list->count() - 1; i >= 0; --i)
            if (list->item(i)->isSelected())
                paths.removeAt(i);
        reload();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]() {
        if (favorites)
            ApkLibrary::setFavorites(paths);
        else if (!ApkLibrary::saveGroup(previous, name->text(), paths)) {
            warning->setText(tr("Choose a unique group name and include at least one APK."));
            return;
        }
        dialog.accept();
    });
    if (dialog.exec() == QDialog::Accepted) {
        showSource(favorites ? key : "group:" + name->text().trimmed());
        emit notice(favorites ? tr("Favorites updated.") : tr("Saved group %1.").arg(name->text().trimmed()));
    }
}

void ApkPicker::chooseFolder(const QString &previous)
{
    const auto path = QFileDialog::getExistingDirectory(this, tr("Bind APK folder"), previous.isEmpty() ? Config::getInstance().getBatchLastDir() : previous);
    if (path.isEmpty())
        return;
    const auto folder = QDir::cleanPath(path);
    ApkLibrary::bindFolder(folder, previous);
    showSource("dir:" + folder);
}

void ApkPicker::locate(const QString &old)
{
    const auto replacement = QFileDialog::getOpenFileName(this, tr("Locate %1").arg(QFileInfo(old).fileName()),
                                                          QFileInfo(old).absolutePath(), "APK (*.apk *.APK)");
    if (replacement.isEmpty())
        return;
    if (!ApkLibrary::available(replacement)) {
        emit notice(tr("The selected APK cannot be read."));
        return;
    }
    ApkLibrary::relocate(old, replacement);
    populate(false);
    emit notice(tr("Updated the file path in favorites, groups and history."));
}

void ApkPicker::buildMenu()
{
    m_menu->clear();
    const auto key = source();
    connect(m_menu->addAction(tr("Bind APK folder…")), &QAction::triggered, this, [this]() { chooseFolder(); });
    connect(m_menu->addAction(tr("Edit favorites…")), &QAction::triggered, this, [this]() {
        editList("favorites", ApkLibrary::entries("favorites"));
    });
    if (key.startsWith("group:")) {
        m_menu->addSeparator();
        auto *edit = m_menu->addAction(tr("Edit group…"));
        edit->setObjectName("editApkGroup");
        connect(edit, &QAction::triggered, this, [this, key]() { editList(key, ApkLibrary::entries(key)); });
        auto *remove = m_menu->addAction(tr("Delete group…"));
        remove->setObjectName("deleteApkGroup");
        connect(remove, &QAction::triggered, this, [this, key]() {
            if (ToolPrompt::show(this, tr("Delete group"), tr("Delete group “%1”? The APK files will be kept.").arg(key.mid(6)), tr("Delete"))
                == ToolPrompt::Primary) {
                ApkLibrary::removeGroup(key.mid(6));
                showSource("favorites");
            }
        });
    } else if (key.startsWith("dir:")) {
        m_menu->addSeparator();
        connect(m_menu->addAction(tr("Change folder…")), &QAction::triggered, this, [this, key]() { chooseFolder(key.mid(4)); });
        connect(m_menu->addAction(tr("Unbind folder")), &QAction::triggered, this, [this, key]() {
            ApkLibrary::unbindFolder(key.mid(4));
            showSource("favorites");
        });
    } else if (key == "history" && m_choices->count()) {
        connect(m_menu->addAction(tr("Clear installation history")), &QAction::triggered, this, [this]() {
            ApkLibrary::setHistory({});
            refresh();
        });
    }
    if (!m_unavailable.isEmpty() && !key.startsWith("dir:")) {
        auto *missing = m_menu->addMenu(tr("Locate missing APK…"));
        missing->setToolTipsVisible(true);
        for (const auto &path : m_unavailable) {
            auto *entry = missing->addAction(menuText(fontMetrics().elidedText(displayPath(path), Qt::ElideMiddle, 450)));
            entry->setToolTip(Qt::convertFromPlainText(displayPath(path)));
            connect(entry, &QAction::triggered, this, [this, path]() { locate(path); });
        }
    }
}
