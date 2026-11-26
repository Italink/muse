#include "WebSurface.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTimer>
#include <iostream>

int main(int argc, char** argv)
{
    WebSurface::registerScheme();
    QApplication app(argc, argv);
    QTemporaryDir temporary;
    QFile html(temporary.filePath("index.html"));
    if (!html.open(QIODevice::WriteOnly)) return 1;
    html.write(R"HTML(<!doctype html><title>Bridge check</title><script>
      muse.addEventListener('message', async ({data}) => {
        if (data.type !== 'test') return;
        const results = {queuedHandshake: true, legacyAlias: muse === chrome.webview};
        try { results.localFetch = (await (await fetch('payload.json')).json()).value === 42; }
        catch { results.localFetch = false; }
        for (const [key, url] of Object.entries({
          externalBlocked: 'https://example.com/muse-test',
          crossPackageBlocked: 'muse://other/index.html',
          fileBlocked: 'file:///C:/Windows/win.ini',
          traversalBlocked: 'muse://test/%2e%2e/outside.txt',
        })) {
          try { results[key] = !(await fetch(url)).ok; } catch { results[key] = true; }
        }
        muse.postMessage({type:'results', results});
      });
      muse.postMessage({type:'ready', version:1});
    </script>)HTML");
    html.close();
    QFile payload(temporary.filePath("payload.json"));
    if (!payload.open(QIODevice::WriteOnly)) return 1;
    payload.write("{\"value\":42}");
    payload.close();
    WebSurface surface(temporary.path(), "test", "index.html", WebSurface::Role::Wallpaper);
    bool complete = false;
    surface.receive = [&](const nlohmann::json& message) {
        if (message.value("type", "") == "ready") surface.post({{"type", "test"}});
        else if (message.value("type", "") == "results") {
            bool ok = true;
            for (const auto& [key, value] : message.at("results").items()) {
                std::cout << (value == true ? "PASS " : "FAIL ") << key << '\n';
                ok = ok && value == true;
            }
            complete = true;
            app.exit(ok ? 0 : 1);
        }
    };
    surface.failed = [&] { std::cout << "FAIL initial load\n"; app.exit(1); };
    surface.resize(480, 200);
    surface.show();
    QTimer::singleShot(12000, &app, [&] { if (!complete) { std::cout << "FAIL timeout\n"; app.exit(1); } });
    return app.exec();
}
