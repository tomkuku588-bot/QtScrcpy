#include "batchtask.h"

#include <QCoreApplication>
#include <QRegularExpression>

namespace batch
{
    namespace
    {
        QString text(const char *source)
        {
            return QCoreApplication::translate("BatchToolDialog", source);
        }

        bool readValue(const ToolCommand &cmd, bool ntp, qint64 started, SettingReport &report)
        {
            // Preserve empty values and spaces. A missing reply is not an unset key.
            auto bytes = cmd.standardOutput();
            if (cmd.truncated() || bytes.isEmpty())
                return false;
            if (bytes.endsWith('\n'))
                bytes.chop(1);
            if (bytes.endsWith('\r'))
                bytes.chop(1);
            if (ntp) {
                const int pos = bytes.lastIndexOf("\n__clock__=");
                if (pos < 0)
                    return false;
                const auto info = bytes.mid(pos + 11).split(',');
                bytes.truncate(pos);
                if (bytes.endsWith('\r'))
                    bytes.chop(1);
                if (info.value(0) == "1" || info.value(0) == "0")
                    report.autoTime = info.value(0) == "1" ? text("Enabled") : text("Disabled");
                bool ok = false;
                const auto seconds = info.value(1).toLongLong(&ok);
                const auto now = QDateTime::currentMSecsSinceEpoch();
                if (ok && seconds > 0 && now - started < 5000) {
                    const qint64 delta = seconds - (now + started) / 2000;
                    report.offset = (delta > 0 ? "+" : "") + QString::number(delta) + " s";
                }
            }
            const auto value = QString::fromUtf8(bytes);
            static const QRegularExpression control("[\\x00-\\x1f\\x7f]");
            if (value.size() > 4096 || value.toUtf8() != bytes || control.match(value).hasMatch())
                return false;
            report.current = value;
            report.known = true;
            return true;
        }
    } // namespace

    QString settingDisplay(const QString &value)
    {
        if (value == "null")
            return text("Not set");
        return value.isEmpty() ? text("Empty string") : value;
    }

    void Executor::runSetting(Step step)
    {
        const bool writing = step == Step::Write;
        const bool remove = writing && m_task.action == Action::RestoreSetting && m_task.settingValue == "null";
        const bool ntp = !writing && m_task.target == "global/ntp_server";
        const QString ns = m_task.target.section('/', 0, 0);
        const QString key = m_task.target.section('/', 1);
        QStringList args{ "shell", "settings", writing ? (remove ? "delete" : "put") : "get", ns, key };
        if (writing && !remove)
            args << ToolCommand::quoted(m_task.settingValue);
        if (ntp) {
            // Optional clock metadata is independent of the outcome of settings get.
            args << "&& echo \"__clock__=$(settings get global auto_time 2>/dev/null),$(date +%s 2>/dev/null)\"";
        }
        auto cmd = new ToolCommand(this);
        m_process = cmd;
        const auto started = QDateTime::currentMSecsSinceEpoch();
        connect(cmd, &ToolCommand::completed, this, [this, cmd, step, ntp, started](ToolCommand::Outcome result) {
            m_process = nullptr;
            cmd->deleteLater();
            const bool writing = step == Step::Write;
            const bool verifying = step == Step::Verify;
            const bool restoring = m_task.action == Action::RestoreSetting;
            const auto raw = cmd->detail();
            static const QRegularExpression offline(
                "device (offline|unauthorized|'.*' not found)|no devices|connection reset|error: closed", QRegularExpression::CaseInsensitiveOption);
            static const QRegularExpression error(
                "(^|\\n)\\s*(?:adb: |failure\\b|failed\\b|error[: ]|exception\\b|java\\.lang\\.|usage:|bad arguments|unknown (?:command|option))|permission "
                "denied|SecurityException",
                QRegularExpression::CaseInsensitiveOption);
            const bool disconnected = offline.match(raw).hasMatch();
            const bool canceled = m_cancel || result == ToolCommand::Canceled;
            const bool interrupted = canceled || result == ToolCommand::Timeout || result == ToolCommand::Crashed || disconnected;
            const bool failed = result != ToolCommand::Success || error.match(raw).hasMatch() || !cmd->error().isEmpty();
            if (writing && cmd->started() && (interrupted || !failed)) {
                m_report.attempted = true;
                m_report.known = false;
            }
            if (failed || interrupted) {
                const bool unknown = verifying || m_report.attempted;
                const auto state = unknown ? State::Uncertain : canceled ? State::Canceled : State::Failed;
                const QString reason = canceled                            ? text("Canceled")
                                       : disconnected                      ? text("Device disconnected or unauthorized")
                                       : result == ToolCommand::Timeout    ? text("Timed out")
                                       : result == ToolCommand::NotStarted ? text("Cannot start ADB. Check its path.")
                                       : raw.isEmpty()                     ? text("Command failed")
                                                                           : friendlyError(raw);
                const auto stage = verifying ? text("Read-back failed") : writing ? text("Write failed") : text("Read failed");
                emit finished(state, stage + " · " + reason.left(150), raw, disconnected, result == ToolCommand::NotStarted);
                return;
            }
            if (writing) {
                runSetting(Step::Verify);
                return;
            }
            if (!readValue(*cmd, ntp, started, m_report)) {
                emit finished(verifying ? State::Uncertain : State::Failed, text("Invalid setting response"), {}, false, false);
                return;
            }
            const auto value = settingDisplay(m_report.current);
            if (verifying) {
                m_report.verified = m_report.current == m_task.settingValue;
                const auto message = m_report.verified ? text("Verified") : text("Read-back mismatch");
                emit finished(
                    m_report.verified ? State::Success : State::Failed, message + " · " + settingDisplay(m_report.before) + " → " + value, {}, false, false);
                return;
            }
            m_report.before = m_report.current;
            if (m_task.action == Action::ReadSetting) {
                emit finished(State::Success, value, {}, false, false);
                return;
            }
            if (m_report.current == m_task.settingValue) {
                m_report.verified = true;
                emit finished(State::Success, text("Already matches") + " · " + value, {}, false, false);
                return;
            }
            if (restoring && m_report.current != m_task.expectedSetting) {
                emit finished(State::Failed, text("Device value changed. Restore skipped.") + " · " + value, {}, false, false);
                return;
            }
            runSetting(Step::Write);
        });
        // Keep all stages on the same ADB transport even if a new device takes the address.
        cmd->startOnDevice(m_task.serial, m_task.transport, args, 15000);
    }
} // namespace batch
