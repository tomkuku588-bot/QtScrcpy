#include "deviceinfoprovider.h"
#include <QRegularExpression>

DeviceInfoProvider::DeviceInfoProvider(QObject *parent) : QObject(parent) {}

QString DeviceInfo::connection(const QString &serial)
{
    if (serial.startsWith("emulator-"))
        return "EMU";
    if (serial.contains(':') || serial.contains("._adb-tls-connect.") || serial.contains("._adb._tcp"))
        return "Wi-Fi";
    return "USB";
}

bool DeviceInfo::sameDevice(const DeviceInfo &other) const
{
    if (!online() || !other.online())
        return false;
    if (!bootId.isEmpty() && !other.bootId.isEmpty())
        return bootId == other.bootId;
    // No model or IP heuristics. Require the USB serial to match the physical serial on both connections.
    return hardwareSerial.size() >= 6 && hardwareSerial == other.hardwareSerial && hardwareSerial != "unknown" && hardwareSerial != "0123456789ABCDEF"
           && hardwareSerial != "0000000000000000" && (hardwareSerial == serial || hardwareSerial == other.serial);
}

QString DeviceInfoProvider::usbPeer(const QString &serial) const
{
    if (DeviceInfo::connection(serial) != "Wi-Fi")
        return {};
    const auto cached = m_peers.constFind(serial);
    if (cached != m_peers.constEnd())
        return cached.value();
    const auto wifi = info(serial);
    QString peer;
    for (const auto &id : m_order) {
        if (DeviceInfo::connection(id) == "USB" && wifi.sameDevice(info(id))) {
            if (!peer.isEmpty()) {
                peer.clear();
                break;
            }
            peer = id;
        }
    }
    m_peers.insert(serial, peer);
    return peer;
}

QStringList DeviceInfoProvider::preferred(const QStringList &serials) const
{
    QStringList result;
    const QSet<QString> selected(serials.cbegin(), serials.cend());
    for (const auto &id : serials) {
        const auto peer = usbPeer(id);
        if (peer.isEmpty() || !selected.contains(peer))
            result << id;
    }
    return result;
}

void DeviceInfoProvider::stop()
{
    m_queue.clear();
    if (m_list)
        m_jobs.insert(m_list);
    m_list = nullptr;
    const auto jobs = m_jobs;
    m_jobs.clear();
    for (auto cmd : jobs) {
        cmd->disconnect(this);
        cmd->cancel();
        cmd->deleteLater();
    }
}

void DeviceInfoProvider::refresh(RefreshMode mode)
{
    stop();
    auto cmd = new ToolCommand(this);
    m_list = cmd;
    connect(cmd, &ToolCommand::completed, this, [this, cmd, mode](ToolCommand::Outcome status) {
        m_list = nullptr;
        cmd->deleteLater();
        const auto lines = cmd->output().split('\n');
        if (status != ToolCommand::Success || cmd->truncated() || !cmd->output().contains("List of devices attached")) {
            emit refreshed(false, cmd->detail().isEmpty() ? tr("Check the ADB path and connection") : cmd->detail());
            return;
        }
        static const QRegularExpression re("^(\\S+)\\s+(device|offline|unauthorized|authorizing|recovery|sideload|bootloader)\\b");
        static const QRegularExpression model("\\bmodel:(\\S+)");
        static const QRegularExpression transport("\\btransport_id:(\\d+)");
        QHash<QString, DeviceInfo> current;
        m_order.clear();
        for (const auto &line : lines) {
            const auto match = re.match(line.trimmed());
            if (!match.hasMatch() || current.contains(match.captured(1)))
                continue;
            DeviceInfo info;
            info.serial = match.captured(1);
            info.state = match.captured(2);
            info.model = model.match(line).captured(1);
            info.transport = transport.match(line).captured(1);
            const auto previous = m_info.value(info.serial);
            if (info.online() && previous.online() && !info.transport.isEmpty() && previous.transport == info.transport) {
                info.bootId = previous.bootId;
                info.hardwareSerial = previous.hardwareSerial;
                // Always check connection state. Reuse only recent successful background samples
                // on the same ADB transport, never a manual read or task preflight.
                if (mode == Background && !m_detailed && previous.recentSample())
                    info = previous;
            }
            m_order.append(info.serial);
            current.insert(info.serial, info);
        }
        m_info.swap(current);
        m_peers.clear();
        emit refreshed(true, {});
    });
    cmd->start({}, { "devices", "-l" }, 10000);
}

void DeviceInfoProvider::collect(const QStringList &only)
{
    if (pending() || refreshing())
        return;
    const QSet<QString> targets(only.cbegin(), only.cend());
    for (const auto &s : m_order) {
        const auto &device = m_info.constFind(s).value();
        const bool requested = targets.isEmpty() ? (m_detailed || !device.recentSample()) : targets.contains(s);
        if (device.online() && requested)
            m_queue.enqueue(s);
    }
    pump();
}

namespace
{
    QString infoCommand(bool detailed)
    {
        // Keep each property on its own line, even on devices with missing properties.
        QString command = "prop() { echo \"$1=$(getprop \"$2\")\"; }; "
                          "prop model ro.product.model; prop android ro.build.version.release; "
                          "prop physical ro.serialno; echo \"boot=$(cat /proc/sys/kernel/random/boot_id 2>/dev/null)\"; "
                          "prop ip dhcp.wlan0.ipaddress; dumpsys battery; ";
        if (detailed) {
            command += "prop brand ro.product.brand; prop manufacturer ro.product.manufacturer; "
                       "prop product ro.product.device; prop abi ro.product.cpu.abi; "
                       "prop hardware ro.hardware; prop sdk ro.build.version.sdk; "
                       "prop build ro.build.display.id; prop patch ro.build.version.security_patch; "
                       "prop timezone persist.sys.timezone; prop locale persist.sys.locale; "
                       "echo \"ntp=$(settings get global ntp_server)\"; echo \"autoTime=$(settings get global auto_time)\"; "
                       "wm size; wm density; grep -E '^Mem(Total|Available):' /proc/meminfo; df -k /data; "
                       "ip -o -4 addr show dev wlan0; ";
        }
        // A missing optional service must not hide the other fields.
        return command + "echo end=1";
    }

    QString gib(qint64 kib)
    {
        return QString::number(kib / 1048576.0, 'f', 1) + " GiB";
    }
} // namespace

void DeviceInfoProvider::parseDetails(DeviceInfo &d, const QString &output)
{
    QHash<QString, QString> values;
    static const QRegularExpression field("^([A-Za-z][A-Za-z ]*)[:=]\\s*(.*)$");
    static const QRegularExpression disk("\\s(\\d+)\\s+\\d+\\s+(\\d+)\\s+\\d+%\\s+/data\\s*$");
    static const QRegularExpression inet("\\binet\\s+([0-9.]+)/\\d+");
    for (const auto &line : output.split('\n')) {
        const auto match = field.match(line.trimmed());
        if (match.hasMatch()) {
            values.insert(match.captured(1), match.captured(2).trimmed());
            continue;
        }
        const auto storage = disk.match(line);
        if (storage.hasMatch()) {
            bool ok = false;
            const auto free = storage.captured(2).toLongLong(&ok);
            const auto total = storage.captured(1).toLongLong();
            if (ok && total > 0 && free <= total) {
                d.freeDataKiB = free;
                d.storage = gib(free) + " / " + gib(total);
            }
        }
        const auto address = inet.match(line);
        if (address.hasMatch())
            d.ip = address.captured(1);
    }
    if (!values.value("model").isEmpty())
        d.model = values.value("model");
    d.android = values.value("android");
    d.hardwareSerial = values.value("physical");
    static const QRegularExpression uuid("^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$");
    const auto boot = values.value("boot").toLower();
    if (uuid.match(boot).hasMatch() && boot != "00000000-0000-0000-0000-000000000000")
        d.bootId = boot;
    if (d.ip.isEmpty())
        d.ip = values.value("ip");
    if (d.ip.isEmpty() && d.serial.count(':') == 1)
        d.ip = d.serial.section(':', 0, 0);
    d.manufacturer = values.value("manufacturer");
    d.brand = values.value("brand");
    d.product = values.value("product");
    d.abi = values.value("abi");
    d.hardware = values.value("hardware");
    d.sdk = values.value("sdk");
    d.build = values.value("build");
    d.patch = values.value("patch");
    d.resolution = values.value("Override size", values.value("Physical size"));
    d.density = values.value("Override density", values.value("Physical density"));
    d.zone = values.value("timezone");
    d.locale = values.value("locale");
    d.ntp = values.value("ntp");
    if (d.ntp == "null")
        d.ntp = tr("System default");
    if (values.value("autoTime") == "1")
        d.autoTime = tr("On");
    else if (values.value("autoTime") == "0")
        d.autoTime = tr("Off");

    bool ok = false;
    const int scale = values.value("scale", "100").toInt();
    const int level = values.value("level").toInt(&ok);
    if (ok && scale > 0 && level >= 0 && level <= scale)
        d.battery = QString::number(qRound(100.0 * level / scale));
    const int temp = values.value("temperature").toInt(&ok);
    if (ok && temp >= -500 && temp <= 1200) {
        d.batteryTenthsC = temp;
        d.temperature = QString::number(temp / 10.0, 'f', 1) + QStringLiteral(" °C");
    }
    switch (values.value("status").toInt()) {
    case 2:
        d.power = tr("Charging");
        break;
    case 3:
        d.power = tr("Discharging");
        break;
    case 4:
        d.power = tr("Not charging");
        break;
    case 5:
        d.power = tr("Full");
        break;
    }
    const auto total = values.value("MemTotal").section(' ', 0, 0).toLongLong();
    const auto available = values.value("MemAvailable").section(' ', 0, 0).toLongLong(&ok);
    if (total > 0) {
        d.availableRamKiB = ok && available >= 0 && available <= total ? available : -1;
        d.memory = (d.availableRamKiB >= 0 ? gib(available) + " / " : QString()) + gib(total);
    }
    if (d.android.isEmpty() && values.value("model").isEmpty() && d.battery.isEmpty() && d.sdk.isEmpty())
        d.error = tr("Info unavailable");
}

void DeviceInfoProvider::pump()
{
    while (m_jobs.size() < 3 && !m_queue.isEmpty()) {
        const QString serial = m_queue.dequeue();
        auto cmd = new ToolCommand(this);
        m_jobs.insert(cmd);
        connect(cmd, &ToolCommand::completed, this, [this, cmd, serial](ToolCommand::Outcome status) {
            cmd->deleteLater();
            m_jobs.remove(cmd);
            DeviceInfo device;
            device.serial = serial;
            device.state = m_info.value(serial).state;
            device.transport = m_info.value(serial).transport;
            device.model = m_info.value(serial).model;
            if (status == ToolCommand::Success && !cmd->truncated())
                parseDetails(device, cmd->output());
            else
                device.error = tr("Info unavailable");
            if (device.error.isEmpty())
                device.sampleAge.start();
            m_info.insert(serial, device);
            m_peers.clear();
            emit infoUpdated(serial);
            QTimer::singleShot(0, this, &DeviceInfoProvider::pump);
        });
        cmd->startOnDevice(serial, info(serial).transport, { "shell", infoCommand(m_detailed) }, m_detailed ? 15000 : 10000);
    }
}

QString DeviceInfoProvider::foregroundPackage(const QString &output)
{
    static const QRegularExpression re("(?:ResumedActivity|mCurrentFocus|mFocusedApp|ACTIVITY)[^\\n]*?\\s"
                                       "([A-Za-z][A-Za-z0-9_]*(?:\\.[A-Za-z0-9_]+)+)/");
    return re.match(output).captured(1);
}
