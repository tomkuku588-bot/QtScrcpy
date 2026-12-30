#pragma once
#include "batchtask.h"
#include <QDirIterator>
#include <QTemporaryDir>
#include <memory>

namespace batch
{
    struct FileEntry
    {
        QString name, stamp;
        qint64 size = 0;
        qint64 modified = 0;
        bool directory = false;
        bool regular = false;
    };

    namespace files
    {
        bool validName(const QString &name);
        bool validPath(const QString &path);
        bool localName(const QString &name);
        QString join(const QString &directory, const QString &name);
        QString localStamp(const QFileInfo &info);
        QString listCommand(const QString &path, bool recursive = false);
        bool parseList(const QByteArray &data, QVector<FileEntry> &entries, bool recursive = false);
        QString validate(const Task &task);
    } // namespace files

    class FileJob final : public QObject
    {
        Q_OBJECT
    public:
        FileJob(const Task &task, QObject *parent);
        void start();
        void cancel();
    signals:
        void finished(batch::State state, const QString &detail, const QString &output, bool offline, bool missing);
        void transferred(quint64 id, qint64 bytes, qint64 total, int filesDone, int filesTotal);

    private:
        enum Step
        {
            Inspect,
            Prepare,
            CreateDirs,
            Copy,
            Verify,
            Publish,
            Change,
            Cleanup
        };
        void scan();
        void prepare();
        void createDirs();
        void copyNext();
        void verifyNext();
        void publish();
        void run(Step step, const QStringList &args, int timeout = 30000);
        void complete(ToolCommand::Outcome outcome);
        void progress();
        void finish(State state, const QString &message, const QString &output = {});
        QString source() const;
        QString destination() const;
        Task m_task;
        const bool m_upload;
        QVector<FileEntry> m_files;
        QStringList m_dirs;
        std::unique_ptr<QDirIterator> m_iterator;
        std::unique_ptr<QTemporaryDir> m_local;
        QString m_stage;
        QString m_work;
        ToolCommand *m_cmd = nullptr, *m_probe = nullptr;
        QTimer m_tick;
        Step m_step = Inspect;
        int m_index = 0, m_dir = 0, m_verified = 0;
        qint64 m_done = 0, m_total = 0;
        bool m_cancel = false, m_ownsStage = false, m_ended = false;
        State m_result = State::Failed;
        QString m_message, m_output;
        bool m_offline = false, m_missing = false;
    };
} // namespace batch
