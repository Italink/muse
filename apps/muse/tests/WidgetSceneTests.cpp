#include "WebSurface.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QTimer>
#include <QWebEnginePage>
#include <QWebEngineView>
#include <cmath>
#include <iostream>
#include <memory>

int main(int argc, char** argv)
{
    WebSurface::registerScheme();
    QApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() < 2) return 1;
    const auto root = QDir(args.at(1)).absolutePath();
    const bool interactive = args.contains("--interactive");
    const bool standalone = args.contains("--standalone");
    const bool capture = args.contains("--capture");
    QTimer audio, shutdown;
    std::unique_ptr<WebSurface> surface;
    std::unique_ptr<QWebEngineView> browser;
    bool quitting = false;
    const auto quit = [&] {
        if (quitting) return;
        quitting = true; audio.stop(); shutdown.stop();
        if (surface) { surface->retire(); surface->hide(); surface.release()->deleteLater(); }
        if (browser) { browser->hide(); browser.release()->deleteLater(); }
        QTimer::singleShot(300, &app, &QCoreApplication::quit);
    };
    if (const auto index = args.indexOf("--quit-file"); index >= 0 && index + 1 < args.size()) {
        QObject::connect(&shutdown, &QTimer::timeout, &app, [&, file = args.at(index + 1)] {
            if (QFile::exists(file)) quit();
        });
        shutdown.start(100);
    }
    QTimer::singleShot(interactive ? 120000 : 14000, &app, [&] {
        std::cout << "FAIL widget scene timed out\n"; app.exit(1);
    });
    if (standalone) {
        browser = std::make_unique<QWebEngineView>();
        if (qEnvironmentVariableIsSet("MUSE_TEST_QUIET")) browser->setAttribute(Qt::WA_ShowWithoutActivating);
        browser->setWindowTitle("muse Widget Offline QA");
        browser->resize(640, 360);
        browser->page()->setBackgroundColor(Qt::transparent);
        auto url = QUrl::fromLocalFile(root + "/index.html");
        if (args.contains("--silent")) url.setQuery("silent=1");
        browser->load(url); browser->show();
        if (!interactive) QTimer::singleShot(1600, &app, [&] {
            if (capture) {
                const auto index = args.indexOf("--capture");
                const bool ok = browser->grab().save(args.at(index + 1));
                std::cout << (ok ? "PASS" : "FAIL") << " original widget capture\n";
                app.exit(ok ? 0 : 1); return;
            }
            browser->page()->runJavaScript(QString("Boolean(window.museWidgetStats) && !window.muse && document.body.children.length === 1 && %1")
                .arg(args.contains("--silent") ? "Math.max(0,...levels) === 0" : "Math.max(...levels)>0"), [&](const QVariant& value) {
                std::cout << (value.toBool() ? "PASS" : "FAIL") << " transparent standalone spectrum\n";
                app.exit(value.toBool() ? 0 : 1);
            });
        });
        return app.exec();
    }
    QFile file(root + "/widget.json");
    if (!file.open(QIODevice::ReadOnly)) return 1;
    auto manifest = nlohmann::json::parse(file.readAll().toStdString());
    nlohmann::json values = nlohmann::json::object();
    for (const auto& setting : manifest.at("settings")) values[setting.at("key").get<std::string>()] = setting.at("default");
    if (args.contains("--radial")) values["spectrumLayout"] = "radial";
    surface = std::make_unique<WebSurface>(root, "widget-scene-test", "index.html", WebSurface::Role::Widget);
    auto& view = *surface;
    view.setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
    view.setAttribute(Qt::WA_ShowWithoutActivating);
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.setWindowTitle("muse Spectrum Widget QA");
    view.resize(args.contains("--radial") ? QSize(300,300) : QSize(480,120)); view.show();
    if (const auto index = args.indexOf("--geometry-log"); index >= 0 && index + 1 < args.size()) {
        view.geometryChanged = [&, path=args.at(index+1)] {
            QFile output(path);
            const nlohmann::json record{{"x",view.x()},{"y",view.y()},{"width",view.width()},{"height",view.height()}};
            if (output.open(QIODevice::WriteOnly)) output.write(QByteArray::fromStdString(record.dump(2)));
        };
        view.geometryChanged();
    }
    bool ready = false, live = true, steady = false, zero = false;
    int frame = 0, failures = 0;
    double clockSeconds = 0.0;
    const auto check = [&](bool condition, const char* label) {
        std::cout << (condition ? "PASS " : "FAIL ") << label << '\n';
        if (!condition) ++failures;
    };
    QObject::connect(&audio, &QTimer::timeout, &app, [&] {
        if (!ready) return;
        const double delta = clockSeconds == 0.0 ? 0.0 : 0.016;
        if (live) {
            nlohmann::json bands = nlohmann::json::array();
            for (int i = 0; i < 256; ++i) {
                const auto p = i / 255.0, t = steady ? 1.0 : frame * .016;
                bands.push_back(zero ? 0 : (.1 + .75 * std::pow(std::max(0.0, std::sin(p * 14 + t * 1.4)), 6)) * (1 - .65 * p));
            }
            view.post({{"type","audio"},{"version",1},{"source","mix"},{"streamId","widget:qa"},{"timeSeconds",frame++ * .016},{"bands",bands}});
        }
        view.sendFrame(clockSeconds, delta);
        clockSeconds += 0.016;
    });
    view.receive = [&](const nlohmann::json& message) {
        if (message.value("type", "") == "ready") {
            ready = true;
            view.post({{"type","settings"},{"version",1},{"values",values}});
            view.post({{"type","theme"},{"light",true}});
            audio.start(16);
        } else if (message.value("type", "") == "qa") {
            const auto op = message.value("op", "");
            if (op == "settings") {
                values.update(message.at("values"));
                view.post({{"type","settings"},{"version",1},{"values",values}});
            } else if (op == "audio") {
                live = message.value("live", true); steady = message.value("steady", false); zero = message.value("zero",false);
                if (!live && !message.value("drop", false))
                    view.post({{"type","audio"},{"version",1},{"streamId","widget:qa"},{"bands",nlohmann::json::array()}});
            } else if (op == "quit") quit();
        }
    };
    view.failed = [&] { std::cout << "FAIL widget load\n"; app.exit(1); };
    if (!interactive) QTimer::singleShot(1600, &app, [&] {
        view.evaluate(R"(({pure:document.body.children.length===1 && document.body.firstElementChild.tagName==='CANVAS',
            mirror:settings.spectrumMirror===true,active:Math.max(...levels)>0,
            transparent:getComputedStyle(document.body).backgroundColor==='rgba(0, 0, 0, 0)'}))", [&](const QVariant& value) {
            const auto state = value.toMap();
            check(view.supportsFrameClock(), "widget declares frameClock capability");
            check(state.value("pure").toBool() && state.value("transparent").toBool(), "one spectrum element on transparent background");
            check(state.value("mirror").toBool() && state.value("active").toBool(), "Bridge drives mirrored spectrum");
            check(view.grab().toImage().pixelColor(0, 0).alpha() == 0, "actual widget corner is alpha transparent");
            values["spectrumLayout"] = "radial";
            view.resize(300,300);
            view.post({{"type","settings"},{"version",1},{"values",values}});
            QTimer::singleShot(400, &app, [&] {
                view.evaluate("window.museWidgetGeometry?.layout === 'radial' && museWidgetRenderer.readPixels().data[(Math.floor(canvas.height/2)*canvas.width+Math.floor(canvas.width/2))*4+3] === 0", [&](const QVariant& value) {
                    check(value.toBool(), "radial spectrum leaves center empty");
                    const auto probeIndex = std::max(args.indexOf("--growth-probe"),args.indexOf("--gpu-probe"));
                    if (probeIndex >= 0 && probeIndex + 1 < args.size()) {
                        QFile probe(args.at(probeIndex+1));
                        if (!probe.open(QIODevice::ReadOnly)) {check(false,"growth probe readable"); app.exit(1); return;}
                        view.evaluate(QString::fromUtf8(probe.readAll()),[&](const QVariant& value) {
                            const auto results = value.toList();
                            check(results.size() >= (args.contains("--gpu-probe") ? 12 : 48),"all requested pixel probes measured");
                            for (const auto& result : results) {
                                const auto record = result.toMap();
                                const auto label = record.value("label").toString().toStdString();
                                check(record.value("passed").toBool(),label.c_str());
                            }
                            app.exit(failures ? 1 : 0);
                        });
                        return;
                    }
                    live = false;
                    view.post({{"type","audio"},{"version",1},{"streamId","widget:qa"},{"bands",nlohmann::json::array()}});
                    QTimer::singleShot(700, &app, [&] {
                        view.evaluate("Math.max(0,...levels)===0", [&](const QVariant& value) {
                            check(value.toBool(), "silence returns all bands to zero");
                            app.exit(failures ? 1 : 0);
                        });
                    });
                });
            });
        });
    });
    return app.exec();
}
