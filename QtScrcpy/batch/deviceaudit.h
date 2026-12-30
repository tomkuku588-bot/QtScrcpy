#pragma once
#include "deviceinfoprovider.h"
#include <QDateTime>
#include <QVector>

namespace batch
{
    enum class Health
    {
        Normal,
        Unknown,
        Warning,
        Error
    };
    QString healthName(Health status);

    struct AuditProfile
    {
        bool hardware = true, time = true, settings = true, network = true;
        int battery = 20, temperature = 45, freeRamMiB = 256, freeDataMiB = 1024, offset = 60;
        int brightness = -1, timeoutMs = 0, animation = -1;
        QString ntp, zone, package, version;
        QString validationError() const;
        QVariantMap save() const;
        static AuditProfile load(const QVariantMap &data);
    };

    struct Finding
    {
        QString key, name, value, expected;
        Health status = Health::Normal;
    };

    struct AuditRow
    {
        DeviceInfo device;
        QString alias;
        QVector<Finding> checks;
        Health status() const;
        void add(const QString &key, const QString &name, const QString &value, const QString &expected, Health status);
        QString value(const QString &key) const;
    };

    // Each run freezes the chosen serials, transport IDs and rules before enumerating devices.
    class DeviceAudit final : public QObject
    {
        Q_OBJECT
    public:
        explicit DeviceAudit(QObject *parent);
        bool busy() const
        {
            return m_busy;
        }
        bool canceled() const
        {
            return m_canceled;
        }
        const QVector<AuditRow> &rows() const
        {
            return m_rows;
        }
        const AuditProfile &profile() const
        {
            return m_profile;
        }
        QDateTime started() const
        {
            return m_started;
        }
        void start(const QVector<DeviceInfo> &devices, const AuditProfile &profile, int parallel);
        void cancel();
        QString saveCsv(const QString &path, const QVector<int> &visible) const;
        static QString command(const AuditProfile &profile);
        static void evaluate(AuditRow &row, const AuditProfile &profile, const QString &output, qint64 startMs, qint64 endMs);
    signals:
        void progress(int completed, int total);
        void finished();

    private:
        void prepare(bool ok, const QString &error);
        void pump();
        void finish();
        DeviceInfoProvider m_list;
        AuditProfile m_profile;
        QDateTime m_started;
        QVector<AuditRow> m_rows;
        QQueue<int> m_pending;
        QHash<ToolCommand *, int> m_active;
        bool m_busy = false, m_canceled = false;
        int m_limit = 1;
    };
} // namespace batch
