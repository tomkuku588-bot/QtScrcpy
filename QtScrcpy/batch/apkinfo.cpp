#include "apkinfo.h"
#include <QFileInfo>
#include <QRegularExpression>
#include <QtEndian>
#if __has_include(<QtGui/private/qzipreader_p.h>)
#include <QtGui/private/qzipreader_p.h>
#define QSC_ZIP_READER
#elif __has_include(<QtCore/private/qzipreader_p.h>)
#include <QtCore/private/qzipreader_p.h>
#define QSC_ZIP_READER
#endif

namespace batch
{
    namespace
    {
        const int MaxManifest = 4 * 1024 * 1024;

        // Android resource XML chunks carry offsets relative to their own header.
        // Read only the string pool and the root element, never extract the APK.
        struct Xml
        {
            const char *p;
            quint16 u16(int pos) const
            {
                return qFromLittleEndian<quint16>(p + pos);
            }
            quint32 u32(int pos) const
            {
                return qFromLittleEndian<quint32>(p + pos);
            }
        };

        struct Pool
        {
            int base = 0, end = 0, offsets = 0, strings = 0;
            bool init(Xml x, int pos, int header, int size)
            {
                if (header < 28 || x.u32(pos + 20) > unsigned(size))
                    return false;
                base = pos;
                offsets = pos + header;
                strings = pos + int(x.u32(pos + 20));
                end = pos + size;
                return strings >= offsets && x.u32(pos + 8) <= unsigned((strings - offsets) / 4);
            }
            QString get(Xml x, quint32 index) const
            {
                if (!base || index >= x.u32(base + 8))
                    return {};
                const quint32 offset = x.u32(offsets + int(index) * 4);
                if (offset >= unsigned(end - strings))
                    return {};
                int at = strings + int(offset);
                if (x.u32(base + 16) & 0x100) {
                    // UTF-8 strings have two length prefixes (characters and bytes).
                    int len = 0;
                    for (int i = 0; i < 2; ++i) {
                        if (at >= end)
                            return {};
                        len = quint8(x.p[at++]);
                        if (len & 0x80) {
                            if (at >= end)
                                return {};
                            len = ((len & 0x7f) << 8) | quint8(x.p[at++]);
                        }
                    }
                    if (len > 8192 || len >= end - at || x.p[at + len] != 0)
                        return {};
                    return QString::fromUtf8(x.p + at, len);
                }
                if (end - at < 4)
                    return {};
                const int len = x.u16(at);
                at += 2;
                if (len > 8192 || len * 2 + 2 > end - at || x.u16(at + len * 2) != 0)
                    return {};
                QString result(len, Qt::Uninitialized);
                qFromLittleEndian<quint16>(x.p + at, len, result.data());
                return result;
            }
        };
    } // namespace

    ApkInfo ApkInfo::manifest(const QByteArray &xml)
    {
        const Xml x{ xml.constData() };
        if (xml.size() < 8 || xml.size() > MaxManifest || x.u16(0) != 3 || x.u16(2) != 8 || x.u32(4) != unsigned(xml.size()))
            return {};
        Pool pool;
        for (int pos = 8; pos <= xml.size() - 8;) {
            const int header = x.u16(pos + 2);
            const auto size = x.u32(pos + 4);
            if (header < 8 || size < unsigned(header) || size > unsigned(xml.size() - pos))
                return {};
            const int end = pos + int(size);
            if (x.u16(pos) == 1) {
                if (pool.base || !pool.init(x, pos, header, int(size)))
                    return {};
            } else if (x.u16(pos) == 0x102) {
                const int ext = pos + header;
                if (end - ext < 20 || pool.get(x, x.u32(ext + 4)) != "manifest")
                    return {};
                const int begin = ext + x.u16(ext + 8);
                const int stride = x.u16(ext + 10), count = x.u16(ext + 12);
                if (begin < ext + 20 || begin > end || stride < 20 || count > 1024 || count > (end - begin) / stride)
                    return {};
                ApkInfo apk;
                bool found = false;
                const QString android = QStringLiteral("http://schemas.android.com/apk/res/android");
                for (int i = 0; i < count; ++i) {
                    const int a = begin + i * stride;
                    const auto name = pool.get(x, x.u32(a + 4));
                    const auto ns = x.u32(a);
                    const int type = quint8(x.p[a + 15]);
                    const auto value = x.u32(a + 16);
                    if (ns == 0xffffffff) {
                        if (name == "package" && type == 3)
                            apk.package = pool.get(x, value);
                        if (name == "split")
                            return {};
                    } else if (pool.get(x, ns) == android) {
                        if (name == "versionName" && type == 3)
                            apk.versionName = pool.get(x, value).simplified();
                        if (name == "versionCode" || name == "versionCodeMajor") {
                            if (type != 16 && type != 17)
                                return {};
                            if (name == "versionCode") {
                                if (found)
                                    return {};
                                found = true;
                                apk.code |= value;
                            } else {
                                apk.code |= quint64(value) << 32;
                            }
                        }
                    }
                }
                static const QRegularExpression packageName("\\A[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z][A-Za-z0-9_]*)+\\z");
                if (found && apk.package.size() <= 255 && packageName.match(apk.package).hasMatch())
                    return apk;
                return {};
            }
            pos = end;
        }
        return {};
    }

    bool ApkInfo::supported()
    {
#ifdef QSC_ZIP_READER
        return true;
#else
        return false;
#endif
    }

    ApkInfo ApkInfo::read(const QString &path)
    {
#ifdef QSC_ZIP_READER
        QFileInfo file(path);
        if (!file.isFile() || file.size() < 22)
            return {};
        QZipReader zip(path);
        const auto entries = zip.fileInfoList();
        int size = 0;
        for (const auto &entry : entries) {
            if (entry.filePath != "AndroidManifest.xml")
                continue;
            if (size || !entry.isFile || entry.size <= 0 || entry.size > MaxManifest)
                return {};
            size = int(entry.size);
        }
        if (!size || zip.status() != QZipReader::NoError)
            return {};
        const auto data = zip.fileData("AndroidManifest.xml");
        if (data.size() != size || zip.status() != QZipReader::NoError)
            return {};
        auto apk = manifest(data);
        apk.modified = file.lastModified();
        apk.size = file.size();
        return apk;
#else
        Q_UNUSED(path)
        return {};
#endif
    }

    bool ApkInfo::unchanged(const QString &path) const
    {
        const QFileInfo file(path);
        return file.isFile() && size == file.size() && modified == file.lastModified();
    }

    QString ApkInfo::description() const
    {
        return package + "   " + (versionName.isEmpty() ? QString() : versionName + " ") + "(" + QString::number(code) + ")";
    }
} // namespace batch
