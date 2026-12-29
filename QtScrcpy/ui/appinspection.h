#pragma once
#include <QString>

class QWidget;
namespace appui
{
    void inspect(QWidget *parent, const QString &serial, const QString &transport, const QString &package);
    void exportApk(QWidget *parent, const QString &serial, const QString &transport, const QString &package);
} // namespace appui
