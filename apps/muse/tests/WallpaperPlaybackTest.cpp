#include "App.h"
#include "WebSurface.h"
#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QMenu>
#include <QProcess>
#include <QScreen>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#ifdef Q_OS_WIN
#include "platform/windows/FullscreenObserverPrivate.h"
#endif

namespace {
void check(bool condition, const char* label)
{
    if (!condition) throw std::runtime_error(label);
    std::cout << "PASS " << label << std::endl;
}

bool until(const std::function<bool()>& condition, int timeout = 2500)
{
    QElapsedTimer elapsed;
    elapsed.start();
    do {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        if (condition()) return true;
        QThread::msleep(10);
    } while (elapsed.elapsed() < timeout);
    return false;
}

QVariant evaluate(WebSurface* surface, const QString& script)
{
    auto value = std::make_shared<std::optional<QVariant>>();
    surface->evaluate(script, [value](const QVariant& result) { *value = result; });
    if (!until([&] { return value->has_value(); })) throw std::runtime_error("page response timed out");
    return **value;
}

void write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
        throw std::runtime_error("fixture write failed");
}

int foregroundProbe(QApplication& app, const QString& control)
{
    QWidget window;
    window.resize(480, 320);
    window.setAttribute(Qt::WA_ShowWithoutActivating);
    char previous = 0;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, [&] {
        QFile file(control);
        if (!file.open(QIODevice::ReadOnly)) return;
        const auto command = file.read(1);
        if (command.isEmpty() || command[0] == previous) return;
        previous = command[0];
#ifdef Q_OS_WIN
        if (previous == 'C') {
            window.showMaximized();
            const auto handle = reinterpret_cast<HWND>(window.winId());
            MONITORINFO monitor{sizeof(MONITORINFO)};
            GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor);
            const auto& rect = monitor.rcMonitor;
            SetWindowLongPtrW(handle, GWL_STYLE, GetWindowLongPtrW(handle, GWL_STYLE) & ~(WS_CAPTION | WS_THICKFRAME));
            SetWindowPos(handle, nullptr, rect.left, rect.top, rect.right-rect.left, rect.bottom-rect.top,
                         SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_NOZORDER);
        } else
#endif
        if (previous == 'F' || previous == 'S') {
            window.showNormal();
            window.setScreen(previous == 'S' ? app.screens().last() : app.primaryScreen());
            window.showFullScreen();
        }
        else window.showMaximized();
        write(control + ".wid", QByteArray::number(quintptr(window.winId())));
    });
    timer.start(40);
    QTimer::singleShot(20000, &app, &QApplication::quit);
    return app.exec();
}
}

int runWallpaperPlaybackTest(QApplication& app)
{
    if (app.arguments().contains("--foreground-probe")) return foregroundProbe(app, app.arguments().last());
    QTemporaryDir data;
    write(data.filePath("settings.json"), R"({"widgets":[{"id":"io.muse.now-playing"}]})");
    AppOptions options;
    options.preview = true;
    options.dataDirectory = data.path();
    options.audioFile = app.arguments().last();
#ifdef Q_OS_WIN
    quintptr foregroundId = 0;
    options.fullscreen = windowsFullscreenObserver([&] { return reinterpret_cast<HWND>(foregroundId); });
#endif
    QTimer::singleShot(0, &app, [&] {
        QProcess foreground;
        int code = 0;
        try {
            WebSurface *hub = nullptr, *wall = nullptr, *widget = nullptr;
            QAction* toggle = nullptr;
            for (auto* window : app.topLevelWidgets()) {
                if (auto* surface = dynamic_cast<WebSurface*>(window)) {
                    if (surface->objectName() == "muse-hub") hub = surface;
                    else if (surface->windowType() == Qt::Tool) widget = surface;
                    else wall = surface;
                }
                if (auto* menu = qobject_cast<QMenu*>(window)) toggle = menu->findChild<QAction*>("muse-tray-pause");
            }
            check(hub && wall && widget && toggle, "real Hub, wallpaper, widget and tray available");
            check(until([&] { return evaluate(hub, "document.querySelector('#pause-on-fullscreen')?.checked").toBool(); }),
                  "fullscreen preference is enabled by default");
            const auto probe = QStringLiteral(R"JS((() => {
                const canvas = document.createElement('canvas');
                canvas.style.cssText='position:fixed;z-index:9999;inset:0';
                document.body.append(canvas);
                const ctx=canvas.getContext('2d');
                window.draws=[]; window.audioFrames=[]; window.audioPaints=0;
                muse.addEventListener('message', ({data}) => {
                    if(data.type==='audio' && data.bands.some(x=>x>0)) {
                        audioFrames.push([Date.now(), Number(data.streamId.split(':').pop()), data.timeSeconds]);
                        ctx.fillStyle='rgb(0,'+Math.round(Math.max(...data.bands)*255)+',0)';
                        ctx.fillRect(100,0,50,50); ++window.audioPaints;
                    }
                });
                function draw() {
                    ctx.fillStyle='rgb('+((draws.length*31)%256)+',100,100)';
                    ctx.fillRect(0,0,100,100); draws.push(Date.now()); requestAnimationFrame(draw);
                }
                draw(); return true;
            })())JS");
            evaluate(wall, probe);
            evaluate(widget, probe);
            check(until([&] { return evaluate(wall, "draws.length").toInt() > 4 &&
                                    evaluate(widget, "audioFrames.length").toInt() > 2; }), "wallpaper draws and widget receives live signal");
            toggle->trigger();
            check(toggle->text().contains("手动暂停"), "tray reports manual pause");
            until([] { return false; }, 150);
            const auto frozen = wall->grab().toImage();
            const auto began = QDateTime::currentMSecsSinceEpoch();
            const auto paints = evaluate(widget, "audioPaints").toInt();
            until([] { return false; }, 600);
            const auto ended = QDateTime::currentMSecsSinceEpoch();
            check(frozen == wall->grab().toImage(), "wallpaper presents the same snapshot throughout pause");
            const auto newPaints = evaluate(widget, "audioPaints").toInt() - paints;
            check(newPaints > 0, "visible widget continues painting from nonzero audio while wallpaper is paused");
            const auto currentAudio = evaluate(widget, "JSON.stringify(audioFrames.at(-1))").toString();
            toggle->trigger();
            check(until([&] { return evaluate(wall, QString("draws.some(t=>t>%1)").arg(ended)).toBool(); }), "wallpaper resumes drawing");
            const auto count = evaluate(wall, QString("draws.filter(t=>t>=%1 && t<=%2).length").arg(began).arg(ended)).toInt();
            std::cout << "pausedCanvasDraws=" << count << " widgetAudioPaints=" << newPaints
                      << " observationMs=" << ended-began << std::endl;
            check(count == 0, "continuous canvas issued no draws during pause");
            const auto current = QString("(() => { const a=audioFrames.find(f=>f[0]>=%1), b=%2;"
                "return a && (a[1]>b[1] || (a[1]===b[1] && a[2]>=b[2])); })()").arg(ended).arg(currentAudio);
            check(until([&] { return evaluate(wall, current).toBool(); }), "first resumed audio is current, not buffered history");
#ifdef Q_OS_WIN
            const auto control = data.filePath("foreground");
            write(control, "M");
            foreground.start(app.applicationFilePath(), {"--foreground-probe", control});
            check(foreground.waitForStarted(), "foreground window started");
            check(until([&] {
                QFile handle(control + ".wid");
                if (handle.open(QIODevice::ReadOnly)) foregroundId = handle.readAll().toULongLong();
                return foregroundId != 0;
            }), "native foreground candidate available without taking user focus");
            until([] { return false; }, 300);
            check(toggle->text() == "暂停壁纸", "maximized app does not pause");
            write(control, "F");
            const auto autoPaused = until([&] { return toggle->text().contains("全屏自动暂停"); });
            if (!autoPaused) {
                const auto w = reinterpret_cast<HWND>(foregroundId);
                DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
                RECT r{}; GetClientRect(w, &r); MapWindowPoints(w, nullptr, reinterpret_cast<POINT*>(&r), 2);
                MONITORINFO m{sizeof(MONITORINFO)};
                GetMonitorInfoW(MonitorFromWindow(reinterpret_cast<HWND>(wall->winId()), MONITOR_DEFAULTTONEAREST), &m);
                std::cout << "foregroundPid=" << pid << " expected=" << foreground.processId()
                          << " bounds=" << r.left << "," << r.top << "," << r.right << "," << r.bottom
                          << " wallpaperMonitor=" << m.rcMonitor.left << "," << m.rcMonitor.top << "," << m.rcMonitor.right
                          << "," << m.rcMonitor.bottom << " zoomed=" << IsZoomed(w) << " style=" << std::hex
                          << GetWindowLongPtrW(w, GWL_STYLE) << std::dec << std::endl;
            }
            check(autoPaused, "fullscreen pauses automatically");
            toggle->trigger();
            until([] { return false; }, 500);
            check(toggle->text() == "暂停壁纸", "manual resume overrides current fullscreen episode");
            write(control, "M");
            until([] { return false; }, 500);
            write(control, "F");
            check(until([&] { return toggle->text().contains("全屏自动暂停"); }), "next fullscreen episode can pause again");
            write(control, "M");
            check(until([&] { return toggle->text() == "暂停壁纸"; }), "leaving fullscreen resumes the wallpaper");
            if (app.screens().size() > 1) {
                write(control, "S"); until([] { return false; }, 500);
                check(toggle->text() == "暂停壁纸", "fullscreen on another monitor does not pause the wallpaper");
                write(control, "M"); until([] { return false; }, 300);
            }
            toggle->trigger();
            write(control, "F"); until([] { return false; }, 450);
            write(control, "M"); until([] { return false; }, 450);
            check(toggle->text().contains("手动暂停"), "leaving fullscreen preserves a manual pause");
            toggle->trigger();
            write(control, "C");
            check(until([&] { return toggle->text().contains("全屏自动暂停"); }),
                  "maximized browser entering borderless fullscreen can retain its native maximize flag");
            check(IsZoomed(reinterpret_cast<HWND>(foregroundId)), "browser fixture retained the maximize flag");
#endif
            evaluate(hub, "document.querySelector('#pause-on-fullscreen').click()");
            check(until([&] {
                QFile state(data.filePath("settings.json"));
                return state.open(QIODevice::ReadOnly) &&
                    nlohmann::json::parse(state.readAll().toStdString()).value("pauseOnFullscreen", true) == false;
            }), "changing the Hub preference persists it");
            toggle->trigger();
            check(toggle->text().contains("手动暂停"), "manual pause remains available with automatic pause off");
        } catch (const std::exception& error) {
            std::cerr << "FAIL " << error.what() << std::endl;
            code = 1;
        }
        if (foreground.state() != QProcess::NotRunning) { foreground.kill(); foreground.waitForFinished(); }
        app.exit(code);
    });
    return runMuse(options);
}
