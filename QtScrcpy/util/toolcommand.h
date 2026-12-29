#pragma once

#include <QProcess>
#include <QTimer>

// Single-use ADB invocation for the tool windows. No argument or output logging.
// Each command emits completed once, including failed starts and killed processes.
class ToolCommand : public QObject
{
    Q_OBJECT
public:
    enum Outcome
    {
        Success,
        Failure,
        NotStarted,
        Timeout,
        Canceled,
        Crashed
    };
    explicit ToolCommand(QObject *parent);
    ~ToolCommand() override;
    void start(const QString &serial, QStringList args, int timeoutMs, const QByteArray &input = {});
    void startOnDevice(const QString &serial, const QString &transport, const QStringList &args, int timeoutMs, const QByteArray &input = {});
    void setOutputLimit(int bytes) { m_limit = qMax(1, bytes); }
    void cancel();
    QString output() const;
    QByteArray standardOutput() const
    {
        return m_out;
    }
    bool truncated() const
    {
        return m_truncated;
    }
    QString error() const;
    QString detail() const;
    bool started() const
    {
        return m_started;
    }
    static QString quoted(QString value);

signals:
    void completed(ToolCommand::Outcome result);

private:
    void stop(Outcome reason);
    void finish(Outcome result);
    void drain();

    QProcess m_process;
    QTimer m_timer;
    QByteArray m_out;
    QByteArray m_err;
    Outcome m_stopReason = Success;
    bool m_started = false;
    bool m_done = false;
    bool m_truncated = false;
    int m_limit = 256 * 1024;
};
