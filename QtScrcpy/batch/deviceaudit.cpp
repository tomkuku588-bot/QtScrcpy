#include "deviceaudit.h"
#include "batchtask.h"
#include "devicebook.h"
#include "tablecsv.h"
#include <QAbstractTableModel>
#include <QCoreApplication>
#include <QHostAddress>
#include <QRegularExpression>
#include <algorithm>

namespace batch
{
    namespace
    {
        QString text(const char *s)
        {
            return QCoreApplication::translate("BatchToolDialog", s);
        }
        QString linkName()
        {
            return text("Connection");
        }
        QString unknown()
        {
            return text("Unknown");
        }
        QString mib(qint64 kib)
        {
            return QString::number(kib / 1024) + " MiB";
        }

        void checkNumber(AuditRow &row, const QString &key, const QString &label, const QString &raw, int expected, const QString &unit, bool allowZero)
        {
            bool ok = false;
            const int value = raw.toInt(&ok);
            ok = ok && value >= (allowZero ? 0 : 1);
            const auto target = expected < 0 ? text("Observe only") : QString::number(expected) + unit;
            row.add(key, label, ok ? raw + unit : QString(), target, expected >= 0 && value != expected ? Health::Warning : Health::Normal);
        }

        void appChecks(AuditRow &row, const AuditProfile &p, const QString &output)
        {
            // A missing package is authoritative only for a complete primary-user list.
            const auto lines = output.split('\n');
            bool installed = false, enabled = false, packageList = false, enabledList = false;
            bool hasSystem = false, hasEnabledSystem = false;
            QString version;
            enum
            {
                None,
                Installed,
                Enabled,
                Versions
            } block
                = None;
            static const QRegularExpression code("^versionCode=(\\d+)\\b");
            for (auto line : lines) {
                line = line.trimmed();
                if (line == "__installed__")
                    block = Installed;
                else if (line == "__enabled__")
                    block = Enabled;
                else if (line == "__version__")
                    block = Versions;
                else if (line == "package:android" && block == Installed)
                    hasSystem = true;
                else if (line == "package:android" && block == Enabled)
                    hasEnabledSystem = true;
                else if (line == "__installed_ok__" && block == Installed)
                    packageList = hasSystem;
                else if (line == "__enabled_ok__" && block == Enabled)
                    enabledList = hasEnabledSystem;
                else if (line == "package:" + p.package) {
                    if (block == Installed)
                        installed = true;
                    if (block == Enabled)
                        enabled = true;
                } else if (block == Versions && version.isEmpty()) {
                    version = code.match(line).captured(1);
                }
            }
            if (!packageList) {
                row.add("app", p.package, {}, text("Installed and enabled"), Health::Unknown);
                return;
            }
            if (!installed) {
                row.add("missing", p.package, text("App not installed"), text("Installed and enabled"), Health::Error);
                return;
            }
            row.add(
                "app",
                p.package,
                enabledList ? (enabled ? text("App enabled") : text("App disabled")) : QString(),
                text("App enabled"),
                enabled ? Health::Normal : Health::Warning);
            row.add(
                "version",
                text("Version code"),
                version,
                p.version.isEmpty() ? text("Same across devices") : p.version,
                p.version.isEmpty() || version == p.version ? Health::Normal : Health::Warning);
        }
    } // namespace

    QString healthName(Health status)
    {
        switch (status) {
        case Health::Normal:
            return text("Normal");
        case Health::Warning:
            return text("Warning");
        case Health::Error:
            return text("Abnormal");
        default:
            return unknown();
        }
    }

    QVariantMap AuditProfile::save() const
    {
        return { { "hardware", hardware },       { "time", time },           { "settings", settings }, { "network", network }, { "battery", battery },
                 { "temperature", temperature }, { "ram", freeRamMiB },      { "data", freeDataMiB },  { "offset", offset },   { "brightness", brightness },
                 { "timeout", timeoutMs },       { "animation", animation }, { "ntp", ntp },           { "zone", zone },       { "package", package },
                 { "version", version } };
    }

    AuditProfile AuditProfile::load(const QVariantMap &data)
    {
        AuditProfile p;
        p.hardware = data.value("hardware", true).toBool();
        p.time = data.value("time", true).toBool();
        p.settings = data.value("settings", true).toBool();
        p.network = data.value("network", true).toBool();
        p.battery = qBound(1, data.value("battery", p.battery).toInt(), 100);
        p.temperature = qBound(1, data.value("temperature", p.temperature).toInt(), 100);
        p.freeRamMiB = qBound(1, data.value("ram", p.freeRamMiB).toInt(), 1048576);
        p.freeDataMiB = qBound(1, data.value("data", p.freeDataMiB).toInt(), 1048576);
        p.offset = qBound(1, data.value("offset", p.offset).toInt(), 86400);
        p.brightness = qBound(-1, data.value("brightness", -1).toInt(), 255);
        p.timeoutMs = qMax(0, data.value("timeout").toInt());
        p.animation = qBound(-1, data.value("animation", -1).toInt(), 1);
        p.ntp = data.value("ntp").toString();
        p.zone = data.value("zone").toString();
        p.package = data.value("package").toString();
        p.version = data.value("version").toString();
        return p.validationError().isEmpty() ? p : AuditProfile();
    }

    QString AuditProfile::validationError() const
    {
        if (!package.isEmpty()) {
            Task task;
            task.action = Action::Enable;
            task.serial = "audit";
            task.target = package;
            if (package.size() > 255 || !task.validationError().isEmpty())
                return text("Invalid package name");
        }
        if (!version.isEmpty() && (package.isEmpty() || !QRegularExpression("^(0|[1-9][0-9]{0,19})$").match(version).hasMatch()))
            return text("Enter a package and a numeric version code");
        if (time && !ntp.isEmpty() && !QRegularExpression("^[a-zA-Z0-9.:-]{1,253}$").match(ntp).hasMatch())
            return text("Enter an NTP host name or IP address");
        return {};
    }

    Health AuditRow::status() const
    {
        Health level = checks.isEmpty() ? Health::Unknown : Health::Normal;
        for (const auto &c : checks)
            level = qMax(level, c.status);
        return level;
    }

    void AuditRow::add(const QString &key, const QString &name, const QString &value, const QString &expected, Health status)
    {
        Finding item;
        item.key = key;
        item.name = name;
        item.value = value.isEmpty() ? unknown() : value;
        item.expected = expected;
        item.status = value.isEmpty() ? Health::Unknown : status;
        checks.append(item);
    }

    QString AuditRow::value(const QString &key) const
    {
        for (const auto &check : checks)
            if (check.key == key)
                return check.value;
        return {};
    }

    QString DeviceAudit::command(const AuditProfile &p)
    {
        if (!p.validationError().isEmpty())
            return {};
        QString cmd = "echo __qsc_audit__; echo boot=$(cat /proc/sys/kernel/random/boot_id 2>/dev/null); echo physical=$(getprop ro.serialno); ";
        if (p.hardware)
            cmd += "dumpsys battery; grep -E '^Mem(Total|Available):' /proc/meminfo; df -k /data; ";
        if (p.time)
            cmd += "echo ntp=$(settings get global ntp_server); echo automatic=$(settings get global auto_time); echo zone=$(getprop persist.sys.timezone); ";
        if (p.settings)
            cmd += "echo brightness=$(settings get system screen_brightness); echo timeout=$(settings get system screen_off_timeout); "
                   "echo window=$(settings get global window_animation_scale); echo transition=$(settings get global transition_animation_scale); "
                   "echo animator=$(settings get global animator_duration_scale); echo proxy=$(settings get global http_proxy); ";
        if (p.network)
            cmd += "ip -o -4 addr show up scope global && echo __network_ok__; ";
        if (!p.package.isEmpty()) {
            cmd += "echo __installed__; pm list packages --user 0 && echo __installed_ok__; "
                   "echo __enabled__; pm list packages -e --user 0 && echo __enabled_ok__; "
                   "echo __version__; dumpsys package "
                   + ToolCommand::quoted(p.package) + " | grep -E '^ *versionCode='; ";
        }
        if (p.time)
            cmd += "echo clock=$(date +%s); ";
        return cmd + "echo __qsc_done__";
    }

    void DeviceAudit::evaluate(AuditRow &row, const AuditProfile &p, const QString &raw, qint64 startMs, qint64 endMs)
    {
        auto &d = row.device;
        const auto output = QString(raw).replace("\r\n", "\n").trimmed();
        if (!output.startsWith("__qsc_audit__\n") || !output.endsWith("\n__qsc_done__")) {
            row.add("read", text("Device read"), text("Incomplete response"), {}, Health::Unknown);
            return;
        }
        DeviceInfoProvider::parseDetails(d, output);
        QHash<QString, QString> values;
        for (const auto &line : output.split('\n')) {
            const int pos = line.indexOf('=');
            if (pos > 0 && pos < 20)
                values.insert(line.left(pos), line.mid(pos + 1).trimmed().left(256));
        }

        if (p.hardware) {
            const int level = d.battery.toInt();
            row.add(
                "battery",
                text("Battery"),
                d.battery.isEmpty() ? QString() : d.battery + "%",
                QString("≥ %1%").arg(p.battery),
                level >= p.battery      ? Health::Normal
                : 2 * level < p.battery ? Health::Error
                                        : Health::Warning);
            row.add(
                "temperature",
                text("Battery temperature"),
                d.temperature,
                QString("≤ %1 °C").arg(p.temperature),
                d.batteryTenthsC <= p.temperature * 10         ? Health::Normal
                : d.batteryTenthsC >= (p.temperature + 5) * 10 ? Health::Error
                                                               : Health::Warning);
            auto capacity = [&](const QString &key, const QString &name, qint64 available, int minimum) {
                const auto threshold = qint64(minimum) * 1024;
                row.add(
                    key,
                    name,
                    available < 0 ? QString() : mib(available),
                    "≥ " + mib(threshold),
                    available >= threshold      ? Health::Normal
                    : available < threshold / 2 ? Health::Error
                                                : Health::Warning);
            };
            capacity("ram", text("Available RAM"), d.availableRamKiB, p.freeRamMiB);
            capacity("data", text("Free storage"), d.freeDataKiB, p.freeDataMiB);
        }
        const auto observe = text("Observe only");
        if (p.time) {
            const auto ntp = values.value("ntp");
            row.add(
                "ntp_server",
                text("NTP server"),
                ntp == "null" ? text("System default") : ntp,
                p.ntp.isEmpty() ? observe : p.ntp,
                p.ntp.isEmpty() || ntp.compare(p.ntp, Qt::CaseInsensitive) == 0 ? Health::Normal : Health::Warning);
            const auto automatic = values.value("automatic");
            row.add(
                "auto_time",
                text("Automatic time"),
                automatic == "1"   ? text("Enabled")
                : automatic == "0" ? text("Disabled")
                                   : QString(),
                text("Enabled"),
                automatic == "1" ? Health::Normal : Health::Warning);
            const auto zone = values.value("zone");
            row.add(
                "zone", text("Time zone"), zone, p.zone.isEmpty() ? observe : p.zone, p.zone.isEmpty() || zone == p.zone ? Health::Normal : Health::Warning);
            bool valid = false;
            const auto epoch = values.value("clock").toLongLong(&valid);
            const auto delta = epoch > 0 ? epoch - (startMs + (endMs - startMs) / 2) / 1000 : 0;
            const bool reliable = valid && epoch > 0 && endMs >= startMs && endMs - startMs < 5000;
            row.add(
                "clock",
                text("Clock offset"),
                reliable ? QString::number(delta) + " s" : QString(),
                QString("± %1 s").arg(p.offset),
                qAbs(delta) <= p.offset      ? Health::Normal
                : qAbs(delta) > p.offset * 2 ? Health::Error
                                             : Health::Warning);
        }
        if (p.settings) {
            checkNumber(row, "screen_brightness", text("Brightness"), values.value("brightness"), p.brightness, {}, true);
            checkNumber(row, "screen_off_timeout", text("Screen timeout"), values.value("timeout"), p.timeoutMs ? p.timeoutMs : -1, " ms", false);
            auto animation = [&](const QString &key, const QString &label, const QString &raw) {
                bool ok = false;
                const auto n = raw.toDouble(&ok);
                row.add(
                    key,
                    label,
                    ok && qIsFinite(n) && n >= 0 ? raw : QString(),
                    p.animation < 0 ? observe : QString::number(p.animation),
                    p.animation < 0 || n == p.animation ? Health::Normal : Health::Warning);
            };
            animation("window_animation_scale", text("Window anim"), values.value("window"));
            animation("transition_animation_scale", text("Transition anim"), values.value("transition"));
            animation("animator_duration_scale", text("Animator anim"), values.value("animator"));
            const auto proxy = values.value("proxy");
            const bool off = proxy == "null" || proxy == ":0";
            row.add(
                "http_proxy",
                text("HTTP proxy"),
                off               ? text("Not set")
                : proxy.isEmpty() ? QString()
                                  : text("Configured"),
                text("Not set"),
                off ? Health::Normal : Health::Warning);
        }
        if (p.network) {
            QStringList addresses;
            static const QRegularExpression address("\\binet\\s+([0-9.]+)/\\d+");
            auto it = address.globalMatch(output);
            while (it.hasNext()) {
                const auto ip = it.next().captured(1);
                const QHostAddress host(ip);
                if (!host.isNull() && !host.isLoopback() && host != QHostAddress::AnyIPv4)
                    addresses << ip;
            }
            const bool complete = output.contains("\n__network_ok__\n");
            row.add(
                "network",
                text("Network"),
                !complete             ? QString()
                : addresses.isEmpty() ? text("No IPv4 address")
                                      : addresses.join(", "),
                text("Active IPv4 interface"),
                addresses.isEmpty() ? Health::Warning : Health::Normal);
        }
        if (!p.package.isEmpty())
            appChecks(row, p, output);
    }

    DeviceAudit::DeviceAudit(QObject *parent) : QObject(parent), m_list(this)
    {
        connect(&m_list, &DeviceInfoProvider::refreshed, this, &DeviceAudit::prepare);
    }

    void DeviceAudit::start(const QVector<DeviceInfo> &devices, const AuditProfile &profile, int parallel)
    {
        if (m_busy || devices.isEmpty() || !profile.validationError().isEmpty())
            return;
        m_started = QDateTime::currentDateTime();
        m_profile = profile;
        m_rows.clear();
        m_busy = true;
        m_canceled = false;
        m_limit = qBound(1, parallel, 16);
        QSet<QString> seen;
        for (const auto &device : devices) {
            if (seen.contains(device.serial))
                continue;
            seen.insert(device.serial);
            AuditRow row;
            row.device.serial = device.serial;
            row.device.transport = device.transport;
            row.device.state = device.state;
            row.alias = DeviceBook::alias(device.serial);
            m_rows.append(row);
        }
        m_list.refresh();
        emit progress(0, m_rows.size());
    }

    void DeviceAudit::prepare(bool ok, const QString &error)
    {
        for (int i = 0; i < m_rows.size(); ++i) {
            auto &row = m_rows[i];
            const auto current = m_list.info(row.device.serial);
            const auto expected = text("Online");
            if (!ok) {
                row.add("link", linkName(), error.left(140), expected, Health::Unknown);
            } else if (!current.online()) {
                const auto state = current.state;
                const bool unauthorized = state == "unauthorized" || state == "authorizing";
                row.add(
                    "link",
                    linkName(),
                    unauthorized                            ? text("Awaiting authorization")
                    : state.isEmpty() || state == "offline" ? text("Offline")
                                                            : state,
                    expected,
                    Health::Error);
            } else if (row.device.transport != current.transport || !row.device.online()) {
                row.add("link", linkName(), text("Connection changed. Read the device again."), expected, Health::Unknown);
            } else {
                row.device = current;
                row.add("link", linkName(), DeviceInfo::connection(current.serial) + " · " + expected, expected, Health::Normal);
                m_pending.enqueue(i);
            }
        }
        pump();
    }

    void DeviceAudit::pump()
    {
        if (!m_busy || m_list.refreshing())
            return;
        while (m_active.size() < m_limit && !m_pending.isEmpty()) {
            const int index = m_pending.dequeue();
            const auto &device = m_rows.at(index).device;
            auto cmd = new ToolCommand(this);
            cmd->setOutputLimit(1024 * 1024);
            m_active.insert(cmd, index);
            const auto startMs = QDateTime::currentMSecsSinceEpoch();
            connect(cmd, &ToolCommand::completed, this, [this, cmd, startMs](ToolCommand::Outcome outcome) {
                auto &row = m_rows[m_active.take(cmd)];
                cmd->deleteLater();
                if (outcome == ToolCommand::Success && !cmd->truncated())
                    evaluate(row, m_profile, cmd->output(), startMs, QDateTime::currentMSecsSinceEpoch());
                else {
                    const auto message = outcome == ToolCommand::Timeout ? text("Timed out")
                                         : cmd->truncated()              ? text("Incomplete response")
                                         : cmd->error().isEmpty()        ? text("Command failed")
                                                                         : friendlyError(cmd->error()).left(140);
                    row.add("read", text("Device read"), message, {}, Health::Unknown);
                }
                QTimer::singleShot(0, this, &DeviceAudit::pump);
            });
            cmd->startOnDevice(device.serial, device.transport, { "shell", command(m_profile) }, 20000);
        }
        if (m_active.isEmpty() && m_pending.isEmpty())
            finish();
        else
            emit progress(m_rows.size() - m_active.size() - m_pending.size(), m_rows.size());
    }

    void DeviceAudit::cancel()
    {
        if (!m_busy)
            return;
        m_canceled = true;
        const bool listing = m_list.refreshing();
        m_list.stop();
        for (auto cmd : m_active.keys()) {
            cmd->disconnect(this);
            cmd->cancel();
            cmd->deleteLater();
            m_pending.enqueue(m_active.value(cmd));
        }
        m_active.clear();
        if (listing)
            for (int i = 0; i < m_rows.size(); ++i)
                m_pending.enqueue(i);
        while (!m_pending.isEmpty())
            m_rows[m_pending.dequeue()].add("read", text("Device read"), text("Canceled"), {}, Health::Unknown);
        finish();
    }

    QString DeviceAudit::saveCsv(const QString &path, const QVector<int> &visible) const
    {
        // Keep only indices into the immutable report, even for thousands of checks.
        class Report : public QAbstractTableModel
        {
        public:
            const QVector<AuditRow> &rows;
            const QString stamp;
            QVector<QPair<int, int>> entries;
            Report(const QVector<AuditRow> &source, const QString &stamp) : rows(source), stamp(stamp) {}
            int rowCount(const QModelIndex &parent = {}) const override
            {
                return parent.isValid() ? 0 : entries.size();
            }
            int columnCount(const QModelIndex &parent = {}) const override
            {
                return parent.isValid() ? 0 : 9;
            }
            QVariant data(const QModelIndex &idx, int role) const override
            {
                if (!idx.isValid() || role != Qt::DisplayRole)
                    return {};
                const auto &entry = entries.at(idx.row());
                const auto &row = rows.at(entry.first);
                const auto &c = row.checks.at(entry.second);
                switch (idx.column()) {
                case 0:
                    return stamp;
                case 1:
                    return row.device.serial;
                case 2:
                    return row.alias;
                case 3:
                    return DeviceInfo::connection(row.device.serial);
                case 4:
                    return healthName(row.status());
                case 5:
                    return c.name;
                case 6:
                    return healthName(c.status);
                case 7:
                    return c.value;
                case 8:
                    return c.expected;
                default:
                    return {};
                }
            }
        };
        Report report(m_rows, m_started.toString(Qt::ISODate));
        for (int i : visible)
            if (i >= 0 && i < m_rows.size())
                for (int j = 0; j < m_rows.at(i).checks.size(); ++j)
                    report.entries.append(qMakePair(i, j));
        if (m_busy || report.entries.isEmpty())
            return text("No matching devices");
        const QStringList titles{ text("Check time"), text("Device"),       text("Alias"),         text("Connection"), text("Status"),
                                  text("Check item"), text("Check status"), text("Current value"), text("Expected") };
        return saveTableCsv(path, titles.join(','), &report);
    }

    void DeviceAudit::finish()
    {
        QSet<QString> codes;
        QVector<DeviceInfo> usb;
        for (const auto &row : m_rows) {
            if (DeviceInfo::connection(row.device.serial) == "USB")
                usb.append(row.device);
            const auto version = row.value("version");
            if (!version.isEmpty() && version != unknown())
                codes.insert(version);
        }
        for (auto &row : m_rows) {
            if (m_profile.version.isEmpty() && codes.size() > 1)
                for (auto &finding : row.checks)
                    if (finding.key == "version" && finding.status == Health::Normal)
                        finding.status = Health::Warning;
            if (DeviceInfo::connection(row.device.serial) == "Wi-Fi")
                for (const auto &other : usb)
                    if (row.device.sameDevice(other)) {
                        row.add("duplicate", linkName(), text("Also on USB") + " · " + other.serial, text("One connection per device"), Health::Warning);
                        break;
                    }
        }
        m_busy = false;
        emit finished();
    }
} // namespace batch
