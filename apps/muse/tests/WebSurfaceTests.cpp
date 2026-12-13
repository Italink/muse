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
      let offlineOk = false;
      let warmupOk = false;
      muse.addEventListener('message', async ({data}) => {
        if (data.type === 'frame' && data.version === 1 && data.mode === 'offline') {
          if (data.frameIndex === 0) {
            warmupOk = data.warmup === true && Math.abs(data.timestamp - 0.25) < 1e-9 && Math.abs(data.delta - 0.016) < 1e-9;
          } else if (data.frameIndex === 1) {
            offlineOk = !data.warmup && Math.abs(data.timestamp - 0.266) < 1e-9 && Math.abs(data.delta - 0.016) < 1e-9;
          }
          muse.postMessage({type:'frameDone', version:1, frameIndex:data.frameIndex});
          return;
        }
        if (data.type !== 'test') return;
        const results = {queuedHandshake: true, legacyAlias: muse === chrome.webview, offlineFrameReceived: offlineOk && warmupOk};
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
      muse.postMessage({type:'ready', version:1, capabilities:{frameClock:true, parallelSlice:true}});
    </script>)HTML");
    html.close();
    QFile payload(temporary.filePath("payload.json"));
    if (!payload.open(QIODevice::WriteOnly)) return 1;
    payload.write("{\"value\":42}");
    payload.close();
    WebSurface surface(temporary.path(), "test", "index.html", WebSurface::Role::Wallpaper);
    bool complete = false;
    bool frameAcked = false;
    surface.frameDone = [&](std::uint64_t frameIndex) {
        if (frameIndex == 0) {
            surface.sendOfflineFrame(1, 0.266, 0.016, false);
        } else if (frameIndex == 1) {
            frameAcked = true;
            surface.post({{"type", "test"}});
        }
    };
    surface.receive = [&](const nlohmann::json& message) {
        if (message.value("type", "") == "ready") {
            if (!surface.isPageReady() || !surface.supportsFrameClock() || !surface.supportsParallelSlice()
                || !surface.diagnostics().value("frameClock", false)
                || !surface.diagnostics().value("parallelSlice", false)) {
                std::cout << "FAIL frameClockCapability\n";
                app.exit(1);
                return;
            }
            std::cout << "PASS frameClockCapability\n";
            surface.sendOfflineFrame(0, 0.25, 0.016, true);
        } else if (message.value("type", "") == "results") {
            bool ok = frameAcked;
            std::cout << (frameAcked ? "PASS " : "FAIL ") << "offlineFrameDone\n";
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
