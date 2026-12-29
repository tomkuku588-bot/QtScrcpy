#pragma once
#include <QDateTime>
#include <QMetaType>

namespace batch
{
    struct ApkInfo
    {
        QString package, versionName;
        quint64 code = 0;
        qint64 size = -1;
        QDateTime modified;
        bool valid() const
        {
            return !package.isEmpty();
        }
        bool unchanged(const QString &path) const;
        QString description() const;
        static bool supported();
        static ApkInfo read(const QString &path);
        static ApkInfo manifest(const QByteArray &xml);
    };
} // namespace batch
Q_DECLARE_METATYPE(batch::ApkInfo)
