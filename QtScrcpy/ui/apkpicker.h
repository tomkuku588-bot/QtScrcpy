#pragma once

#include <QFrame>
#include <QSet>

class QComboBox;
class QListWidget;
class QPushButton;
class QLabel;
class QMenu;

class ApkPicker : public QFrame
{
    Q_OBJECT
public:
    explicit ApkPicker(QWidget *parent = nullptr);
    void showSource(const QString &source = {});
    void setQueuedPaths(const QStringList &paths);
    void setCompact(bool compact);
    void addFavorites(const QStringList &paths);
    void saveGroup(const QStringList &paths);
    void addShortcuts(QMenu *menu);
    void refresh();

signals:
    void addRequested(const QStringList &paths);
    void refreshRequested();
    void notice(const QString &message);

private:
    QString source() const;
    void populate(bool selectGroup);
    void updateSelection();
    void buildMenu();
    void editList(const QString &key, QStringList paths);
    void chooseFolder(const QString &previous = {});
    void locate(const QString &old);
    void addPaths(const QStringList &paths);
    QComboBox *m_source;
    QListWidget *m_choices;
    QLabel *m_empty;
    QPushButton *m_select;
    QPushButton *m_add;
    QMenu *m_menu;
    QSet<QString> m_queued;
    QStringList m_unavailable;
};
