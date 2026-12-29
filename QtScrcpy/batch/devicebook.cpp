#include "devicebook.h"
#include "config.h"
#include "deviceinfoprovider.h"
#include <QHostAddress>
#include <QRegularExpression>

namespace
{
    const auto bookKey = QStringLiteral("DeviceBookV1");
}

DeviceBook::DeviceBook()
{
    const auto saved = Config::getInstance().getBatchUiValue(bookKey).toMap();
    for (auto it = saved.constBegin(); it != saved.constEnd(); ++it) {
        auto values = it.value().toMap();
        SavedDevice d;
        d.seen = values.value("seen").toDateTime();
        d.model = values.value("model").toString();
        d.group = values.value("group").toString();
        d.tags = values.value("tags").toStringList();
        d.lastResult = values.value("result").toString();
        d.operated = values.value("operated").toDateTime();
        d.snapshots = values.value("snapshots").toList();
        d.favorite = values.value("favorite").toBool();
        if (!it.key().isEmpty() && d.seen.isValid())
            m_saved.insert(it.key(), d);
    }
}

void DeviceBook::save()
{
    QVariantMap data;
    for (auto it = m_saved.constBegin(); it != m_saved.constEnd(); ++it) {
        const auto &d = it.value();
        data.insert(
            it.key(),
            QVariantMap{ { "model", d.model },
                         { "group", d.group },
                         { "favorite", d.favorite },
                         { "seen", d.seen },
                         { "tags", d.tags },
                         { "result", d.lastResult },
                         { "operated", d.operated },
                         { "snapshots", d.snapshots } });
    }
    Config::getInstance().setBatchUiValue(bookKey, data);
}

void DeviceBook::observe(const DeviceInfoProvider &devices)
{
    const auto now = QDateTime::currentDateTimeUtc();
    bool changed = false;
    for (const auto &serial : devices.order()) {
        const auto info = devices.info(serial);
        if (!info.online())
            continue;
        auto &d = m_saved[serial];
        if (!d.seen.isValid() || d.seen.secsTo(now) >= 60 || now < d.seen || (!info.model.isEmpty() && d.model != info.model)) {
            if (!info.model.isEmpty())
                d.model = info.model;
            d.seen = now;
            changed = true;
        }
    }
    if (changed)
        save();
}

void DeviceBook::setGroup(const QStringList &serials, const QString &group)
{
    for (const auto &serial : serials)
        if (m_saved.contains(serial))
            m_saved[serial].group = group.trimmed();
    save();
}

void DeviceBook::setTags(const QStringList &serials, const QString &input)
{
    auto tags = input.split(QRegularExpression("[,，;；\\s]+"), Qt::SkipEmptyParts);
    tags.removeDuplicates();
    for (const auto &s : serials)
        if (m_saved.contains(s))
            m_saved[s].tags = tags;
    save();
}

void DeviceBook::recordResults(const QMap<QString, QString> &summaries)
{
    for (auto it = summaries.cbegin(); it != summaries.cend(); ++it) {
        if (!m_saved.contains(it.key()))
            continue;
        auto &entry = m_saved[it.key()];
        entry.lastResult = it.value();
        entry.operated = QDateTime::currentDateTimeUtc();
    }
    if (!summaries.isEmpty())
        save();
}

void DeviceBook::snapshot(const QString &serial, const QVariantMap &fields)
{
    if (!m_saved.contains(serial) || fields.isEmpty())
        return;
    auto &history = m_saved[serial].snapshots;
    history.prepend(QVariantMap{ { "time", QDateTime::currentDateTimeUtc() }, { "fields", fields } });
    while (history.size() > 10)
        history.removeLast();
    save();
}

void DeviceBook::setFavorite(const QStringList &serials, bool favorite)
{
    for (const auto &serial : serials)
        if (m_saved.contains(serial))
            m_saved[serial].favorite = favorite;
    save();
}

void DeviceBook::forget(const QString &serial)
{
    if (m_saved.remove(serial))
        save();
}

bool DeviceBook::canReconnect(const QString &serial) const
{
    if (!entry(serial).favorite)
        return false;
    static const QRegularExpression endpoint("^([0-9]{1,3}(?:\\.[0-9]{1,3}){3}):([1-9][0-9]{0,4})$");
    const auto match = endpoint.match(serial);
    if (!match.hasMatch() || match.captured(2).toInt() > 65535)
        return false;
    const QHostAddress host(match.captured(1));
    return host.protocol() == QAbstractSocket::IPv4Protocol && host.toString() == match.captured(1) && !host.isMulticast() && host != QHostAddress::AnyIPv4
           && host != QHostAddress::Broadcast;
}

QStringList DeviceBook::groups() const
{
    QStringList names;
    for (const auto &d : m_saved)
        if (!d.group.isEmpty() && !names.contains(d.group))
            names << d.group;
    names.sort(Qt::CaseInsensitive);
    return names;
}

bool DeviceBook::matches(const QString &serial, const QString &filter) const
{
    const auto d = entry(serial);
    return filter.isEmpty() || (filter == "favorites" && d.favorite) || filter == "group/" + d.group;
}

QString DeviceBook::alias(const QString &serial)
{
    const QString name = Config::getInstance().getNickName(serial);
    return name == "Phone" ? QString() : name;
}
