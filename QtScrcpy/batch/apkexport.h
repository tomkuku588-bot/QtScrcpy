#pragma once
#include "toolcommand.h"
#include <QTemporaryDir>

namespace batch
{
    class ApkExport : public QObject
    {
        Q_OBJECT
    public:
        explicit ApkExport(QObject *parent = nullptr) : QObject(parent) {}
        ~ApkExport() override;
        void start(const QString &serial, const QString &transport, const QString &package, const QString &directory);
        void cancel();
        static QStringList paths(const QString &output);
    signals:
        void progress(int part, int count);
        void finished(const QString &folder, const QString &error);

    private:
        void pull();
        void finish(const QString &error);
        QString m_serial, m_transport, m_folder;
        QStringList m_paths;
        QScopedPointer<QTemporaryDir> m_stage;
        ToolCommand *m_command = nullptr;
        int m_part = 0;
    };
} // namespace batch
