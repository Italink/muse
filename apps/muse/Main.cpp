#include "App.h"
#include "OfflineRenderWorker.h"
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
#include <QStringList>
#include <cstring>
#include <optional>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

std::optional<QString> detectRenderWorkerManifest(int argc, char** argv)
{
#ifdef _WIN32
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv) {
        std::optional<QString> result;
        for (int i = 1; i < wargc; ++i) {
            if (std::wcscmp(wargv[i], L"--render-worker") == 0) {
                if (i + 1 < wargc) result = QString::fromWCharArray(wargv[i + 1]);
                else result = QString();
                break;
            }
        }
        LocalFree(wargv);
        return result;
    }
#endif
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--render-worker") == 0) {
            if (i + 1 < argc) return QString::fromLocal8Bit(argv[i + 1]);
            return QString();
        }
    }
    return std::nullopt;
}

void configureRenderWorkerEnvironment()
{
    qputenv("QT_ENABLE_HIGHDPI_SCALING", "0");
    qunsetenv("QT_SCALE_FACTOR");
    qunsetenv("QT_SCREEN_SCALE_FACTORS");
    qunsetenv("QT_AUTO_SCREEN_SCALE_FACTOR");
    qunsetenv("QT_SCALE_FACTOR_ROUNDING_POLICY");

    QStringList flags = qEnvironmentVariable("QTWEBENGINE_CHROMIUM_FLAGS")
        .split(' ', Qt::SkipEmptyParts);
    const QStringList requiredFlags = {
        QStringLiteral("--force-device-scale-factor=1"),
        QStringLiteral("--disable-frame-rate-limit"),
        QStringLiteral("--disable-gpu-vsync"),
    };
    for (const QString& flag : requiredFlags) {
        const QString prefix = flag.contains('=') ? flag.left(flag.indexOf('=') + 1) : flag;
        flags.erase(std::remove_if(flags.begin(), flags.end(), [&](const QString& existing) {
            return existing == flag || (flag.contains('=') && existing.startsWith(prefix));
        }), flags.end());
        flags.append(flag);
    }
    qputenv("QTWEBENGINE_CHROMIUM_FLAGS", flags.join(' ').toUtf8());
}

} // namespace

int main(int argc, char** argv)
{
    if (const auto manifest = detectRenderWorkerManifest(argc, argv)) {
        if (manifest->isEmpty()) return 2;
        configureRenderWorkerEnvironment();
        WebSurface::registerScheme();
        QApplication application(argc, argv);
        QApplication::setApplicationName("muse-render-worker");
        QApplication::setApplicationVersion("0.3.1");
        QApplication::setQuitOnLastWindowClosed(false);
        return runOfflineRenderWorker(*manifest);
    }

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
