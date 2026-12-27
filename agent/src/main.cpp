#include "core/agent.h"
#include "platform/autostart.h"
#include "platform/simulated_source.h"
#include "ui/tray.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTextStream>
#include <csignal>
#include <cstdio>
#include <cstring>

namespace {
volatile std::sig_atomic_t quitRequested = 0;

bool hasFlag(int argc, char **argv, const char *flag)
{
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], flag) == 0) return true;
    return false;
}

/// Asks for the two setup fields in the terminal, so the token never shows up
/// in the process list or the shell history.
int configure(Settings &settings)
{
    QTextStream in(stdin);
    QTextStream out(stdout);
    out << "Server URL: " << Qt::flush;
    QString error;
    const QUrl url = Settings::parseServer(in.readLine(), &error);
    if (url.isEmpty()) {
        out << error << Qt::endl;
        return 1;
    }
    out << "Device token: " << Qt::flush;
    const QString token = in.readLine().trimmed();
    if (token.isEmpty()) {
        out << "Enter the device token." << Qt::endl;
        return 1;
    }
    settings.setConnection(url.toString(), token);
    out << "Saved in " << settings.path() << Qt::endl;
    return 0;
}
}

int main(int argc, char *argv[])
{
    // A machine without a display cannot even start QApplication.
    const bool headless = hasFlag(argc, argv, "--headless") || hasFlag(argc, argv, "--configure")
        || hasFlag(argc, argv, "--share");
    std::unique_ptr<QCoreApplication> app(headless ? new QCoreApplication(argc, argv)
                                                   : new QApplication(argc, argv));
    QCoreApplication::setApplicationName("Earshot");
    QCoreApplication::setApplicationVersion(EARSHOT_VERSION);

    QCommandLineParser parser;
    parser.setApplicationDescription("Shows what you are listening to on your website.");
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption({"headless", "Run without a tray icon."});
    parser.addOption({"simulate", "Play made-up songs instead of watching real players."});
    parser.addOption({"configure", "Ask for the server URL and device token, then exit."});
    parser.addOption({"share", "Share what this app plays, then exit. See the log for app IDs.", "app-id"});
    parser.addOption({"config", "Use this settings file.", "file"});
    parser.process(*app);

    Settings settings(parser.value("config"));
    if (parser.isSet("configure")) return configure(settings);
    if (parser.isSet("share")) {
        settings.setSharing(parser.value("share"), {}, true);
        return 0;
    }

    // One agent per settings file. A second start opens the first one's settings.
    const QString instance = "earshot-" + QString::fromLatin1(QCryptographicHash::hash(
        settings.path().toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
    QLocalSocket other;
    other.connectToServer(instance);
    if (other.waitForConnected(500)) {
        std::fputs("Earshot is already running.\n", stderr);
        return 0;
    }
    QLocalServer::removeServer(instance);
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    server.listen(instance);

    std::unique_ptr<MediaSource> source;
    if (parser.isSet("simulate")) source = std::make_unique<SimulatedSource>();
    else source = createPlatformSource();
    Agent agent(settings, std::move(source));

    std::unique_ptr<Tray> tray;
    if (!headless) {
        QApplication::setQuitOnLastWindowClosed(false);
        tray = std::make_unique<Tray>(agent);
        tray->show();
    } else if (!settings.isConfigured()) {
        std::fputs("Not set up yet. Run: earshot --configure\n", stderr);
        return 1;
    }
    QObject::connect(&server, &QLocalServer::newConnection, app.get(), [&] {
        while (QLocalSocket *socket = server.nextPendingConnection()) socket->deleteLater();
        if (tray) tray->openSettings();
    });

    // Lets Ctrl+C, systemd and logout say goodbye to the server first.
    for (int signal : {SIGINT, SIGTERM}) std::signal(signal, [](int) { quitRequested = 1; });
    QTimer signalCheck;
    QObject::connect(&signalCheck, &QTimer::timeout, app.get(), [] {
        if (quitRequested) QCoreApplication::quit();
    });
    signalCheck.start(500);

    agent.start();
    const int code = app->exec();
    agent.shutDown();
    return code;
}
