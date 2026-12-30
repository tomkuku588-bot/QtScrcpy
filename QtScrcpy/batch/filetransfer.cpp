#include "filetransfer.h"
#include <QCoreApplication>
#include <QRegularExpression>
#include <QUuid>
#include <limits>

namespace batch
{
    namespace
    {
        constexpr int maxEntries = 50000;
        QString msg(const char *s)
        {
            return QCoreApplication::translate("BatchToolDialog", s);
        }
        QString quote(const QString &s)
        {
            return ToolCommand::quoted(s);
        }
        QString parentPath(const QString &s)
        {
            return s.left(qMax(1, s.lastIndexOf('/')));
        }
        QStringList shell(const QString &s)
        {
            return { "shell", "-T", s };
        }
        QString absent(const QString &path)
        {
            const auto p = quote(path);
            return "{ test ! -e " + p + " && test ! -L " + p + " || { echo QSC_EXISTS >&2; exit 1; }; }";
        }
        QString moveNew(const QString &src, const QString &dst)
        {
            return absent(dst) + " && mv -n " + quote(src) + " " + quote(dst) + " && test ! -e " + quote(src);
        }
        QString storageRoot(const QString &s)
        {
            // Never rename/delete storage roots, a whole user profile or a system directory.
            static const QRegularExpression allowed(R"(^/(sdcard|storage/(emulated/[0-9]+|self/primary|[0-9a-fA-F]{4}-[0-9a-fA-F]{4})|data/local/tmp)/.+$)");
            return allowed.match(s).captured(1);
        }
        bool writePath(const QString &s)
        {
            return files::validPath(s) && !storageRoot(s).isEmpty();
        }
        QString checkParent(const QString &s)
        {
            // /sdcard may itself be an alias. Reject links encountered below the storage root.
            const auto root = "/" + storageRoot(s);
            QString check = "test -d " + quote(root);
            if (parentPath(s) != root) {
                check += " && (cd " + quote(root) + " || exit 1; ";
                const auto relative = parentPath(s).mid(root.size() + 1);
                check += "p=.; for part in";
                for (const auto &part : relative.split('/'))
                    check += " " + quote(part);
                check += "; do p=\"$p/$part\"; test ! -L \"$p\" || exit 1; done)";
            }
            return "{ " + check + " || { echo QSC_PARENT >&2; exit 1; }; } && ";
        }
        bool decodeStamp(const QString &stamp, FileEntry &e)
        {
            static const QRegularExpression rx("^([0-9a-fA-F]{4,8}) ([0-9]+) (-?[0-9]+) [0-9]+ [0-9]+\\z");
            const auto match = rx.match(stamp);
            if (!match.hasMatch())
                return false;
            bool ok;
            e.size = match.captured(2).toLongLong(&ok);
            if (!ok)
                return false;
            e.modified = match.captured(3).toLongLong(&ok);
            const uint type = match.captured(1).toUInt(nullptr, 16) & 0xf000;
            e.directory = type == 0x4000;
            e.regular = type == 0x8000;
            e.stamp = stamp;
            return ok;
        }
        bool localExists(const QString &s)
        {
            const QFileInfo f(s);
            return f.exists() || f.isSymLink();
        }
    } // namespace
    namespace files
    {
        bool validName(const QString &name)
        {
            static const QRegularExpression invalid("[/\\\\\\x00-\\x1f\\x7f]");
            return !name.isEmpty() && name != "." && name != ".." && !invalid.match(name).hasMatch();
        }
        bool validPath(const QString &s)
        {
            if (s == "/")
                return true;
            if (!s.startsWith('/'))
                return false;
            for (const auto &part : s.mid(1).split('/'))
                if (!validName(part))
                    return false;
            return true;
        }
        bool localName(const QString &s)
        {
#ifdef Q_OS_WIN
            static const QRegularExpression invalid(
                R"([<>:"|?*]|[. ]$|^(CON|PRN|AUX|NUL|COM[0-9¹²³]|LPT[0-9¹²³]) *(?:\.|$))", QRegularExpression::CaseInsensitiveOption);
            if (invalid.match(s).hasMatch())
                return false;
#endif
            return validName(s);
        }
        QString join(const QString &dir, const QString &name)
        {
            return name.isEmpty() ? dir : dir + (dir.endsWith('/') ? "" : "/") + name;
        }
        QString localStamp(const QFileInfo &info)
        {
            if (!info.isReadable() || info.isSymLink() || (!info.isFile() && !info.isDir()))
                return {};
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0) && defined(Q_OS_WIN)
            if (info.isJunction())
                return {};
#endif
            return QString("%1:%2:%3").arg(info.isDir()).arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch());
        }
        QString listCommand(const QString &path, bool recursive)
        {
            // Each find batch contains NUL-delimited names, an empty name, then one stat line per item.
            // An explicit trailer distinguishes a complete empty directory from truncated output.
            return "cd " + quote(path) + " && find . -mindepth 1 " + (recursive ? "" : "-maxdepth 1 ")
                   + R"( -exec sh -c 'printf "%s\0" "$@"; printf "\0"; stat -c "%f %s %Y %i %d" "$@"' sh {} + && printf "QSCEND\0" # qsc:list)";
        }
        bool parseList(const QByteArray &data, QVector<FileEntry> &entries, bool recursive)
        {
            entries.clear();
            QVector<FileEntry> result;
            QSet<QString> seen;
            int at = 0;
            while (at < data.size()) {
                if (data.size() - at == 7 && data.mid(at) == QByteArray("QSCEND\0", 7)) {
                    entries.swap(result);
                    return true;
                }
                const int first = result.size();
                for (;;) {
                    const int end = data.indexOf('\0', at);
                    if (end < at)
                        return false;
                    const auto bytes = data.mid(at, end - at);
                    at = end + 1;
                    if (bytes.isEmpty())
                        break;
                    if (result.size() >= maxEntries || !bytes.startsWith("./"))
                        return false;
                    FileEntry e;
                    e.name = QString::fromUtf8(bytes.mid(2));
                    if (e.name.toUtf8() != bytes.mid(2) || !(recursive ? validPath("/" + e.name) && !e.name.isEmpty() : validName(e.name))
                        || seen.contains(e.name))
                        return false;
                    seen.insert(e.name);
                    result.append(e);
                }
                if (first == result.size())
                    return false;
                for (int i = first; i < result.size(); ++i) {
                    const int end = data.indexOf('\n', at);
                    if (end < at)
                        return false;
                    auto line = data.mid(at, end - at);
                    if (line.endsWith('\r'))
                        line.chop(1);
                    if (!decodeStamp(QString::fromLatin1(line), result[i]))
                        return false;
                    at = end + 1;
                }
            }
            return false;
        }
        QString validate(const Task &t)
        {
            const auto bad = msg("Invalid file name or path");
            const auto changed = msg("Source changed or unavailable. Refresh and select again.");
            const auto restricted = msg("Write only inside shared storage or /data/local/tmp");
            if (t.serial.isEmpty() || !t.isFileJob())
                return bad;
            if (t.action == Action::Upload) {
                QFileInfo f(t.target);
                if (!writePath(t.directory))
                    return restricted;
                if (!f.isAbsolute() || !validName(f.fileName()) || t.directory.section('/', -1) != f.fileName())
                    return bad;
                if (t.fileStamp.isEmpty() || localStamp(f) != t.fileStamp || t.folder != f.isDir())
                    return changed;
                return {};
            }
            if (!validPath(t.target) || t.target == "/")
                return bad;
            if (t.action != Action::Download && !writePath(t.target))
                return restricted;
            if (t.action == Action::MakeDirectory)
                return {};
            FileEntry e;
            if (!decodeStamp(t.fileStamp, e) || (!e.regular && !e.directory) || t.folder != e.directory)
                return changed;
            if (t.action == Action::Rename && (!writePath(t.directory) || parentPath(t.target) != parentPath(t.directory) || t.directory == t.target))
                return bad;
            if (t.action == Action::Download) {
                const QFileInfo dst(t.directory);
                if (!dst.isAbsolute() || !localName(dst.fileName()) || dst.fileName() != t.target.section('/', -1) || !dst.dir().exists())
                    return bad;
            }
            return {};
        }
    } // namespace files
    FileJob::FileJob(const Task &task, QObject *parent) : QObject(parent), m_task(task), m_upload(task.action == Action::Upload)
    {
        m_tick.setInterval(750);
        connect(&m_tick, &QTimer::timeout, this, &FileJob::progress);
    }
    void FileJob::start()
    {
        const auto error = files::validate(m_task);
        if (!error.isEmpty())
            return finish(State::Failed, error);
        if (m_upload) {
            if (m_task.folder)
                m_iterator.reset(
                    new QDirIterator(m_task.target, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDirIterator::Subdirectories));
            return scan();
        }
        const auto path = quote(m_task.target);
        if (m_task.action == Action::Download && localExists(m_task.directory))
            return finish(State::Failed, msg("Destination already exists"));
        if (m_task.action == Action::MakeDirectory)
            return run(Change, shell(checkParent(m_task.target) + "mkdir " + path));
        const auto guard = "{ test ! -L " + path + " && test \"$(stat -c '%f %s %Y %i %d' " + path + ")\" = " + quote(m_task.fileStamp)
                           + " || { echo QSC_CHANGED >&2; exit 1; }; } && ";
        if (m_task.action == Action::Download)
            run(Inspect, shell(guard + (m_task.folder ? files::listCommand(m_task.target, true) : QString("true"))));
        else if (m_task.action == Action::Rename)
            run(Change, shell(checkParent(m_task.target) + guard + moveNew(m_task.target, m_task.directory)));
        else if (m_task.action == Action::Remove)
            run(Change, shell(checkParent(m_task.target) + guard + (m_task.folder ? "rm -r " : "rm ") + path));
    }
    void FileJob::scan()
    {
        if (m_ended)
            return;
        for (int i = 0; i < 128; ++i) {
            if (m_iterator && !m_iterator->hasNext())
                return prepare();
            const QFileInfo info(m_iterator ? m_iterator->next() : m_task.target);
            FileEntry e;
            e.name = m_iterator ? info.filePath().mid(m_task.target.size() + 1) : QString();
            e.stamp = files::localStamp(info);
            if (e.stamp.isEmpty() || !files::validName(info.fileName()) || (!m_iterator && e.stamp != m_task.fileStamp))
                return finish(State::Failed, msg("Unsupported or unreadable item") + ": " + info.filePath());
            if (m_files.size() + m_dirs.size() >= maxEntries || info.size() > std::numeric_limits<qint64>::max() - m_total)
                return finish(State::Failed, msg("Folder too large"));
            if (info.isDir())
                m_dirs << e.name;
            else {
                e.size = info.size();
                m_total += e.size;
                m_files << e;
            }
            if (!m_iterator)
                return prepare();
        }
        QTimer::singleShot(0, this, &FileJob::scan);
    }
    void FileJob::prepare()
    {
        emit transferred(m_task.id, 0, m_total, 0, m_files.size());
        if (m_ended)
            return;
        if (m_upload) {
            const auto dir = parentPath(m_task.directory);
            m_stage = files::join(dir, ".qsc-" + QUuid::createUuid().toString(QUuid::Id128));
            m_work = m_stage + "/data";
            run(Prepare,
                shell(
                    checkParent(m_task.directory) + "mkdir -p " + quote(dir) + " && " + absent(m_task.directory) + " && mkdir " + quote(m_stage)
                    + " # qsc:prepare"));
        } else {
            m_local.reset(new QTemporaryDir(QFileInfo(m_task.directory).dir().filePath(".qsc-XXXXXX")));
            if (!m_local->isValid())
                return finish(State::Failed, m_local->errorString());
            m_work = m_local->filePath("data");
            createDirs();
        }
    }
    void FileJob::createDirs()
    {
        if (m_ended)
            return;
        if (!m_task.folder || m_dir > m_dirs.size())
            return copyNext();
        QString command = "mkdir -p";
        for (int i = 0; i < 50 && m_dir <= m_dirs.size() && command.size() < 3500; ++i) {
            const auto path = m_dir ? files::join(m_work, m_dirs.at(m_dir - 1)) : m_work;
            ++m_dir;
            if (m_upload)
                command += " " + quote(path);
            else if (!QDir().mkpath(path))
                return finish(State::Failed, msg("Cannot create local directory"));
        }
        if (m_upload)
            run(CreateDirs, shell(command));
        else
            QTimer::singleShot(0, this, &FileJob::createDirs);
    }
    QString FileJob::source() const
    {
        return files::join(m_task.target, m_files.at(m_index).name);
    }
    QString FileJob::destination() const
    {
        return files::join(m_work, m_files.at(m_index).name);
    }
    void FileJob::copyNext()
    {
        if (m_ended || m_cancel)
            return;
        if (m_index >= m_files.size())
            return verifyNext();
        if (m_upload && files::localStamp(QFileInfo(source())) != m_files.at(m_index).stamp)
            return finish(State::Failed, msg("Source changed or unavailable. Refresh and select again."));
        m_tick.start();
        run(Copy, { m_upload ? "push" : "pull", source(), destination() }, 60 * 60 * 1000);
    }
    void FileJob::verifyNext()
    {
        if (m_verified == m_files.size())
            return publish();
        // Check the receiving end of uploads and recheck remote source metadata after pulls.
        // Bound each shell command so large folders don't exceed the ADB service string limit.
        QString command;
        while (m_verified < m_files.size() && command.toUtf8().size() < 2800) {
            const auto &entry = m_files.at(m_verified++);
            const auto path = files::join(m_upload ? m_work : m_task.target, entry.name);
            const auto expected = m_upload ? QString::number(entry.size) : entry.stamp;
            const auto format = m_upload ? "%s" : "'%f %s %Y %i %d'";
            command += QString("test \"$(stat -c ") + format + " " + quote(path) + ")\" = " + quote(expected) + " || exit 1; ";
        }
        run(Verify, shell(command + "# qsc:verify"));
    }
    void FileJob::publish()
    {
        if (m_upload) {
            if (!files::validate(m_task).isEmpty())
                return finish(State::Failed, msg("Source changed or unavailable. Refresh and select again."));
            run(Publish, shell(checkParent(m_task.directory) + moveNew(m_work, m_task.directory) + " # qsc:publish"));
        } else {
            if (localExists(m_task.directory))
                return finish(State::Failed, msg("Destination already exists"));
            if (!QDir().rename(m_work, m_task.directory))
                return finish(State::Failed, msg("Cannot save local file or folder"));
            finish(State::Success, msg("Download complete"));
        }
    }
    void FileJob::run(Step step, const QStringList &args, int timeout)
    {
        m_step = step;
        m_cmd = new ToolCommand(this);
        if (step == Inspect)
            m_cmd->setOutputLimit(8 * 1024 * 1024);
        connect(m_cmd, &ToolCommand::completed, this, &FileJob::complete);
        m_cmd->startOnDevice(m_task.serial, m_task.transport, args, timeout);
    }
    void FileJob::complete(ToolCommand::Outcome outcome)
    {
        auto cmd = m_cmd;
        m_cmd = nullptr;
        cmd->deleteLater();
        m_tick.stop();
        if (m_probe) {
            m_probe->disconnect(this);
            m_probe->cancel();
            m_probe->deleteLater();
            m_probe = nullptr;
        }
        const bool ok = outcome == ToolCommand::Success;
        if (m_step == Cleanup) {
            if (!ok)
                m_message += " · " + msg("Temporary folder may remain") + ": " + m_stage;
            return finish(m_result, m_message, m_output);
        }
        if (m_step == Prepare && ok)
            m_ownsStage = true;
        if (!ok || (m_step == Inspect && (!cmd->error().isEmpty() || cmd->truncated()))) {
            const auto error = m_step == Inspect ? cmd->error() : cmd->detail();
            m_missing = outcome == ToolCommand::NotStarted;
            m_offline = error.contains("device offline") || error.contains("device unauthorized") || error.contains("device not found");
            QString reason = friendlyError(error);
            if (m_cancel)
                reason = msg("Canceled");
            else if (m_missing)
                reason = msg("Cannot start ADB");
            else if (outcome == ToolCommand::Timeout)
                reason = msg("Timed out");
            else if (error.contains("QSC_CHANGED"))
                reason = msg("Source changed or unavailable. Refresh and select again.");
            else if (error.contains("QSC_EXISTS"))
                reason = msg("Destination already exists");
            else if (error.contains("QSC_PARENT"))
                reason = msg("Storage unavailable or path contains a symbolic link");
            else if (m_step == Verify && reason.isEmpty())
                reason = msg("File changed or transfer incomplete");
            else if (reason.isEmpty())
                reason = msg("Operation failed");
            const bool unsure = (m_step == Publish || m_step == Change) && cmd->started() && outcome != ToolCommand::Failure;
            if (m_step == Prepare && cmd->started() && outcome != ToolCommand::Failure)
                reason += " · " + msg("Temporary folder may remain") + ": " + m_stage;
            return finish(unsure ? State::Uncertain : m_cancel ? State::Canceled : State::Failed, reason, error);
        }
        switch (m_step) {
        case Inspect: {
            QVector<FileEntry> entries;
            if (m_task.folder) {
                if (!files::parseList(cmd->standardOutput(), entries, true))
                    return finish(State::Failed, msg("Incomplete or unsupported directory listing"));
            } else {
                FileEntry e;
                decodeStamp(m_task.fileStamp, e);
                entries << e;
            }
            QSet<QString> seen;
            for (const FileEntry &e : entries) {
                if (!e.name.isEmpty()) {
                    for (const auto &part : e.name.split('/'))
                        if (!files::localName(part))
                            return finish(State::Failed, msg("Invalid file name or path") + ": " + part);
                    const QString key = e.name.normalized(QString::NormalizationForm_C).toCaseFolded();
                    if (seen.contains(key))
                        return finish(State::Failed, msg("Duplicate file names") + ": " + e.name);
                    seen.insert(key);
                }
                if (e.directory)
                    m_dirs << e.name;
                else if (e.regular && e.size <= std::numeric_limits<qint64>::max() - m_total) {
                    m_files << e;
                    m_total += e.size;
                } else
                    return finish(State::Failed, msg("Unsupported or unreadable item") + ": " + e.name);
            }
            return prepare();
        }
        case Prepare:
        case CreateDirs:
            return createDirs();
        case Copy: {
            const auto &e = m_files[m_index];
            const QFileInfo info(m_upload ? source() : destination());
            if (!info.isFile() || info.size() != e.size || (m_upload && files::localStamp(info) != e.stamp))
                return finish(State::Failed, msg("File changed or transfer incomplete") + ": " + source());
            m_done += e.size;
            emit transferred(m_task.id, m_done, m_total, ++m_index, m_files.size());
            return copyNext();
        }
        case Verify:
            return verifyNext();
        case Publish:
            return finish(State::Success, msg("Upload complete"));
        case Change:
            return finish(State::Success, msg("Success"));
        case Cleanup:
            break;
        }
    }
    void FileJob::progress()
    {
        if (!m_cmd || m_step != Copy || m_cancel || m_probe)
            return;
        auto report = [this](qint64 size) {
            emit transferred(m_task.id, m_done + qBound(qint64(0), size, m_files.at(m_index).size), m_total, m_index, m_files.size());
        };
        if (!m_upload)
            return report(QFileInfo(destination()).size());
        m_probe = new ToolCommand(this);
        connect(m_probe, &ToolCommand::completed, this, [this, report](ToolCommand::Outcome code) {
            auto cmd = m_probe;
            m_probe = nullptr;
            cmd->deleteLater();
            if (code == ToolCommand::Success)
                report(cmd->output().toLongLong());
        });
        m_probe->startOnDevice(m_task.serial, m_task.transport, shell("stat -c %s " + quote(destination())), 2500);
    }
    void FileJob::cancel()
    {
        if (m_ended || m_step == Cleanup || m_cancel)
            return;
        m_cancel = true;
        if (m_cmd)
            m_cmd->cancel();
        else
            finish(State::Canceled, msg("Canceled"));
    }
    void FileJob::finish(State state, const QString &message, const QString &output)
    {
        if (m_ended)
            return;
        if (m_ownsStage) {
            m_ownsStage = false;
            m_result = state;
            m_message = message;
            m_output = output;
            return run(Cleanup, shell(checkParent(m_stage) + "rm -rf " + quote(m_stage) + " # qsc:cleanup"), 10000);
        }
        m_ended = true;
        m_local.reset();
        emit finished(state, message, output, m_offline, m_missing);
    }
} // namespace batch
