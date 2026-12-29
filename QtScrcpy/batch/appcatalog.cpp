#include "appcatalog.h"
#include "batchtask.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUuid>

namespace batch
{
    namespace
    {
        QString text(const char *s)
        {
            return QCoreApplication::translate("BatchToolDialog", s);
        }
    } // namespace

    QVector<QJsonObject> AppCatalog::parse(const QByteArray &data, bool iconsOnly)
    {
        QVector<QJsonObject> rows;
        QSet<QString> seen;
        for (const auto &line : data.split('\n')) {
            if (line.startsWith("QSCEND\t")) {
                bool ok = false;
                const int count = line.mid(7).trimmed().toInt(&ok);
                if (ok && count == rows.size())
                    return rows;
                break;
            }
            if (!line.startsWith("QSCAPP\t"))
                continue;
            auto app = QJsonDocument::fromJson(line.mid(7)).object();
            const auto package = app.value("package").toString();
            bool ok = false;
            app.value("code").toString().toULongLong(&ok);
            if (package.isEmpty() || seen.contains(package) || (!iconsOnly && !ok))
                return {};
            seen.insert(package);
            rows.append(app);
        }
        return {}; // Interrupted or truncated output is never an inventory.
    }

    QVector<QJsonObject> AppCatalog::parseFallback(const QString &data)
    {
        if (!data.trimmed().endsWith("\nQSCEND"))
            return {};
        QVector<QJsonObject> rows;
        QHash<QString, int> packages;
        int index = -1;
        static const QRegularExpression version("^versionCode=(\\d+)(?: minSdk=(\\d+) targetSdk=(\\d+))?");
        static const QRegularExpression flags("\\benabled=(\\d+)");
        for (auto line : data.split('\n')) {
            line = line.trimmed();
            if (line.startsWith("package:")) {
                const auto name = line.mid(line.lastIndexOf('=') + 1);
                if (!line.contains('=') || name.isEmpty() || packages.contains(name))
                    return {};
                packages.insert(name, rows.size());
                rows.append(QJsonObject{ { "package", name }, { "path", line.mid(8, line.lastIndexOf('=') - 8) } });
            } else if (line.startsWith("Package [")) {
                // The hidden system copy of an updated package can appear a second time.
                const auto name = line.mid(9).section(']', 0, 0);
                index = packages.value(name, -1);
                packages.remove(name);
            } else if (index >= 0) {
                auto &row = rows[index];
                if (line.startsWith("versionCode=")) {
                    auto match = version.match(line);
                    row["code"] = match.captured(1);
                    row["min"] = match.captured(2);
                    row["target"] = match.captured(3);
                } else if (line.startsWith("versionName=") && line != "versionName=null") {
                    row["versionName"] = line.mid(12);
                } else if (line.startsWith("userId=")) {
                    row["uid"] = line.mid(7).section(' ', 0, 0);
                } else if (line.startsWith("pkgFlags=") || line.startsWith("flags=")) {
                    row["system"] = line.contains(" SYSTEM ");
                } else if (line.startsWith("User 0:")) {
                    const QString value = flags.match(line).captured(1);
                    if (!value.isEmpty() && value != "0")
                        row["enabled"] = value == "1";
                }
            }
        }
        return rows;
    }

    void AppCatalog::cancel()
    {
        if (m_command) {
            auto cmd = m_command;
            m_command = nullptr;
            cmd->disconnect(this);
            cmd->cancel();
            cmd->deleteLater();
        }
    }

    void AppCatalog::read(const QString &serial, const QString &transport)
    {
        request(serial, transport, {});
    }

    void AppCatalog::inspect(const QString &serial, const QString &transport, const QString &package)
    {
        request(serial, transport, { "inspect", package });
    }

    void AppCatalog::icons(const QString &serial, const QString &transport, const QStringList &packages)
    {
        request(serial, transport, QStringList{ "icons" } + packages.mid(0, 24));
    }

    void AppCatalog::request(const QString &serial, const QString &transport, const QStringList &extra)
    {
        cancel();
        m_extra = extra;
        m_serial = serial;
        m_transport = transport;
        query(false);
    }

    void AppCatalog::query(bool fallback)
    {
        QString script;
        QByteArray input;
        if (!fallback) {
            QFile jar(":/appcatalog.jar");
            if (!jar.open(QIODevice::ReadOnly) || !jar.size()) {
                if (m_extra.isEmpty())
                    query(true);
                else
                    emit loaded({}, text("Could not read app details"));
                return;
            }
            // Windows adb can treat binary stdin as text. Check the decoded size before starting ART.
            input = jar.readAll().toBase64() + '\n';
            script = QStringLiteral("f=/data/local/tmp/qtscrcpy-apps-%1.jar; umask 077; "
                                    "trap 'rm -f \"$f\"' EXIT; trap 'exit 1' HUP INT TERM; "
                                    "base64 -d > \"$f\" && [ \"$(wc -c < \"$f\")\" -eq %2 ] && chmod 400 \"$f\" && "
                                    "CLASSPATH=\"$f\" app_process / org.qtscrcpy.tools.AppCatalog")
                         .arg(QUuid::createUuid().toString(QUuid::Id128))
                         .arg(jar.size());
            for (const auto &arg : m_extra)
                script += " " + ToolCommand::quoted(arg);
        } else {
            script = QStringLiteral(
                "pm list packages -f --user 0 && "
                "dumpsys package packages | grep -E '^  Package \\[|^    (versionCode=|versionName=|userId=|pkgFlags=|flags=|User 0:)' ; echo QSCEND");
        }
        auto cmd = new ToolCommand(this);
        m_command = cmd;
        cmd->setOutputLimit(8 * 1024 * 1024);
        connect(cmd, &ToolCommand::completed, this, [this, cmd, fallback](ToolCommand::Outcome result) {
            m_command = nullptr;
            cmd->deleteLater();
            QVector<QJsonObject> rows;
            if (result == ToolCommand::Success && !cmd->truncated())
                rows = fallback ? parseFallback(cmd->output()) : parse(cmd->standardOutput(), m_extra.value(0) == "icons");
            if (!m_extra.isEmpty()
                && (rows.size() != m_extra.size() - 1 || (m_extra.first() == "inspect" && rows.value(0).value("package").toString() != m_extra.value(1))))
                rows.clear();
            if (!rows.isEmpty()) {
                emit loaded(rows, fallback ? text("Limited details. App labels are unavailable.") : QString());
            } else if (m_extra.isEmpty() && !fallback && result != ToolCommand::NotStarted) {
                query(true);
            } else {
                const auto reason = result == ToolCommand::Timeout      ? text("Timed out")
                                    : result == ToolCommand::NotStarted ? text("Cannot start ADB. Check its path.")
                                    : cmd->error().isEmpty()            ? text("Could not read installed apps")
                                                                        : friendlyError(cmd->error()).left(150);
                emit loaded({}, reason);
            }
        });
        cmd->startOnDevice(m_serial, m_transport, { "shell", "-T", script }, 45000, input);
    }
} // namespace batch
