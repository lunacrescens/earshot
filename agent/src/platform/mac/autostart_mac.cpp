#include "platform/autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSaveFile>

namespace {
QString agentPath() { return QDir::homePath() + "/Library/LaunchAgents/app.earshot.Earshot.plist"; }
}

bool autostartEnabled() { return QFile::exists(agentPath()); }

bool setAutostart(bool on)
{
    if (!on) return !autostartEnabled() || QFile::remove(agentPath());
    QDir().mkpath(QDir::homePath() + "/Library/LaunchAgents");
    QSaveFile file(agentPath());
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.write(QString(R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>Label</key><string>app.earshot.Earshot</string>
<key>ProgramArguments</key><array><string>%1</string></array>
<key>RunAtLoad</key><true/>
<key>LimitLoadToSessionType</key><string>Aqua</string>
</dict></plist>
)").arg(QCoreApplication::applicationFilePath().toHtmlEscaped()).toUtf8());
    return file.commit();
}
