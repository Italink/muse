#include "Packages.h"
#include "StateStore.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <algorithm>
#include <iostream>
#include <sstream>

namespace {
int failures = 0;
void check(bool condition, const char* name)
{
    std::cout << (condition ? "PASS " : "FAIL ") << name << '\n';
    if (!condition) ++failures;
}
void write(const QString& path, const std::string& contents)
{
    QFile file(path);
    if (file.open(QIODevice::WriteOnly)) file.write(QByteArray::fromStdString(contents));
}
}
int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir temporary;
    const auto file = nativePath(temporary.filePath("settings.json"));
    StateStore store(file);
    store.load();
    check(store.value("values").is_object(), "missing settings defaults");
    store.value("selected") = "io.muse.test";
    store.value("widgets") = Json::array({{{"id", "io.muse.widget"}}});
    store.value("widgetValues")["io.muse.widget"] = {{"showLyrics", false}};
    store.rememberWindow("hub", {QPoint(-30, 80), QSize(900, 610), true});
    store.rememberWindow("io.muse.widget", {QPoint(120, 140), std::nullopt, false});
    check(store.save(), "atomic save");
    StateStore restored(file);
    restored.load();
    check(restored.value("selected") == "io.muse.test", "selected package round trip");
    check(restored.window("hub")->size == QSize(900, 610) && restored.window("hub")->maximized, "hub geometry round trip");
    check(restored.window("io.muse.widget")->position == QPoint(120, 140), "widget geometry round trip");
    check(restored.value("widgetValues")["io.muse.widget"]["showLyrics"] == false, "widget settings round trip");
    write(qpath(file), R"({"widgets":[{"id":"io.muse.old","x":10,"y":20}],"windows":{"hub":{"x":1e100,"y":2}}})");
    restored.load();
    check(restored.window("io.muse.old")->position == QPoint(10, 20), "legacy widget position migration");
    check(!restored.window("hub"), "reject oversized geometry");
    write(qpath(file), "{broken json");
    restored.load();
    check(restored.value("values").is_object(), "corrupt settings recovery");
    check(portablePath("assets/player.js") && !portablePath("../escape.html") && !portablePath("a/../../x.html"), "portable package paths");
    Json setting{{"key", "gain"}, {"label", "Gain"}, {"type", "number"}, {"min", 0}, {"max", 2}, {"step", 0.1}, {"default", 1}};
    check(validSettings(Json::array({setting})) && validValue(setting, 1.5) && !validValue(setting, 4), "setting validation");
    check(!validSettings(Json::array({setting, setting})), "duplicate setting rejected");
    const auto packageDirectory = temporary.filePath("packages/test");
    QDir().mkpath(packageDirectory);
    write(packageDirectory + "/index.html", "<!doctype html><title>Test</title>");
    Json manifest{{"schemaVersion", 1}, {"bridgeVersion", 1}, {"id", "io.muse.test"}, {"name", "Test"},
                  {"entry", "index.html"}, {"settings", Json::array({setting})}};
    write(packageDirectory + "/wallpaper.json", manifest.dump());
    std::vector<Package> packages;
    scanPackages(nativePath(temporary.filePath("packages")), packages);
    check(packages.size() == 1 && packages[0].card.at("id") == "io.muse.test", "package catalog scan");
    scanPackages(nativePath(temporary.filePath("packages")), packages);
    check(packages.size() == 1, "duplicate package ignored");
    manifest["entry"] = "../index.html";
    write(packageDirectory + "/wallpaper.json", manifest.dump());
    packages.clear();
    scanPackages(nativePath(temporary.filePath("packages")), packages);
    check(packages.empty(), "escaping package entry rejected");
    if (app.arguments().size() > 1) {
        const auto root = app.arguments().at(1);
        const auto example = [&](const char* directory, bool widget, const char* id, const char* name, const char* required) {
            std::vector<Package> catalog;
            scanPackages(nativePath(QDir(root).filePath(directory)), catalog, widget);
            const auto item = std::find_if(catalog.begin(), catalog.end(), [&](const Package& candidate) { return candidate.card.at("id") == id; });
            check(item != catalog.end(), "example retains stable package ID");
            if (item == catalog.end()) return;
            check(item->card.at("name") == name, "example has matching Chinese display name");
            const auto& settings = item->card.at("settings");
            bool retained = true;
            std::istringstream keys(required);
            for (std::string key; keys >> key;) {
                retained &= std::any_of(settings.begin(), settings.end(), [&](const Json& entry) { return entry.at("key") == key; });
            }
            check(retained && validSettings(settings), "example retains all adjustable parameter keys and valid schemas");
        };
        example("wallpapers", false, "io.muse.spectrum-bars", "壁纸示例",
            "audioSource stemPerformance analysisAdapt analysisGainDb analysisResponse analysisPeakWidth analysisContrast analysisValleyFloor analysisToneWeight "
            "gain releaseMs displayMode direction barCount barWidth accentColor backgroundColor opacity plotWidth plotHeight baseline showBaseline showNowPlaying showCover showLyrics");
        example("widgets", true, "io.muse.now-playing", "挂件示例",
            "windowWidth windowHeight padding trackGap rowGap textAlign showCover coverSize coverRadius showArtist showAlbum titleSize subtitleSize "
            "showLyrics lyricLines lyricSize lyricsOffsetMs showSpectrum spectrumMode barCount barWidth lineWidth spectrumGain spectrumReleaseMs spectrumHeight "
            "spectrumOpacity spectrumPalette spectrumColor spectrumEndColor theme customColors backgroundColor textColor mutedColor");
    }
    return failures ? 1 : 0;
}
