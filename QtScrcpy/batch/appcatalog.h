#pragma once
#include "toolcommand.h"
#include <QJsonObject>
#include <QVector>

namespace batch
{
    class AppCatalog : public QObject
    {
        Q_OBJECT
    public:
        explicit AppCatalog(QObject *parent = nullptr) : QObject(parent) {}
        void read(const QString &serial, const QString &transport);
        void inspect(const QString &serial, const QString &transport, const QString &package);
        void icons(const QString &serial, const QString &transport, const QStringList &packages);
        void cancel();
        static QVector<QJsonObject> parse(const QByteArray &data, bool iconsOnly = false);
        static QVector<QJsonObject> parseFallback(const QString &data);
    signals:
        void loaded(const QVector<QJsonObject> &apps, const QString &warning);

    private:
        void query(bool fallback);
        void request(const QString &serial, const QString &transport, const QStringList &extra);
        QStringList m_extra;
        QString m_serial, m_transport;
        ToolCommand *m_command = nullptr;
    };
} // namespace batch
