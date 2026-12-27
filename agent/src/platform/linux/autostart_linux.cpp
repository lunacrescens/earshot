#include "platform/autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>

namespace {
QString entryPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/autostart/earshot.desktop";
}

/// Quoting rules of the Desktop Entry Specification.
QString quoted(QString path)
{
    path.replace('\\', "\\\\").replace('"', "\\\"").replace('`', "\\`").replace('$', "\\$");
    path.replace('\\', "\\\\").replace('%', "%%");
    return '"' + path + '"';
}
}

bool autostartEnabled() { return QFile::exists(entryPath()); }

bool setAutostart(bool on)
{
    if (!on) return !autostartEnabled() || QFile::remove(entryPath());
    // Inside an AppImage the program itself runs from a temporary mount.
    const QString image = qEnvironmentVariable("APPIMAGE");
    const QString program = image.isEmpty() ? QCoreApplication::applicationFilePath() : image;
    QDir().mkpath(QFileInfo(entryPath()).path());
    QSaveFile file(entryPath());
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.write(("[Desktop Entry]\nType=Application\nName=Earshot\nExec=" + quoted(program) + "\n").toUtf8());
    return file.commit();
}
