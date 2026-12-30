#pragma once

#include <QStringList>

namespace batch
{
    // Sources are stable across restarts and independent of translated labels.
    class ApkLibrary
    {
    public:
        static QString pathKey(const QString &path);
        static bool available(const QString &path);
        static QStringList unique(const QStringList &paths);
        static QStringList entries(const QString &source);
        static QStringList groups();
        static QStringList folders();
        static void remember(const QStringList &installed);
        static void setFavorites(const QStringList &paths);
        static void setHistory(const QStringList &paths);
        static bool saveGroup(const QString &previous, const QString &name, const QStringList &paths);
        static void removeGroup(const QString &name);
        static void bindFolder(const QString &path, const QString &previous = {});
        static void unbindFolder(const QString &path);
        static void relocate(const QString &previous, const QString &replacement);
    };
}
