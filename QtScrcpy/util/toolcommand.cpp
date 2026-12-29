#include "toolcommand.h"
#include "config.h"
#include <QCoreApplication>
#include <QFileInfo>

namespace
{
    // Match the core's lookup order without going through its plaintext debug log.
    QString adbPath()
    {
        QStringList choices;
        choices << QString::fromLocal8Bit(qgetenv("QTSCRCPY_ADB_PATH")) << Config::getInstance().getAdbPath()
#ifdef Q_OS_WIN
                << QCoreApplication::applicationDirPath() + "/adb.exe";
#else
                << QCoreApplication::applicationDirPath() + "/adb";
#endif
        for (const QString &path : choices) {
            if (!path.isEmpty() && QFileInfo(path).isFile())
                return path;
        }
        return {};
    }
} // namespace

ToolCommand::ToolCommand(QObject *parent) : QObject(parent)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this]() { stop(Timeout); });
    connect(&m_process, &QProcess::started, this, [this]() {
        m_started = true;
        if (m_stopReason != Success)
            m_process.kill();
    });
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &ToolCommand::drain);
    connect(&m_process, &QProcess::readyReadStandardError, this, &ToolCommand::drain);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        // A crash also emits finished. Only FailedToStart has no finished signal.
        if (e == QProcess::FailedToStart)
            finish(NotStarted);
    });
    connect(&m_process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, [this](int code, QProcess::ExitStatus status) {
        drain();
        finish(status == QProcess::CrashExit ? Crashed : (code == 0 ? Success : Failure));
    });
}

ToolCommand::~ToolCommand()
{
    m_process.disconnect(this);
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(1000);
    }
}

void ToolCommand::start(const QString &serial, QStringList args, int timeoutMs, const QByteArray &input)
{
    if (!serial.isEmpty())
        args = QStringList{ "-s", serial } + args;
    const QString program = adbPath();
    if (program.isEmpty()) {
        QTimer::singleShot(0, this, [this]() { finish(NotStarted); });
        return;
    }
    m_timer.start(timeoutMs);
    m_process.start(program, args);
    if (!input.isEmpty() && m_process.state() != QProcess::NotRunning)
        m_process.write(input);
    m_process.closeWriteChannel();
}

void ToolCommand::startOnDevice(const QString &serial, const QString &transport, const QStringList &args, int timeoutMs, const QByteArray &input)
{
    if (!transport.isEmpty())
        start({}, QStringList{ "-t", transport } + args, timeoutMs, input);
    else
        start(serial, args, timeoutMs, input);
}

void ToolCommand::cancel()
{
    stop(Canceled);
}

void ToolCommand::stop(Outcome reason)
{
    if (m_done || m_stopReason != Success)
        return;
    m_stopReason = reason;
    if (m_process.state() == QProcess::NotRunning) {
        finish(reason);
    } else {
        m_process.kill();
    }
}

void ToolCommand::finish(Outcome result)
{
    if (m_done)
        return;
    m_done = true;
    m_timer.stop();
    emit completed(m_stopReason == Success ? result : m_stopReason);
}

void ToolCommand::drain()
{
    auto append = [this](QByteArray &buffer, const QByteArray &data) {
        const int limit = m_limit;
        buffer += data;
        if (buffer.size() > limit) {
            buffer.remove(0, buffer.size() - limit);
            m_truncated = true;
        }
    };
    append(m_out, m_process.readAllStandardOutput());
    append(m_err, m_process.readAllStandardError());
}

QString ToolCommand::output() const
{
    return QString::fromUtf8(m_out).trimmed();
}
QString ToolCommand::error() const
{
    return QString::fromUtf8(m_err).trimmed();
}

QString ToolCommand::detail() const
{
    return (m_truncated ? tr("[Output truncated]\n") : QString()) + (output() + '\n' + error()).trimmed();
}

QString ToolCommand::quoted(QString value)
{
    // adb shell joins arguments into a remote command. Quote for that shell too.
    return "'" + value.replace("'", "'\\''") + "'";
}
