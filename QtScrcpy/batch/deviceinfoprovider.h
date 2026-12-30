#pragma once

#include "toolcommand.h"
#include <QElapsedTimer>
#include <QHash>
#include <QQueue>
#include <QSet>

struct DeviceInfo
{
    QString serial, model, state, transport, android, ip, battery, error;
    QString bootId, hardwareSerial;
    QElapsedTimer sampleAge;
    bool recentSample() const
    {
        return sampleAge.isValid() && !sampleAge.hasExpired(60000);
    }
    static QString connection(const QString &serial);
    bool sameDevice(const DeviceInfo &other) const;
    QString manufacturer, brand, product, abi, hardware, sdk, build, patch;
    QString resolution, density, memory, storage, power, temperature, zone, locale, autoTime, ntp;
    qint64 availableRamKiB = -1, freeDataKiB = -1;
    int batteryTenthsC = -1000;
    bool online() const
    {
        return state == "device";
    }
};

class DeviceInfoProvider : public QObject
{
    Q_OBJECT
public:
    explicit DeviceInfoProvider(QObject *parent);
    enum RefreshMode
    {
        Full,
        Background
    };
    void refresh(RefreshMode mode = Full);
    void collect(const QStringList &only = {});
    QString usbPeer(const QString &serial) const;
    QStringList preferred(const QStringList &serials) const;
    void setDetailed(bool enabled)
    {
        m_detailed = enabled;
    }
    int pending() const
    {
        return int(m_jobs.size() + m_queue.size());
    }
    static void parseDetails(DeviceInfo &device, const QString &output);
    void stop();
    bool refreshing() const
    {
        return m_list != nullptr;
    }
    const QStringList &order() const
    {
        return m_order;
    }
    DeviceInfo info(const QString &serial) const
    {
        return m_info.value(serial);
    }
    static QString foregroundPackage(const QString &output);

signals:
    void refreshed(bool ok, const QString &reason);
    void infoUpdated(const QString &serial);

private:
    void pump();
    bool m_detailed = false;
    ToolCommand *m_list = nullptr;
    QSet<ToolCommand *> m_jobs;
    QQueue<QString> m_queue;
    QStringList m_order;
    QHash<QString, DeviceInfo> m_info;
    mutable QHash<QString, QString> m_peers;
};
