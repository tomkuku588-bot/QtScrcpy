#include "apkexport.h"
#include "batchtask.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QtEndian>

namespace batch
{
    namespace
    {
        QString text(const char *s)
        {
            return QCoreApplication::translate("BatchToolDialog", s);
        }

        bool completeArchive(QFile &file)
        {
            // A canceled transfer can leave a file with a valid ZIP header and a missing directory.
            if (!file.open(QIODevice::ReadOnly) || file.size() < 22 || file.read(4) != QByteArray("PK\x03\x04", 4))
                return false;
            const auto length = qMin<qint64>(file.size(), 65535 + 22);
            if (!file.seek(file.size() - length))
                return false;
            const auto tail = file.read(length);
            if (tail.size() != length)
                return false;
            for (int pos = int(tail.size()) - 22; pos >= 0; --pos) {
                const auto eocd = tail.constData() + pos;
                if (qFromLittleEndian<quint32>(eocd) == 0x06054b50u && pos + 22 + qFromLittleEndian<quint16>(eocd + 20) == tail.size())
                    return true;
            }
            return false;
        }
    } // namespace

    ApkExport::~ApkExport()
    {
        if (m_command)
            m_command->disconnect(this);
        delete m_command; // stop any active pull before its temporary directory is removed
    }

    QStringList ApkExport::paths(const QString &output)
    {
        QStringList result;
        static const QRegularExpression apk(
            "\\Apackage:(/(?:data/app|system|vendor|product|system_ext|oem|odm|mnt/expand|apex|preload)/[^\\r\\n\\x00]+\\.apk)\\z");
        for (const auto &line : output.split('\n', Qt::SkipEmptyParts)) {
            const auto path = apk.match(line.trimmed()).captured(1);
            if (path.isEmpty() || path.contains("/../") || path.contains('\\') || result.contains(path) || result.size() >= 512)
                return {};
            result << path;
        }
        return result;
    }

    void ApkExport::start(const QString &serial, const QString &transport, const QString &package, const QString &directory)
    {
        if (m_command)
            return;
        static const QRegularExpression valid("\\A[A-Za-z][A-Za-z0-9_.]{0,254}\\z");
        if (serial.isEmpty() || !valid.match(package).hasMatch() || directory.isEmpty() || !QDir(directory).exists()) {
            finish(text("Invalid export location or package"));
            return;
        }
        m_serial = serial;
        m_transport = transport;
        m_part = 0;
        m_stage.reset(new QTemporaryDir(QDir(directory).filePath(".qtscrcpy-XXXXXX")));
        if (!m_stage->isValid()) {
            finish(m_stage->errorString());
            return;
        }
        const QString name = package.left(112) + "-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz");
        m_folder = QDir(directory).absoluteFilePath(name);
        auto cmd = new ToolCommand(this);
        m_command = cmd;
        connect(cmd, &ToolCommand::completed, this, [this, cmd](ToolCommand::Outcome outcome) {
            m_command = nullptr;
            cmd->deleteLater();
            m_paths = paths(cmd->output());
            if (outcome != ToolCommand::Success || m_paths.isEmpty() || cmd->truncated()) {
                finish(outcome == ToolCommand::Canceled ? text("Canceled") : text("Unable to locate APK files") + " " + friendlyError(cmd->error()).left(180));
                return;
            }
            pull();
        });
        cmd->startOnDevice(serial, transport, { "shell", "pm", "path", "--user", "0", package }, 20000);
    }

    void ApkExport::pull()
    {
        const auto name = m_part ? QStringLiteral("split-%1.apk").arg(m_part, 3, 10, QChar('0')) : QStringLiteral("base.apk");
        const auto local = m_stage->filePath(name);
        auto cmd = new ToolCommand(this);
        m_command = cmd;
        connect(cmd, &ToolCommand::completed, this, [this, cmd, local](ToolCommand::Outcome outcome) {
            m_command = nullptr;
            cmd->deleteLater();
            QFile file(local);
            if (outcome != ToolCommand::Success || !completeArchive(file)) {
                file.close();
                const auto reason
                    = outcome == ToolCommand::Timeout ? text("Timed out") : text("Cannot read the complete APK. Check the connection and free space.");
                finish(
                    outcome == ToolCommand::Canceled ? text("Canceled")
                                                     : text("APK export failed") + " · " + reason + " " + friendlyError(cmd->error()).right(180));
                return;
            }
            file.close();
            if (++m_part < m_paths.size()) {
                pull();
                return;
            }
            // Only publish the completed directory. Existing exports are never replaced.
            if (!QDir().rename(m_stage->path(), m_folder)) {
                finish(text("Unable to save APK directory"));
                return;
            }
            m_stage->setAutoRemove(false);
            finish({});
        });
        cmd->startOnDevice(m_serial, m_transport, { "pull", m_paths[m_part], local }, 600000);
        emit progress(m_part + 1, m_paths.size());
    }
    void ApkExport::cancel()
    {
        if (m_command)
            m_command->cancel();
    }
    void ApkExport::finish(const QString &error)
    {
        m_stage.reset();
        emit finished(error.isEmpty() ? m_folder : QString(), error);
    }
} // namespace batch
