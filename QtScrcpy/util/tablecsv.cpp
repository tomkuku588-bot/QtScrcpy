#include "tablecsv.h"
#include <QAbstractItemModel>
#include <QSaveFile>
#include <QTextStream>

QString saveTableCsv(const QString &path, const QString &headers, const QAbstractItemModel *model, int exportRole)
{
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        QTextStream out(&file);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
        out.setCodec("UTF-8");
#else
        out.setEncoding(QStringConverter::Utf8);
#endif
        out.setGenerateByteOrderMark(true);
        out << headers << '\n';
        for (int r = 0; r < model->rowCount(); ++r) {
            for (int c = 0; c < model->columnCount(); ++c) {
                const auto idx = model->index(r, c);
                const auto exported = idx.data(exportRole);
                QString text = (exported.isValid() ? exported : idx.data()).toString();
                if (c)
                    out << ',';
                if (QString("=+-@").contains(text.trimmed().left(1)) && !text.trimmed().isEmpty())
                    text.prepend('\'');
                out << '"' << text.replace("\"", "\"\"") << '"';
            }
            out << '\n';
        }
        out.flush();
        if (out.status() == QTextStream::Ok && file.commit())
            return {};
    }
    return file.errorString();
}
