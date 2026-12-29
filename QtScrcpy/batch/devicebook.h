#pragma once
#include <QDateTime>
#include <QMap>
#include <QStringList>
#include <QVariant>

class DeviceInfoProvider;

struct SavedDevice
{
    QString model;
    QString group;
    QStringList tags;
    QString lastResult;
    QDateTime operated;
    QVariantList snapshots;
    QDateTime seen;
    bool favorite = false;
};

// Only devices previously seen in ADB's authorized "device" state enter this list.
class DeviceBook
{
public:
    DeviceBook();
    void observe(const DeviceInfoProvider &devices);
    void setGroup(const QStringList &serials, const QString &group);
    void setTags(const QStringList &serials, const QString &input);
    void recordResults(const QMap<QString, QString> &summaries);
    void snapshot(const QString &serial, const QVariantMap &fields);
    void setFavorite(const QStringList &serials, bool favorite);
    void forget(const QString &serial);
    bool canReconnect(const QString &serial) const;
    QStringList groups() const;
    QStringList serials() const
    {
        return m_saved.keys();
    }
    SavedDevice entry(const QString &serial) const
    {
        return m_saved.value(serial);
    }
    bool matches(const QString &serial, const QString &filter) const;
    static QString alias(const QString &serial);

private:
    void save();
    QMap<QString, SavedDevice> m_saved;
};
