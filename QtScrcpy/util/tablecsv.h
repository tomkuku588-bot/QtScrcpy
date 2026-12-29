#pragma once
#include <QString>
class QAbstractItemModel;

// Empty on success. A failed write must not truncate an existing export.
QString saveTableCsv(const QString &path, const QString &headers, const QAbstractItemModel *model, int exportRole = Qt::DisplayRole);
