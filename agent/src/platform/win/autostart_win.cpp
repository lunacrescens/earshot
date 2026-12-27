#include "platform/autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QSettings>

namespace {
QSettings runKey()
{
    return QSettings("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run", QSettings::NativeFormat);
}
}

bool autostartEnabled() { return runKey().contains("Earshot"); }

bool setAutostart(bool on)
{
    QSettings key = runKey();
    if (on) key.setValue("Earshot", '"' + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + '"');
    else key.remove("Earshot");
    key.sync();
    return key.status() == QSettings::NoError;
}
