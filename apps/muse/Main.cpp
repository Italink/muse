#include "App.h"
#include "WebSurface.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QStandardPaths>

int main(int argc, char** argv)
{
    WebSurface::registerScheme();
    QApplication application(argc, argv);
    QApplication::setApplicationName("muse");
    QApplication::setApplicationVersion("0.3.1");
    QApplication::setWindowIcon(QIcon(":/muse/Muse.ico"));
    QApplication::setQuitOnLastWindowClosed(false);
    QApplication::setStyle("Fusion");
    QCommandLineParser parser;
    parser.setApplicationDescription("muse Qt desktop host");
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOptions({
        {"smoke", "Run the real WebEngine integration smoke check."},
        {"smoke-stems", "Run the smoke check with native stems."},
        {"preview", "Use an ordinary preview window instead of the desktop."},
        {"login-start", "Restore the desktop and tray without opening the Hub."},
        {"data-dir", "Override the application data directory.", "directory"},
        {"audio-file", "Analyze a looping audio file without playback.", "file"},
        {"report", "Write the runtime verification report.", "file"},
        {"quit-after", "Exit after the specified number of milliseconds.", "milliseconds"},
    });
    parser.process(application);
    AppOptions options;
    options.smokeStems = parser.isSet("smoke-stems");
    options.smoke = options.smokeStems || parser.isSet("smoke");
    options.preview = parser.isSet("preview");
    options.loginStart = parser.isSet("login-start");
    options.audioFile = parser.value("audio-file");
    options.report = parser.value("report");
    options.quitAfter = parser.value("quit-after").toInt();
    options.dataDirectory = parser.value("data-dir");
    if (options.dataDirectory.isEmpty()) options.dataDirectory = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + (options.smoke ? "/muse-smoke-qt" : "/muse");
    if (!QDir().mkpath(options.dataDirectory)) return 1;
    options.dataDirectory = QFileInfo(options.dataDirectory).canonicalFilePath();
    if (parser.isSet("data-dir")) options.loginProfile = options.dataDirectory;
    const auto key = QCryptographicHash::hash(options.dataDirectory.toUtf8(), QCryptographicHash::Sha256).toHex().left(24);
    const QString serverName = "muse-" + QString::fromLatin1(key);
    QLockFile lock(options.dataDirectory + "/instance.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) {
        if (lock.error() != QLockFile::LockFailedError) return 1;
        if (options.loginStart) return 0;
        QLocalSocket socket;
        socket.connectToServer(serverName);
        if (!socket.waitForConnected(2000)) return 1;
        socket.write("activate");
        return socket.waitForBytesWritten(2000) ? 0 : 1;
    }
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(serverName);
    if (!server.listen(serverName)) return 1;
    QObject::connect(&server, &QLocalServer::newConnection, &application, [&server] {
        while (server.hasPendingConnections()) {
            auto* socket = server.nextPendingConnection();
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            socket->disconnectFromServer();
            for (auto* window : QApplication::topLevelWidgets()) {
                if (window->objectName() != "muse-hub") continue;
                if (window->isMinimized()) window->setWindowState((window->windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
                window->show();
                window->raise();
                window->activateWindow();
            }
        }
    });
    return runMuse(options);
}
