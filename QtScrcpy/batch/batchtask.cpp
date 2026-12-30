#include "batchtask.h"
#include "filetransfer.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QRegularExpression>

namespace batch
{
    namespace
    {
        QString batchText(const char *text)
        {
            return QCoreApplication::translate("BatchToolDialog", text);
        }
    } // namespace

    QString actionName(Action action)
    {
        switch (action) {
        case Action::Push:
            return batchText("Push");
        case Action::Upload:
            return batchText("Upload");
        case Action::Download:
            return batchText("Download");
        case Action::Remove:
            return batchText("Delete from device");
        case Action::Rename:
            return batchText("Rename on device");
        case Action::MakeDirectory:
            return batchText("New folder");
        case Action::Install:
            return batchText("Install");
        case Action::CheckApk:
            return batchText("Check APK versions");
        case Action::Launch:
            return batchText("Launch app");
        case Action::ForceStop:
            return batchText("Force stop");
        case Action::Enable:
            return batchText("Enable app");
        case Action::Disable:
            return batchText("Disable app");
        case Action::Uninstall:
            return batchText("Uninstall");
        case Action::ClearData:
            return batchText("Clear Data");
        case Action::ClearCache:
            return batchText("Clear Cache");
        case Action::Settings:
            return batchText("Apply differences");
        case Action::ReadSetting:
            return batchText("Read current values");
        case Action::RestoreSetting:
            return batchText("Restore originals");
        }
        return {};
    }

    QString stateName(State state)
    {
        switch (state) {
        case State::Waiting:
            return batchText("Waiting");
        case State::Running:
            return batchText("Running");
        case State::Success:
            return batchText("Success");
        case State::Failed:
            return batchText("Failed");
        case State::Canceled:
            return batchText("Canceled");
        case State::Uncertain:
            return batchText("Verify on device");
        case State::Skipped:
            return batchText("Skipped");
        }
        return {};
    }

    QString Task::options() const
    {
        switch (action) {
        case Action::Push:
            return directory;
        case Action::Upload:
        case Action::Download:
        case Action::Rename:
            return "→ " + directory;
        case Action::Install:
            if (smartInstall)
                return batchText("Smart install") + " · " + apk.description() + " " + flags.join(' ');
            return flags.isEmpty() ? batchText("Default") : flags.join(' ');
        case Action::CheckApk:
            return apk.description();
        case Action::Uninstall:
            return keepData ? batchText("Keep data") : batchText("Remove data");
        case Action::Settings:
            return settingValue;
        case Action::RestoreSetting:
            return expectedSetting + " → " + settingDisplay(settingValue);
        default:
            return {};
        }
    }

    bool Task::needsConfirmation() const
    {
        if (isFileJob())
            return action == Action::Remove || action == Action::Rename || action == Action::Upload;
        if (action == Action::Install)
            return flags.contains("-d") || flags.contains("-g");
        return action != Action::Push && action != Action::CheckApk && action != Action::ReadSetting;
    }

    QString Task::validationError() const
    {
        static const QRegularExpression control("[\\x00-\\x1f\\x7f]");
        if (control.match(target).hasMatch() || target.isEmpty())
            return batchText("Invalid target");
        if (isFileJob())
            return files::validate(*this);
        if (action == Action::Push || action == Action::Install || action == Action::CheckApk) {
            const QFileInfo f(target);
            if (!f.exists() || !f.isReadable())
                return batchText("File not found or unreadable");
            if (action != Action::Push && (!f.isFile() || f.suffix().toLower() != "apk"))
                return batchText("Invalid APK");
            if (smartInstall || action == Action::CheckApk) {
                static const QRegularExpression pkg("\\A[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z][A-Za-z0-9_]*)+\\z");
                if (!apk.valid() || !pkg.match(apk.package).hasMatch())
                    return batchText("Cannot read APK metadata");
                if (!apk.unchanged(target))
                    return batchText("APK changed. Remove and add it again.");
            }
            if (action == Action::Push && (!directory.startsWith('/') || control.match(directory).hasMatch()))
                return batchText("Use an absolute device directory");
        } else if (isSetting()) {
            static const QRegularExpression key("^(global|system|secure)/[A-Za-z0-9_][A-Za-z0-9_.:-]*$");
            if (!key.match(target).hasMatch() || target.size() > 256)
                return batchText("Check the setting key and value");
            if (action == Action::ReadSetting)
                return {};
            if (control.match(settingValue).hasMatch() || settingValue.size() > 4096)
                return batchText("Check the setting key and value");
            if (action == Action::RestoreSetting)
                return expectedSetting.isEmpty() ? batchText("Missing original value") : QString();
            if (settingValue.trimmed().isEmpty() || settingValue == "null")
                return batchText("Check the setting key and value");
            const QString k = target.section('/', 1);
            if ((k == "auto_time" || k == "auto_time_zone" || k == "screen_brightness_mode" || k == "accelerometer_rotation") && settingValue != "0"
                && settingValue != "1")
                return batchText("Value outside the preset range");
            if (k == "ntp_server" && settingValue.contains(QRegularExpression("[\\s/\\\\]")))
                return batchText("Enter an NTP host name or IP address");
            bool valid = false;
            const int n = settingValue.toInt(&valid);
            if ((k == "screen_brightness" && (!valid || n < 0 || n > 255)) || (k == "screen_off_timeout" && (!valid || n <= 0))
                || (k == "stay_on_while_plugged_in" && (!valid || n < 0)))
                return batchText("Value outside the preset range");
            if (k.endsWith("_animation_scale") || k == "animator_duration_scale") {
                const double scale = settingValue.toDouble(&valid);
                if (!valid || !qIsFinite(scale) || scale < 0)
                    return batchText("Value outside the preset range");
            }
        } else {
            static const QRegularExpression pkg("^[a-zA-Z][a-zA-Z0-9_]*(\\.[a-zA-Z][a-zA-Z0-9_]*)+$");
            if (!pkg.match(target).hasMatch())
                return batchText("Invalid package name");
        }
        return {};
    }

    QString friendlyError(const QString &raw)
    {
        struct Map
        {
            const char *needle;
            const char *message;
        };
        static const Map maps[] = {
            { "INSTALL_FAILED_UPDATE_INCOMPATIBLE", QT_TRANSLATE_NOOP("BatchToolDialog", "Signature mismatch. Check the APK.") },
            { "signatures do not match", QT_TRANSLATE_NOOP("BatchToolDialog", "Signature mismatch. Check the APK.") },
            { "INSTALL_FAILED_VERSION_DOWNGRADE", QT_TRANSLATE_NOOP("BatchToolDialog", "Installed version is newer. Check downgrade options.") },
            { "INSTALL_FAILED_INSUFFICIENT_STORAGE", QT_TRANSLATE_NOOP("BatchToolDialog", "Insufficient storage") },
            { "INSTALL_FAILED_ALREADY_EXISTS", QT_TRANSLATE_NOOP("BatchToolDialog", "App already installed. Check the replace option.") },
            { "INSTALL_FAILED_INVALID_APK", QT_TRANSLATE_NOOP("BatchToolDialog", "Invalid APK") },
            { "INSTALL_PARSE_FAILED", QT_TRANSLATE_NOOP("BatchToolDialog", "Invalid or incomplete APK") },
            { "INSTALL_FAILED_NO_MATCHING_ABIS", QT_TRANSLATE_NOOP("BatchToolDialog", "Incompatible CPU architecture") },
            { "INSTALL_FAILED_OLDER_SDK", QT_TRANSLATE_NOOP("BatchToolDialog", "Android version too old") },
            { "INSTALL_FAILED_NEWER_SDK", QT_TRANSLATE_NOOP("BatchToolDialog", "Android version too new") },
            { "INSTALL_FAILED_MISSING_SHARED_LIBRARY", QT_TRANSLATE_NOOP("BatchToolDialog", "Missing shared library") },
            { "INSTALL_FAILED_CONFLICTING_PROVIDER", QT_TRANSLATE_NOOP("BatchToolDialog", "Conflicting content provider") },
            { "INSTALL_FAILED_TEST_ONLY", QT_TRANSLATE_NOOP("BatchToolDialog", "Test-only APK") },
            { "INSTALL_FAILED_USER_RESTRICTED", QT_TRANSLATE_NOOP("BatchToolDialog", "Installation restricted by user or system") },
            { "INSTALL_PARSE_FAILED_NO_CERTIFICATES", QT_TRANSLATE_NOOP("BatchToolDialog", "Unsigned APK") },
            { "INSTALL_FAILED_INVALID_URI", QT_TRANSLATE_NOOP("BatchToolDialog", "Invalid installation URI") },
            { "device offline", QT_TRANSLATE_NOOP("BatchToolDialog", "Device offline") },
            { "device unauthorized", QT_TRANSLATE_NOOP("BatchToolDialog", "Device unauthorized. Allow debugging on the device.") },
            { "no devices", QT_TRANSLATE_NOOP("BatchToolDialog", "No devices found") },
            { "connection reset", QT_TRANSLATE_NOOP("BatchToolDialog", "Connection reset") },
            { "error: closed", QT_TRANSLATE_NOOP("BatchToolDialog", "Connection closed") },
            { "Permission denied", QT_TRANSLATE_NOOP("BatchToolDialog", "Permission denied") },
            { "WRITE_SECURE_SETTINGS", QT_TRANSLATE_NOOP("BatchToolDialog", "Secure settings permission denied") },
            { "WRITE_SETTINGS", QT_TRANSLATE_NOOP("BatchToolDialog", "System settings permission denied") },
            { "SecurityException", QT_TRANSLATE_NOOP("BatchToolDialog", "Blocked by Android security policy") },
            { "not installed", QT_TRANSLATE_NOOP("BatchToolDialog", "App not installed") },
            { "Unknown package", QT_TRANSLATE_NOOP("BatchToolDialog", "Unknown package") },
            { "Failed", QT_TRANSLATE_NOOP("BatchToolDialog", "Operation failed") },
        };
        for (const Map &m : maps) {
            if (raw.contains(QString::fromLatin1(m.needle), Qt::CaseInsensitive)) {
                return batchText(m.message);
            }
        }
        return raw;
    }

    Executor::Executor(const Task &task, QObject *parent) : QObject(parent), m_task(task) {}

    void Executor::start()
    {
        const QString reason = m_task.validationError();
        if (!reason.isEmpty()) {
            emit finished(State::Failed, reason, {}, false, false);
            return;
        }
        if (m_task.isFileJob()) {
            m_file = new FileJob(m_task, this);
            connect(m_file, &FileJob::transferred, this, &Executor::transferred);
            connect(m_file, &FileJob::finished, this, &Executor::finished);
            m_file->start();
        } else if (m_task.isSetting())
            runSetting(Step::Read);
        else if (m_task.smartInstall || m_task.action == Action::CheckApk)
            checkVersion(false);
        else
            execute(m_task.action == Action::Push);
    }

    void Executor::cancel()
    {
        m_cancel = true;
        if (m_file)
            m_file->cancel();
        if (m_process)
            m_process->cancel();
    }

    void Executor::checkVersion(bool verifying)
    {
        const auto &apk = m_task.apk;
        auto cmd = new ToolCommand(this);
        m_process = cmd;
        connect(cmd, &ToolCommand::completed, this, [this, cmd, verifying](ToolCommand::Outcome result) {
            m_process = nullptr;
            cmd->deleteLater();
            const auto &local = m_task.apk;
            const auto output = cmd->output();
            const auto raw = cmd->detail();
            bool valid = result == ToolCommand::Success && !cmd->truncated() && cmd->error().isEmpty();
            bool installed = false;
            quint64 code = 0;
            auto lines = output.split('\n');
            if (lines.isEmpty() || lines.takeLast().trimmed() != "QSCEND")
                valid = false;
            static const QRegularExpression row("^package:([^\\s]+)\\s+versionCode:(\\d+)$");
            for (const auto &line : lines) {
                const auto match = row.match(line.trimmed());
                if (!match.hasMatch()) {
                    valid = false;
                    break;
                }
                // pm list packages uses substring matching.
                if (match.captured(1) != local.package)
                    continue;
                bool ok = false;
                code = match.captured(2).toULongLong(&ok);
                valid = valid && !installed && ok;
                installed = true;
            }
            if (!valid || m_cancel) {
                const bool missing = result == ToolCommand::NotStarted;
                const bool offline = raw.contains("device offline") || raw.contains("unauthorized") || raw.contains("not found");
                const auto state = verifying ? State::Uncertain : m_cancel ? State::Canceled : State::Failed;
                const auto reason = verifying                        ? batchText("Installed but unable to verify version")
                                    : m_cancel                       ? batchText("Canceled")
                                    : missing                        ? batchText("Cannot start ADB. Check its path.")
                                    : result == ToolCommand::Timeout ? batchText("Timed out")
                                    : offline                        ? batchText("Device disconnected or unauthorized")
                                                                     : batchText("Version check failed. Nothing installed.");
                emit finished(state, reason, raw, offline, missing);
                return;
            }
            const auto versions = (installed ? QString::number(code) : batchText("Not installed")) + " → " + QString::number(local.code);
            const auto detail = versions + " · " + local.package;
            if (verifying) {
                const bool match = installed && code == local.code;
                emit finished(
                    match ? State::Success : State::Failed,
                    (match ? batchText("Installed and verified") : batchText("Installed version mismatch")) + " · " + detail,
                    raw,
                    false,
                    false);
            } else if (m_task.action == Action::CheckApk) {
                const auto status = !installed           ? batchText("New install")
                                    : code == local.code ? batchText("Same version")
                                    : code > local.code  ? batchText("Device version is newer")
                                                         : batchText("Update available");
                emit finished(State::Success, status + " · " + detail, raw, false, false);
            } else if (installed && code == local.code) {
                emit finished(State::Skipped, batchText("Same version, skipped") + " · " + detail, raw, false, false);
            } else if (installed && code > local.code && !m_task.flags.contains("-d")) {
                emit finished(State::Failed, batchText("Installed version is newer. Check downgrade options.") + " · " + detail, raw, false, false);
            } else {
                execute(false);
            }
        });
        cmd->startOnDevice(
            m_task.serial,
            m_task.transport,
            { "shell", "pm", "list", "packages", "--show-versioncode", "--user", "0", apk.package, "&&", "echo", "QSCEND" },
            20000);
    }
    void Executor::execute(bool preparing)
    {
        QStringList args;
        int timeout = 60000;
        const Task &t = m_task;
        switch (t.action) {
        case Action::Push:
            if (preparing) {
                args << "shell" << "mkdir" << "-p" << ToolCommand::quoted(t.directory);
                timeout = 15000;
            } else {
                args << "push" << t.target << t.directory;
                const QFileInfo f(t.target);
                // Allow slow transfers. A directory's size is not its recursive size.
                timeout = f.isDir() ? 3600000 : int(qMin<qint64>(86400000, 180000 + f.size() / 512));
            }
            break;
        case Action::Install:
            if (t.smartInstall && !t.apk.unchanged(t.target)) {
                emit finished(State::Failed, batchText("APK changed. Remove and add it again."), {}, false, false);
                return;
            }
            args << "install" << t.flags << t.target;
            timeout = 180000;
            break;
        case Action::Launch:
            args << "shell" << "am" << "start" << "-W" << "-a" << "android.intent.action.MAIN"
                 << "-c" << "android.intent.category.LAUNCHER" << "-p" << t.target;
            break;
        case Action::ForceStop:
            args << "shell" << "am" << "force-stop" << t.target;
            break;
        case Action::Enable:
        case Action::Disable:
            args << "shell" << "pm" << (t.action == Action::Enable ? "enable" : "disable-user") << "--user" << "0" << t.target;
            break;
        case Action::Uninstall:
            args << "shell" << "pm" << "uninstall";
            if (t.keepData)
                args << "-k";
            args << t.target;
            break;
        case Action::ClearCache:
        case Action::ClearData:
            args << "shell" << "pm" << "clear";
            if (t.action == Action::ClearCache)
                args << "--cache-only";
            args << t.target;
            break;
        case Action::Settings:
        case Action::ReadSetting:
        case Action::RestoreSetting:
        case Action::CheckApk:
            return;
        }
        auto cmd = new ToolCommand(this);
        m_process = cmd;
        connect(cmd, &ToolCommand::completed, this, [this, cmd, preparing](ToolCommand::Outcome outcome) {
            m_process = nullptr;
            cmd->deleteLater();
            const QString raw = cmd->detail();
            static const QRegularExpression disconnected(
                "device (offline|unauthorized|'.*' not found)|no devices|connection reset|error: closed", QRegularExpression::CaseInsensitiveOption);
            const bool offline = disconnected.match(raw).hasMatch();
            if (outcome == ToolCommand::NotStarted) {
                emit finished(State::Failed, batchText("Cannot start ADB. Check its path."), {}, false, true);
                return;
            }
            if (outcome == ToolCommand::Canceled || outcome == ToolCommand::Timeout || outcome == ToolCommand::Crashed || offline) {
                const bool unknown = cmd->started() && !preparing;
                const State state = unknown ? State::Uncertain : (outcome == ToolCommand::Canceled ? State::Canceled : State::Failed);
                const QString cause = outcome == ToolCommand::Crashed ? batchText("ADB exited unexpectedly")
                                      : offline                       ? batchText("Device disconnected or unauthorized")
                                                                      : (outcome == ToolCommand::Timeout ? batchText("Timed out") : batchText("Canceled"));
                emit finished(state, cause, raw, offline, false);
                return;
            }
            static const QRegularExpression failure(
                "(^|\\n)\\s*(?:adb: )?(?:failure\\b|failed\\b|error[: ]|exception\\b|java\\.lang\\.)|permission denied|SecurityException|unknown option",
                QRegularExpression::CaseInsensitiveOption);
            bool ok = outcome == ToolCommand::Success && !failure.match(raw).hasMatch();
            if (m_task.action == Action::Launch) {
                static const QRegularExpression launched("(^|\\n)Status:\\s*ok(\\r?\\n|$)");
                ok = ok && launched.match(cmd->output()).hasMatch();
            } else if (m_task.action == Action::Enable || m_task.action == Action::Disable) {
                const QString expected = m_task.action == Action::Enable ? "enabled" : "disabled-user";
                ok = ok && cmd->output().contains("Package " + m_task.target + " new state: " + expected);
            } else if (m_task.action != Action::Push && m_task.action != Action::ForceStop) {
                static const QRegularExpression success("(^|\\n)Success(\\r?\\n|$)");
                ok = ok && success.match(cmd->output()).hasMatch();
            }
            if (preparing && ok && !m_cancel) {
                execute(false);
                return;
            }
            if (m_task.action == Action::Install && ok && m_task.smartInstall) {
                checkVersion(true);
                return;
            }
            QString message = ok ? batchText("Success") : (raw.isEmpty() ? batchText("Command failed") : friendlyError(raw));
            if (!ok && preparing)
                message = batchText("Create directory: %1").arg(message);
            if (!ok && m_task.action == Action::ClearCache && raw.contains("unknown option", Qt::CaseInsensitive))
                message = batchText("Cache-only clearing is unsupported. Data was not cleared.");
            emit finished(ok ? State::Success : State::Failed, message.left(300), raw, false, false);
        });
        cmd->startOnDevice(t.serial, t.transport, args, timeout);
    }

    Scheduler::Scheduler(QObject *parent) : QObject(parent) {}

    void Scheduler::start(const QVector<Task> &tasks, int parallel)
    {
        if (m_running || tasks.isEmpty())
            return;
        m_running = true;
        m_cancel = false;
        m_done = 0;
        m_total = tasks.size();
        m_counts.clear();
        m_limit = qBound(1, parallel, 16);
        for (const auto &t : tasks) {
            if (!m_queues.contains(t.serial))
                m_ready.enqueue(t.serial);
            m_queues[t.serial].enqueue(t);
        }
        pump();
    }

    void Scheduler::settle(const Task &task, State state, const QString &detail, const QString &output)
    {
        ++m_done;
        ++m_counts[int(state)];
        emit settled(task.id, state, detail, output);
    }

    void Scheduler::skip(const QString &serial, State state, const QString &detail)
    {
        auto remaining = m_queues.take(serial);
        for (const auto &task : remaining)
            settle(task, state, detail);
    }

    void Scheduler::pump()
    {
        if (!m_running)
            return;
        while (!m_cancel && m_active.size() < m_limit && !m_ready.isEmpty()) {
            const QString serial = m_ready.dequeue();
            const Task task = m_queues[serial].dequeue();
            auto exec = new Executor(task, this);
            m_active.insert(serial, exec);
            connect(exec, &Executor::transferred, this, &Scheduler::transferred);
            connect(
                exec, &Executor::finished, this, [this, exec, serial](State state, const QString &detail, const QString &output, bool offline, bool missing) {
                    if (m_active.value(serial) != exec)
                        return;
                    m_active.remove(serial);
                    exec->deleteLater();
                    if (exec->task().isSetting())
                        emit settingObserved(exec->task(), exec->settingReport());
                    settle(exec->task(), state, detail, output);
                    if (missing) {
                        m_ready.clear();
                        const auto keys = m_queues.keys();
                        for (const auto &key : keys)
                            skip(key, State::Failed, detail);
                    } else if (offline) {
                        skip(serial, State::Failed, batchText("Device offline, not dispatched"));
                    } else if (!m_queues.value(serial).isEmpty()) {
                        m_ready.enqueue(serial);
                    }
                    // Never recursively dispatch from a process signal.
                    QTimer::singleShot(0, this, &Scheduler::pump);
                });
            emit dispatched(task);
            exec->start();
        }
        emit progress();
        if (m_active.isEmpty() && m_ready.isEmpty()) {
            m_queues.clear();
            m_running = false;
            emit finished();
        }
    }

    void Scheduler::cancel()
    {
        if (!m_running || m_cancel)
            return;
        m_cancel = true;
        m_ready.clear();
        const auto keys = m_queues.keys();
        for (const auto &key : keys)
            skip(key, State::Canceled, batchText("Not dispatched"));
        const auto active = m_active.values();
        for (auto exec : active)
            exec->cancel();
        pump();
    }

    int Scheduler::pending(const QString &serial) const
    {
        return m_queues.value(serial).size() + (m_active.contains(serial) ? 1 : 0);
    }
} // namespace batch
