#include "apklibrary.h"
#include "config.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <algorithm>

using batch::ApkLibrary;

namespace
{
    QVariantMap savedGroups()
    {
        return Config::getInstance().getBatchUiValue("ApkGroups").toMap();
    }

    void saveGroups(const QVariantMap &groups)
    {
        Config::getInstance().setBatchUiValue("ApkGroups", groups);
    }
}

QString ApkLibrary::pathKey(const QString &path)
{
    auto key = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#ifdef Q_OS_WIN
    key = key.toCaseFolded();
#endif
    return key;
}

bool ApkLibrary::available(const QString &path)
{
    const QFileInfo info(path);
    return info.suffix().compare("apk", Qt::CaseInsensitive) == 0 && info.isFile() && info.isReadable();
}

QStringList ApkLibrary::unique(const QStringList &paths)
{
    QSet<QString> seen;
    QStringList result;
    for (const auto &path : paths) {
        if (path.isEmpty())
            continue;
        const auto key = pathKey(path);
        if (!seen.contains(key)) {
            result.append(QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
            seen.insert(key);
        }
    }
    return result;
}

QStringList ApkLibrary::entries(const QString &source)
{
    if (source == "favorites" || source == "history")
        return Config::getInstance().getBatchUiValue(source == "favorites" ? "ApkFavorites" : "ApkHistory").toStringList();
    if (source.startsWith("group:"))
        return savedGroups().value(source.mid(6)).toStringList();
    QStringList paths;
    if (source.startsWith("dir:") && source.size() > 4) {
        const QDir dir(source.mid(4));
        const auto files = dir.entryInfoList({ "*.apk" }, QDir::Files | QDir::Readable | QDir::NoSymLinks, QDir::Name | QDir::IgnoreCase);
        for (const auto &file : files)
            paths.append(file.absoluteFilePath());
    }
    return paths;
}

QStringList ApkLibrary::groups()
{
    return savedGroups().keys();
}

QStringList ApkLibrary::folders()
{
    return Config::getInstance().getBatchUiValue("ApkFolders").toStringList();
}

void ApkLibrary::setFavorites(const QStringList &paths)
{
    Config::getInstance().setBatchUiValue("ApkFavorites", unique(paths));
}

void ApkLibrary::setHistory(const QStringList &paths)
{
    const QStringList history = unique(paths).mid(0, 12);
    Config::getInstance().setBatchUiValue("ApkHistory", history);
}

void ApkLibrary::remember(const QStringList &installed)
{
    if (installed.isEmpty())
        return;
    QStringList newest = installed;
    std::reverse(newest.begin(), newest.end());
    setHistory(newest + entries("history"));
}

bool ApkLibrary::saveGroup(const QString &previous, const QString &name, const QStringList &paths)
{
    auto data = savedGroups();
    const auto key = name.trimmed();
    const auto files = unique(paths);
    if (key.isEmpty() || files.isEmpty() || (key != previous && data.contains(key)))
        return false;
    if (!previous.isEmpty())
        data.remove(previous);
    data.insert(key, files);
    saveGroups(data);
    return true;
}

void ApkLibrary::removeGroup(const QString &name)
{
    auto data = savedGroups();
    data.remove(name);
    saveGroups(data);
}

void ApkLibrary::bindFolder(const QString &path, const QString &previous)
{
    QStringList paths = folders();
    paths.removeAll(previous);
    paths.prepend(path);
    Config::getInstance().setBatchUiValue("ApkFolders", unique(paths));
}

void ApkLibrary::unbindFolder(const QString &path)
{
    auto paths = folders();
    paths.removeAll(path);
    Config::getInstance().setBatchUiValue("ApkFolders", paths);
}

void ApkLibrary::relocate(const QString &previous, const QString &replacement)
{
    if (!available(replacement))
        return;
    const auto key = pathKey(previous);
    auto replace = [&](QStringList paths) {
        for (auto &path : paths) {
            if (pathKey(path) == key)
                path = replacement;
        }
        return unique(paths);
    };
    setFavorites(replace(entries("favorites")));
    setHistory(replace(entries("history")));
    auto data = savedGroups();
    for (auto it = data.begin(); it != data.end(); ++it)
        it.value() = replace(it.value().toStringList());
    saveGroups(data);
}
