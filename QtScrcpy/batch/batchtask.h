#pragma once
#include "apkinfo.h"
#include "toolcommand.h"
#include <QDateTime>
#include <QHash>
#include <QQueue>
#include <QSet>

namespace batch
{
    enum class Action
    {
        Push,
        Install,
        Uninstall,
        ClearData,
        ClearCache,
        Settings,
        ReadSetting,
        RestoreSetting,
        Launch,
        ForceStop,
        CheckApk,
        Enable,
        Disable,
        Upload,
        Download,
        Rename,
        Remove,
        MakeDirectory
    };
    enum class State
    {
        Waiting,
        Running,
        Success,
        Failed,
        Canceled,
        Uncertain,
        Skipped
    };

    struct Task
    {
        quint64 id = 0;
        Action action = Action::Push;
        QString serial;
        QString target;
        QString directory;
        QStringList flags;
        bool keepData = false;
        bool systemApp = false;
        bool smartInstall = false;
        ApkInfo apk;
        QString settingValue;
        QString expectedSetting;
        QString transport;
        QString fileStamp;
        bool folder = false;
        bool isFileJob() const
        {
            return action == Action::Upload || action == Action::Download || action == Action::Rename || action == Action::Remove
                   || action == Action::MakeDirectory;
        }
        bool isSetting() const
        {
            return action == Action::Settings || action == Action::ReadSetting || action == Action::RestoreSetting;
        }

        QString options() const;
        bool needsConfirmation() const;
        QString validationError() const;
    };

    struct SettingReport
    {
        QString before, current;
        QString autoTime, offset;
        bool known = false;
        bool attempted = false;
        bool verified = false;
    };

    QString settingDisplay(const QString &value);

    struct Attempt
    {
        Task task;
        QDateTime start;
        QDateTime end;
        State state = State::Waiting;
        QString detail;
        QString output;
    };

    QString actionName(Action action);
    QString stateName(State state);
    QString friendlyError(const QString &raw);

    class FileJob;
    class Executor : public QObject
    {
        Q_OBJECT
    public:
        Executor(const Task &task, QObject *parent);
        void start();
        void cancel();
        const Task &task() const
        {
            return m_task;
        }
        const SettingReport &settingReport() const
        {
            return m_report;
        }

    signals:
        void finished(batch::State state, const QString &detail, const QString &output, bool unavailable, bool missing);
        void transferred(quint64 id, qint64 bytes, qint64 total, int filesDone, int filesTotal);

    private:
        enum class Step
        {
            Read,
            Write,
            Verify
        };
        void runSetting(Step step);
        SettingReport m_report;
        void execute(bool preparing);
        void checkVersion(bool verifying);
        Task m_task;
        ToolCommand *m_process = nullptr;
        FileJob *m_file = nullptr;
        bool m_cancel = false;
    };

    class Scheduler : public QObject
    {
        Q_OBJECT
    public:
        explicit Scheduler(QObject *parent = nullptr);
        void start(const QVector<Task> &tasks, int parallel);
        void cancel();
        bool busy() const
        {
            return m_running;
        }
        bool canceling() const
        {
            return m_running && m_cancel;
        }
        int pending(const QString &serial) const;
        int count(State state) const
        {
            return m_counts.value(int(state));
        }
        int done() const
        {
            return m_done;
        }
        int total() const
        {
            return m_total;
        }
    signals:
        void dispatched(const batch::Task &task);
        void transferred(quint64 id, qint64 bytes, qint64 total, int filesDone, int filesTotal);
        void settingObserved(const batch::Task &task, const batch::SettingReport &report);
        void settled(quint64 id, batch::State state, const QString &detail, const QString &output);
        void progress();
        void finished();

    private:
        void pump();
        void settle(const Task &task, State state, const QString &detail, const QString &output = {});
        void skip(const QString &serial, State state, const QString &detail);
        QHash<QString, QQueue<Task>> m_queues;
        QQueue<QString> m_ready;
        QHash<QString, Executor *> m_active;
        QHash<int, int> m_counts;
        int m_limit = 1;
        int m_total = 0;
        int m_done = 0;
        bool m_running = false;
        bool m_cancel = false;
    };
} // namespace batch
