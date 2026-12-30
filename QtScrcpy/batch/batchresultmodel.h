#pragma once
#include "batchtask.h"
#include <QAbstractTableModel>
#include <QSortFilterProxyModel>

namespace batch
{
    struct Record
    {
        Task task;
        State state = State::Waiting;
        QString detail;
        QVector<Attempt> history;
        QString description() const;
    };

    class ResultModel : public QAbstractTableModel
    {
    public:
        enum
        {
            ExportRole = Qt::UserRole + 1
        };
        explicit ResultModel(QObject *parent);
        int rowCount(const QModelIndex &parent = {}) const override;
        int columnCount(const QModelIndex &parent = {}) const override;
        QVariant data(const QModelIndex &idx, int role = Qt::DisplayRole) const override;
        QVariant headerData(int column, Qt::Orientation orientation, int role) const override;
        const Record &record(int row) const
        {
            return m_rows.at(row);
        }
        int rowFor(quint64 id) const
        {
            return m_lookup.value(id, -1);
        }
        void resetTasks(const QVector<Task> &tasks);
        void retry(const Task &task);
        void dispatch(const Task &task);
        void transferProgress(quint64 id, qint64 bytes, qint64 total, int filesDone, int filesTotal);
        void settle(quint64 id, State state, const QString &detail, const QString &output);
        void skipped(quint64 id, const QString &reason);

    private:
        QVector<Record> m_rows;
        QHash<quint64, int> m_lookup;
        void changed(int row);
    };

    class ResultFilter : public QSortFilterProxyModel
    {
    public:
        explicit ResultFilter(ResultModel *source);
        void filter(int state, const QString &serial);

    protected:
        bool filterAcceptsRow(int row, const QModelIndex &parent) const override;

    private:
        int m_state = -1;
        QString m_serial;
        ResultModel *m_model;
    };
} // namespace batch
