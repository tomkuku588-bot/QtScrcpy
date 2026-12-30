#include "batchresultmodel.h"
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLocale>

namespace batch
{
    QString Record::description() const
    {
        QString text = task.serial + "  " + actionName(task.action) + "\n" + task.target + "\n" + detail;
        int number = 0;
        for (const auto &a : history) {
            text += QString("\n\n#%1  %2  %3  %4\n%5").arg(++number).arg(a.start.toString(Qt::ISODate), stateName(a.state), a.task.options(), a.detail);
            if (!a.output.isEmpty() && a.output != a.detail)
                text += "\n" + a.output;
        }
        return text;
    }

    ResultModel::ResultModel(QObject *parent) : QAbstractTableModel(parent) {}

    int ResultModel::rowCount(const QModelIndex &parent) const
    {
        return parent.isValid() ? 0 : int(m_rows.size());
    }
    int ResultModel::columnCount(const QModelIndex &parent) const
    {
        return parent.isValid() ? 0 : 6;
    }

    QVariant ResultModel::headerData(int column, Qt::Orientation orientation, int role) const
    {
        static const char *headers[] = { "Device", "File / Target", "Action", "Status", "Detail", "Tries" };
        if (role == Qt::DisplayRole && orientation == Qt::Horizontal && column >= 0 && column < 6)
            return QCoreApplication::translate("BatchToolDialog", headers[column]);
        return {};
    }

    QVariant ResultModel::data(const QModelIndex &idx, int role) const
    {
        if (!idx.isValid())
            return {};
        const auto &r = m_rows.at(idx.row());
        if (role == Qt::UserRole)
            return QVariant::fromValue(r.task.id);
        if (role == Qt::ToolTipRole)
            return r.task.serial + "\n" + r.task.target + "\n" + r.detail;
        if (role == Qt::ForegroundRole && idx.column() == 3) {
            if (r.state == State::Failed)
                return QColor("#f37d71");
            if (r.state == State::Success)
                return QColor("#55cf9c");
            if (r.state == State::Uncertain)
                return QColor("#f4bc75");
        }
        const bool localTarget = r.task.action == Action::Push || r.task.action == Action::Install || r.task.action == Action::CheckApk;
        if (role == ExportRole && idx.column() == 1)
            return localTarget ? QDir::toNativeSeparators(r.task.target) : r.task.target;
        if (role == ExportRole && idx.column() == 4 && !r.history.isEmpty()) {
            const auto &last = r.history.last();
            if (last.state == r.state && !last.output.isEmpty() && last.output != r.detail)
                return r.detail + "\n" + last.output;
        }
        if (role != Qt::DisplayRole)
            return {};
        switch (idx.column()) {
        case 0:
            return r.task.serial;
        case 1:
            return localTarget ? QFileInfo(r.task.target).fileName() : r.task.target;
        case 2:
            return actionName(r.task.action);
        case 3:
            return stateName(r.state);
        case 4:
            return r.detail.simplified().left(300);
        case 5:
            return int(r.history.size());
        }
        return {};
    }

    void ResultModel::resetTasks(const QVector<Task> &tasks)
    {
        beginResetModel();
        m_rows.clear();
        m_lookup.clear();
        m_rows.reserve(tasks.size());
        for (const auto &t : tasks) {
            Record r;
            r.task = t;
            m_lookup.insert(t.id, m_rows.size());
            m_rows.append(r);
        }
        endResetModel();
    }

    void ResultModel::changed(int row)
    {
        emit dataChanged(index(row, 0), index(row, 5));
    }

    void ResultModel::retry(const Task &task)
    {
        const int row = rowFor(task.id);
        if (row < 0)
            return;
        auto &r = m_rows[row];
        r.task = task;
        r.state = State::Waiting;
        r.detail.clear();
        changed(row);
    }

    void ResultModel::dispatch(const Task &task)
    {
        const int row = rowFor(task.id);
        if (row < 0)
            return;
        auto &r = m_rows[row];
        r.state = State::Running;
        Attempt a;
        a.task = task;
        a.start = QDateTime::currentDateTime();
        a.state = State::Running;
        r.history.append(a);
        changed(row);
    }

    void ResultModel::transferProgress(quint64 id, qint64 bytes, qint64 total, int filesDone, int filesTotal)
    {
        const int row = rowFor(id);
        if (row < 0 || m_rows[row].state != State::Running)
            return;
        const auto percent = total ? int(100.0 * bytes / total) : filesDone == filesTotal ? 100 : 0;
        m_rows[row].detail = QString("%1%  ·  %2 / %3  ·  %4/%5")
                                 .arg(percent)
                                 .arg(QLocale().formattedDataSize(bytes), QLocale().formattedDataSize(total))
                                 .arg(filesDone)
                                 .arg(filesTotal);
        emit dataChanged(index(row, 4), index(row, 4));
    }

    void ResultModel::settle(quint64 id, State state, const QString &detail, const QString &output)
    {
        const int row = rowFor(id);
        if (row < 0)
            return;
        auto &r = m_rows[row];
        if (r.state == State::Running) {
            Attempt &a = r.history.last();
            a.end = QDateTime::currentDateTime();
            a.state = state;
            a.detail = detail;
            a.output = output.size() > 8192 ? ToolCommand::tr("[Output truncated]\n") + output.right(8192) : output;
        }
        r.state = state;
        r.detail = detail;
        changed(row);
    }

    void ResultModel::skipped(quint64 id, const QString &reason)
    {
        const int row = rowFor(id);
        if (row < 0)
            return;
        auto &r = m_rows[row];
        if (!r.detail.contains(reason))
            r.detail += " · " + reason;
        changed(row);
    }

    ResultFilter::ResultFilter(ResultModel *model) : QSortFilterProxyModel(model), m_model(model)
    {
        setSourceModel(model);
    }

    void ResultFilter::filter(int state, const QString &serial)
    {
        m_state = state;
        m_serial = serial;
        invalidateFilter();
    }

    bool ResultFilter::filterAcceptsRow(int row, const QModelIndex &) const
    {
        const auto &r = m_model->record(row);
        return (m_state < 0 || int(r.state) == m_state) && (m_serial.isEmpty() || m_serial == r.task.serial);
    }
} // namespace batch
