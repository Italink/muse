#include "WebSurface.h"
#include <QApplication>
#include <QBuffer>
#include <QFile>
#include <QElapsedTimer>
#include <QImage>
#include <QPainter>
#include <QTimer>
#include <QUrl>
#include <QWebEngineView>
#include <QWebEnginePage>
#include <cmath>
#include <iostream>
#include <memory>

int main(int argc, char** argv)
{
    WebSurface::registerScheme();
    QApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() < 2) return 1;
    const auto root = args.at(1);
    const bool standalone = args.contains("--standalone");
    const auto timeout = args.contains("--interactive") ? 120000 : 12000;
    std::function<void()> requestQuit = [&] { app.quit(); };
    QTimer shutdown;
    if (const auto index = args.indexOf("--quit-file"); index >= 0 && index + 1 < args.size()) {
        QObject::connect(&shutdown, &QTimer::timeout, &app, [&, file = args.at(index + 1)] {
            if (QFile::exists(file)) requestQuit();
        });
        shutdown.start(100);
    }
    if (standalone) {
        QWebEngineView view;
        if (qEnvironmentVariableIsSet("MUSE_TEST_QUIET")) view.setAttribute(Qt::WA_ShowWithoutActivating);
        view.resize(1600, 900);
        auto url = QUrl::fromLocalFile(root + "/index.html");
        if (args.contains("--silent")) url.setQuery("silent=1&empty=1");
        view.load(url);
        view.show();
        if (!args.contains("--interactive")) QTimer::singleShot(1800, &app, [&] {
            view.page()->runJavaScript(QString("Boolean(window.museAmbient) && !window.muse && document.title === '壁纸示例' && %1")
                .arg(args.contains("--silent") ? "Math.max(0,...heights) === 0 && document.querySelector('#media-overlay').hidden" :
                     "Math.max(...heights)>0 && !document.querySelector('#media-text').hidden && !document.querySelector('#media-lyric').hidden"), [&](const QVariant& value) {
                std::cout << (value.toBool() ? "PASS" : "FAIL") << " offline standalone preview\n";
                app.exit(value.toBool() ? 0 : 1);
            });
        });
        QTimer::singleShot(timeout, &app, [&] {
            std::cout << "FAIL standalone preview timed out\n";
            app.exit(1);
        });
        return app.exec();
    }
    QFile definition(root + "/wallpaper.json");
    if (!definition.open(QIODevice::ReadOnly)) return 1;
    const auto manifest = nlohmann::json::parse(definition.readAll().toStdString());
    nlohmann::json values = nlohmann::json::object();
    for (const auto& setting : manifest.at("settings")) values[setting.at("key").get<std::string>()] = setting.at("default");
    auto surface = std::make_unique<WebSurface>(root, "scene-test", "index.html", WebSurface::Role::Wallpaper);
    auto& view = *surface;
    view.resize(args.contains("--mirror-probe") ? QSize(640,360) : QSize(1600,900));
    view.setWindowTitle("muse Wallpaper QA");
    view.show();
    QTimer audio;
    bool ready = false, live = true, steady = false, pageReportedIdle = false;
    int frame = 0;
    double clockSeconds = 0.0;
    const auto artwork = [](bool warm) {
        QImage image(256, 256, QImage::Format_RGB32);
        QPainter painter(&image);
        QLinearGradient gradient(0, 0, 256, 256);
        gradient.setColorAt(0, QColor(warm ? "#a75a37" : "#236574"));
        gradient.setColorAt(1, QColor(warm ? "#2c2440" : "#192f53"));
        painter.fillRect(image.rect(), gradient);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(warm ? "#d5a165" : "#8bb8b3"));
        painter.drawEllipse(QRect(70, -70, 210, 210));
        painter.setBrush(QColor(warm ? "#452b37" : "#153c4e"));
        painter.drawEllipse(QRect(-40, 155, 280, 210));
        auto font = painter.font(); font.setPixelSize(19); font.setLetterSpacing(QFont::AbsoluteSpacing, 4); painter.setFont(font);
        painter.setPen(QColor("#f0e9db"));
        painter.drawText(QRect(22, 130, 220, 70), Qt::AlignLeft | Qt::AlignVCenter, warm ? "GOLDEN\nHOUR" : "AFTER\nHOURS");
        painter.end();
        QByteArray bytes;
        QBuffer buffer(&bytes); buffer.open(QIODevice::WriteOnly); image.save(&buffer, "PNG");
        return std::string("data:image/png;base64,") + bytes.toBase64().toStdString();
    };
    const auto media = [&](const std::string& scene) {
        const bool empty = scene == "empty";
        const bool warm = scene == "warm";
        const auto title = scene == "long" ? std::string(180, 'W') : warm ? "Golden Hour" : "After Hours";
        view.post({{"type", "media"}, {"version", 1}, {"title", empty ? "" : title},
            {"artist", empty ? "" : "muse studio"}, {"album", empty ? "" : "Nocturne Sessions"},
            {"cover", empty || scene == "no-cover" ? "" : scene == "broken" ? "data:image/png;base64,broken" : artwork(warm)},
            {"lyrics", empty ? "" : scene == "long" ? "[00:00.00]A very long lyric line with enough words to test wrapping, clipping and safe-area behavior across narrow screens and oversized settings" : "[00:00.00]Let the evening find its own rhythm\n[00:08.00]And leave a little room for quiet"}, {"lyricsResolved", true}});
        view.post({{"type", "mediaPosition"}, {"version", 1}, {"position", 1}, {"duration", 120}, {"playing", false}, {"rate", 1}});
    };
    QObject::connect(&audio, &QTimer::timeout, &app, [&] {
        if (!ready) return;
        const double delta = clockSeconds == 0.0 ? 0.0 : 0.016;
        if (live) {
            nlohmann::json bands = nlohmann::json::array();
            for (int i = 0; i < 256; ++i) {
                const auto p = i / 255.0;
                const auto t = steady ? 1.0 : frame * 0.016;
                const auto a = 0.1 + 0.75 * std::pow(std::max(0.0, std::sin(p * 17 + t * 1.8)), 8);
                const auto envelope = 0.25 + 0.55 * std::pow(std::sin(p * 3.14159265), 2);
                bands.push_back(a * envelope);
            }
            view.post({{"type", "audio"}, {"version", 1}, {"streamId", "qa:1"}, {"bands", bands}, {"timeSeconds", frame++ * 0.016}});
        }
        view.sendFrame(clockSeconds, delta);
        clockSeconds += 0.016;
    });
    view.receive = [&](const nlohmann::json& message) {
        if (message.value("type", "") == "ready") {
            ready = true;
            view.post({{"type", "settings"}, {"version", 1}, {"values", values}});
            media("cool");
            audio.start(16);
        } else if (message.value("type", "") == "frameClock" && message.value("version", 0) == 1 && message.contains("idle") && message["idle"].is_boolean()) {
            pageReportedIdle = message["idle"].get<bool>();
        } else if (message.value("type", "") == "qa") {
            const auto op = message.value("op", "");
            if (op == "media") media(message.value("scene", "cool"));
            else if (op == "position") view.post({{"type","mediaPosition"},{"version",1},{"position",message.value("seconds",1.0)},
                {"duration",120},{"playing",false},{"rate",1}});
            else if (op == "settings") {
                values.update(message.at("values"));
                view.post({{"type", "settings"}, {"version", 1}, {"values", values}});
            } else if (op == "audio") {
                live = message.value("live", true);
                steady = message.value("steady", false);
                if (!live) view.post({{"type", "audio"}, {"version", 1}, {"streamId", "qa:1"}, {"bands", nlohmann::json::array()}});
            } else if (op == "quit") requestQuit();
        }
    };
    view.failed = [&] { std::cout << "FAIL scene load\n"; app.exit(1); };
    QTimer validation;
    requestQuit = [&] {
        shutdown.stop(); audio.stop(); validation.stop();
        if (surface) { surface->retire(); surface->hide(); surface.release()->deleteLater(); }
        QTimer::singleShot(300, &app, &QCoreApplication::quit);
    };
    QElapsedTimer elapsed;
    elapsed.start();
    int phase = 0, failures = 0, draws = 0;
    bool pending = false;
    const auto check = [&](bool condition, const char* label) {
        std::cout << (condition ? "PASS " : "FAIL ") << label << '\n';
        if (!condition) ++failures;
    };
    if (!args.contains("--interactive")) {
        QObject::connect(&validation, &QTimer::timeout, &app, [&] {
            if (pending || !ready || elapsed.elapsed() < 1400) return;
            pending = true;
            if (phase == 0) view.evaluate(R"(({ambient:!!window.museAmbient, active:Math.max(...heights)>0,
                lower:document.querySelector('#media-overlay').getBoundingClientRect().top > innerHeight * .5,
                palette:window.museAmbient?.source === 'artwork',
                mirror:settings.spectrumMirror && heights.every((v,i)=>Math.abs(v-heights[heights.length-1-i])<1e-8)}))", [&](const QVariant& value) {
                const auto record = value.toMap();
                check(view.supportsFrameClock(), "wallpaper declares frameClock capability");
                check(record.value("mirror").toBool(),"wallpaper frequency mirror defaults to symmetric bands");
                check(record.value("ambient").toBool() && record.value("lower").toBool(), "cinematic background and lower composition");
                check(record.value("active").toBool() && record.value("palette").toBool(), "real Bridge drives spectrum and artwork palette");
                const auto probeIndex=args.indexOf("--mirror-probe");
                if (probeIndex>=0 && probeIndex+1<args.size()) {
                    QFile probe(args.at(probeIndex+1));
                    if (!probe.open(QIODevice::ReadOnly)) {check(false,"mirror probe readable"); app.exit(1); return;}
                    view.evaluate(QString::fromUtf8(probe.readAll()),[&](const QVariant& value) {
                        const auto results=value.toList();
                        check(results.size()==49,"all wallpaper mirror probes measured");
                        for (const auto& result : results) {
                            const auto row=result.toMap();
                            const auto label=row.value("label").toString().toStdString();
                            check(row.value("passed").toBool(),label.c_str());
                        }
                        app.exit(failures ? 1 : 0);
                    });
                    return;
                }
                live = false;
                view.post({{"type","audio"},{"version",1},{"streamId","qa:1"},{"bands",nlohmann::json::array()}});
                media("no-cover");
                phase = 1; pending = false; elapsed.restart();
            });
            else if (phase == 1) view.evaluate(R"(({silent:Math.max(0,...heights)===0, frames:window.museSceneStats?.spectrumFrames,
                fallback:window.museAmbient?.source==='default', text:!document.querySelector('#media-text').hidden}))", [&](const QVariant& value) {
                const auto record = value.toMap();
                check(record.value("silent").toBool(), "silence does not fabricate spectrum");
                check(record.value("fallback").toBool() && record.value("text").toBool(), "missing artwork restores fallback without hiding valid text");
                draws = record.value("frames").toInt(); phase = 2; pending = false; elapsed.restart();
            });
            else view.evaluate("window.museSceneStats.spectrumFrames", [&](const QVariant& value) {
                check(value.toInt() == draws && pageReportedIdle, "idle spectrum stops drawing");
                validation.stop(); app.exit(failures ? 1 : 0);
            });
        });
        validation.start(180);
    }
    QTimer::singleShot(timeout, &app, [&] {
        std::cout << "FAIL wallpaper scene timed out\n";
        app.exit(1);
    });
    return app.exec();
}
