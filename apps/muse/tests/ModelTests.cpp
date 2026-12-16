#include "Packages.h"
#include "StateStore.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <algorithm>
#include <iostream>
#include <sstream>
#include <limits>
#include <random>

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
    check(widgetRenderPaddingRequest({{"type","renderPadding"},{"version",1},{"padding",12.5}}) == 13,
        "render padding rounds up fractional logical pixels");
    for (const auto& invalid : {Json(nullptr),Json::object(),Json{{"type","renderPadding"},{"version",1},{"padding",-1}},
         Json{{"type","renderPadding"},{"version",1},{"padding",257}},Json{{"type","renderPadding"},{"version",1},{"padding","32"}},
         Json{{"type","renderPadding"},{"version",2},{"padding",32}},Json{{"type","ready"},{"version",1},{"padding",32}},
         Json{{"type","renderPadding"},{"version",1},{"padding",std::numeric_limits<double>::infinity()}}})
        check(!widgetRenderPaddingRequest(invalid),"malformed or unbounded render padding rejected");
    bool reversible = true;
    for (const int x : {-1920,-200,0,500}) for (const int pad : {0,1,55,129,256}) {
        const QRect content(x,160,480,120);
        const auto render = widgetRenderBounds(content,pad);
        reversible &= widgetContentBounds(render,pad) == content && render.center() == content.center();
    }
    check(reversible,"overflow expansion preserves content position, size and center without cumulative drift");
    const std::vector<WidgetScreenArea> singleScreen{{QRect(0,0,1000,1000),QRect(0,0,1000,960)}};
    for (const auto& content : {QRect(-50,200,100,100),QRect(-90,200,100,100),QRect(990,200,100,100),
         QRect(200,-90,100,100),QRect(200,990,100,100),QRect(-50,-80,100,100)})
        check(widgetRecoveredContentBounds(content,singleScreen)==content,
            "partial offscreen placement including exactly ninety percent remains unchanged");
    for (const auto& content : {QRect(-91,200,100,100),QRect(991,200,100,100),QRect(200,-91,100,100),
         QRect(200,991,100,100),QRect(-50,-81,100,100)}) {
        const auto recovered = widgetRecoveredContentBounds(content,singleScreen);
        check(recovered!=content && recovered.size()==content.size() && singleScreen[0].available.contains(recovered),
            "strictly more than ninety percent outside recovers into the work area without resizing");
    }
    const QRect fractionalThreshold(-91,0,101,1);
    check(widgetRecoveredContentBounds(fractionalThreshold,singleScreen)!=fractionalThreshold,
        "integer area comparison retains a strict threshold for nondivisible content areas");
    const std::vector<WidgetScreenArea> dualScreen{{QRect(-1000,0,1000,1000),QRect(-1000,0,1000,960)},singleScreen[0]};
    check(widgetRecoveredContentBounds(QRect(-200,200,400,600),dualScreen)==QRect(-200,200,400,600),
        "content spanning adjacent monitors is not forced onto a single display");
    check(widgetRecoveredContentBounds(QRect(-800,200,400,600),dualScreen)==QRect(-800,200,400,600),
        "negative-coordinate secondary monitor counts as visible desktop");
    const std::vector<WidgetScreenArea> gapScreen{{QRect(0,0,100,100),QRect(0,0,100,100)},
        {QRect(190,0,100,100),QRect(190,0,100,100)}};
    const QRect gapContent(95,0,100,100);
    check(widgetVisibleArea(gapContent,gapScreen)==1000 && widgetRecoveredContentBounds(gapContent,gapScreen)==gapContent,
        "visible fractions on multiple disconnected monitors add up before applying the threshold");
    const std::vector<WidgetScreenArea> mirrored{singleScreen[0],singleScreen[0]};
    check(widgetVisibleArea(QRect(-94,0,100,100),mirrored)==600
        && widgetRecoveredContentBounds(QRect(-94,0,100,100),mirrored)!=QRect(-94,0,100,100),
        "overlapping and mirrored displays do not double-count visible pixels");
    const QRect removedDisplay(-800,200,400,600);
    check(widgetRecoveredContentBounds(removedDisplay,singleScreen)==QRect(0,200,400,600),
        "removed monitor restores an unreachable widget onto a connected display");
    check(widgetRecoveredContentBounds(QRect(-1500,200,400,600),dualScreen)==QRect(-1000,200,400,600),
        "fully lost content recovers to the nearest monitor rather than the primary monitor");
    const QRect taskbarContent(100,970,400,20);
    check(widgetRecoveredContentBounds(taskbarContent,singleScreen)==taskbarContent,
        "taskbar work area exclusion is not misclassified as being outside the screen");
    const std::vector<WidgetScreenArea> smallScreen{{QRect(0,0,800,450),QRect(0,0,800,400)}};
    const auto oversized = widgetRecoveredContentBounds(QRect(2000,0,640,600),smallScreen);
    check(oversized==QRect(160,0,640,600) && widgetRecoveredContentBounds(oversized,smallScreen)==oversized,
        "recovery preserves a 600 pixel content height even on a smaller display");
    check(widgetRecoveredContentBounds(QRect(-800,200,400,600),{})==QRect(-800,200,400,600),
        "temporarily missing screen inventory does not reset widget placement");
    auto partial = QRect(-90,200,100,100);
    for (int i=0;i<100;++i) partial=widgetRecoveredContentBounds(partial,singleScreen);
    check(partial==QRect(-90,200,100,100),"repeated periodic recovery does not squeeze a partially offscreen widget back inside");
    const QRect edgeContent(0,0,180,64);
    check(widgetRecoveredContentBounds(widgetContentBounds(widgetRenderBounds(edgeContent,256),256),singleScreen)==edgeContent,
        "transparent glow overflow is excluded from the content visibility threshold");
    std::mt19937 random(320600);
    bool areaMatches = true;
    for (int i=0;i<500;++i) {
        const QRect content(int(random()%120)-60,int(random()%120)-60,1+int(random()%80),1+int(random()%80));
        std::vector<WidgetScreenArea> screens;
        for (int n=0;n<4;++n) {
            const QRect rect(int(random()%160)-80,int(random()%160)-80,1+int(random()%100),1+int(random()%100));
            screens.push_back({rect,rect});
        }
        qint64 reference = 0;
        for (int y=content.top();y<=content.bottom();++y) for (int x=content.left();x<=content.right();++x)
            if (std::any_of(screens.begin(),screens.end(),[&](const WidgetScreenArea& screen) { return screen.geometry.contains(x,y); })) ++reference;
        areaMatches &= widgetVisibleArea(content,screens)==reference;
    }
    check(areaMatches,"screen-union area matches an exhaustive pixel reference for 500 seeded layouts");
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
    Json fontSetting{{"key", "lyricFont"}, {"label", "Font"}, {"type", "font"}, {"default", ""},
                     {"options", Json::array({{{"value", ""}, {"label", "Default"}}})}};
    check(validSettings(Json::array({fontSetting})) && validValue(fontSetting, "")
        && validValue(fontSetting, "Microsoft YaHei")
        && validValue(fontSetting, std::string("\xE6\xA5\xB7\xE4\xBD\x93"))
        && !validValue(fontSetting, "Bad;Font")
        && !validValue(fontSetting, "Bad\nFont")
        && !validValue(fontSetting, std::string(161, 'A'))
        && !validValue(fontSetting, 42), "font setting validation");
    check(!validSettings(Json::array({setting, setting})), "duplicate setting rejected");
    auto child = setting; child["key"] = "child"; child["parent"] = "gain";
    check(validSettings(Json::array({setting,child})),"valid parameter owner accepted");
    child["parent"] = "missing";
    check(!validSettings(Json::array({setting,child})),"unknown parameter owner rejected");
    child["parent"] = "child";
    check(!validSettings(Json::array({setting,child})),"self-parent parameter rejected");
    child["parent"] = "gain"; auto cyclic = setting; cyclic["parent"] = "child";
    check(!validSettings(Json::array({cyclic,child})),"cyclic parameter ownership rejected");
    const auto packageDirectory = temporary.filePath("packages/test");
    QDir().mkpath(packageDirectory);
    write(packageDirectory + "/index.html", "<!doctype html><title>Test</title>");
    Json manifest{{"schemaVersion", 1}, {"bridgeVersion", 1}, {"id", "io.muse.test"}, {"name", "Test"},
                  {"version", " 1.2.3 "}, {"author", " italink "}, {"description", "  Sample wallpaper copy.  "},
                  {"entry", "index.html"}, {"settings", Json::array({setting})}};
    write(packageDirectory + "/wallpaper.json", manifest.dump());
    std::vector<Package> packages;
    scanPackages(nativePath(temporary.filePath("packages")), packages);
    check(packages.size() == 1 && packages[0].card.at("id") == "io.muse.test", "package catalog scan");
    check(packages.size() == 1 && packages[0].card.value("version", "") == "1.2.3"
        && packages[0].card.value("author", "") == "italink"
        && packages[0].card.value("description", "") == "Sample wallpaper copy.",
        "optional version, author and description metadata are trimmed and preserved");
    manifest["author"] = "   ";
    manifest["description"] = 42;
    write(packageDirectory + "/wallpaper.json", manifest.dump());
    packages.clear();
    scanPackages(nativePath(temporary.filePath("packages")), packages);
    check(packages.size() == 1 && !packages[0].card.contains("author") && !packages[0].card.contains("description"),
        "blank or non-string optional metadata fields are omitted without rejecting the package");
    manifest.erase("author");
    manifest.erase("description");
    write(packageDirectory + "/wallpaper.json", manifest.dump());
    packages.clear();
    scanPackages(nativePath(temporary.filePath("packages")), packages);
    scanPackages(nativePath(temporary.filePath("packages")), packages);
    check(packages.size() == 1, "duplicate package ignored");
    manifest["entry"] = "../index.html";
    write(packageDirectory + "/wallpaper.json", manifest.dump());
    packages.clear();
    scanPackages(nativePath(temporary.filePath("packages")), packages);
    check(packages.empty(), "escaping package entry rejected");
    auto tallWidget = manifest;
    tallWidget["entry"] = "index.html";
    tallWidget["size"] = {{"width",400},{"height",600}};
    write(packageDirectory + "/widget.json",tallWidget.dump());
    std::vector<Package> tallPackages;
    scanPackages(nativePath(temporary.filePath("packages")),tallPackages,true);
    check(tallPackages.size()==1 && tallPackages[0].widgetSize.height()==600,"Widget Package accepts a 600 logical pixel height");
    tallWidget["size"]["height"] = 601;
    write(packageDirectory + "/widget.json",tallWidget.dump());
    tallPackages.clear();
    scanPackages(nativePath(temporary.filePath("packages")),tallPackages,true);
    check(tallPackages.empty(),"Widget Package rejects heights above 600");
    if (app.arguments().size() > 1) {
        const auto root = app.arguments().at(1);
        const auto example = [&](const char* directory, bool widget, const char* id, const char* name, const char* required) {
            std::vector<Package> catalog;
            scanPackages(nativePath(QDir(root).filePath(directory)), catalog, widget);
            const auto item = std::find_if(catalog.begin(), catalog.end(), [&](const Package& candidate) { return candidate.card.at("id") == id; });
            check(item != catalog.end(), "example retains stable package ID");
            if (item == catalog.end()) return;
            check(item->card.at("name") == name, "example has matching Chinese display name");
            check(item->card.value("author", "") == "italink" && !item->card.value("description", "").empty(),
                "built-in package declares author italink and description");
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
            "gain releaseMs displayMode spectrumMirror direction barCount barWidth accentColor backgroundColor opacity plotWidth plotHeight baseline showBaseline showNowPlaying showCover showLyrics");
        QFile wallpaperDefinition(QDir(root).filePath("wallpapers/spectrum-bars/wallpaper.json"));
        QFile wallpaperOffline(QDir(root).filePath("wallpapers/spectrum-bars/scene-settings.js"));
        if (wallpaperDefinition.open(QIODevice::ReadOnly) && wallpaperOffline.open(QIODevice::ReadOnly)) {
            const auto definition=Json::parse(wallpaperDefinition.readAll().toStdString());
            const auto line=wallpaperOffline.readLine();
            const auto begin=line.indexOf('=')+1,end=line.lastIndexOf(';');
            check(definition.at("settings").size()==61
                && Json::parse(line.mid(begin,end-begin).toStdString())==definition.at("settings"),
                "wallpaper offline defaults match all 61 Manifest settings");
        } else check(false,"wallpaper Manifest and offline schema readable");
        example("widgets", true, "io.muse.spectrum", "流光频谱",
            "spectrumLayout windowWidth windowHeight ringWindowWidth ringWindowHeight padding plotWidth linearDirection baseline bidirectionalBaseline ringRadius ringDirection ringRotation ringX ringY "
            "showSpectrum visualStyle spectrumMode barWidth lineWidth constellationSegments solarHalo artParticles stylePalette styleAccentColor spectrumPalette spectrumColor spectrumEndColor theme "
            "showBaseline baselineOpacity baselineWidth spectrumMirror frequencyReverse barCount spectrumGain spectrumReleaseMs amplitudeCurve spectrumHeight spectrumOpacity bloomStrength bloomRadius bloomResolution frameRate pixelRatio");
        std::vector<Package> widgets;
        scanPackages(nativePath(QDir(root).filePath("widgets")),widgets,true);
        const auto widget = std::find_if(widgets.begin(),widgets.end(),[](const Package& item) { return item.card.at("id") == "io.muse.spectrum"; });
        if (widget != widgets.end()) {
            const auto& card = widget->card;
            const auto& schema = card.at("settings");
            check(schema.size() == 45 && !card.value("media",true), "pure spectrum has 45 real settings and opts out of media");
            check(validWidgetSizeProfiles(card.at("sizeProfiles"),schema), "validated layout-specific size profiles");
            Json values = Json::object();
            for (const auto& item : schema) values[item.at("key").get<std::string>()] = item.at("default");
            for (const auto* layout : {"linear","radial"}) {
                auto tall = values;
                tall["spectrumLayout"] = layout;
                const auto keys = widgetDimensionKeys(card,tall);
                tall[keys.second] = 600;
                check(widgetSizeFromSettings(card,widget->widgetSize,tall).height()==600,
                    "both layout profiles retain a 600 logical pixel content height");
                check(widgetSizeLimits(card,tall).maximum.height()==600,
                    "both layout profiles expose a 600 logical pixel native resize maximum");
                const auto field = std::find_if(schema.begin(),schema.end(),[&](const Json& item) { return item.at("key")==keys.second; });
                check(field!=schema.end() && validValue(*field,600) && !validValue(*field,602),
                    "both layout height schemas accept 600 and reject values above the new maximum");
            }
            values["windowWidth"] = 368; values["windowHeight"] = 122;
            check(widgetSizeFromSettings(card,widget->widgetSize,values) == QSize(368,122), "legacy linear dimensions remain valid");
            values["spectrumLayout"] = "radial";
            check(widgetSizeFromSettings(card,widget->widgetSize,values) == QSize(300,300), "radial dimensions are independent");
            values["ringWindowWidth"] = 400; values["ringWindowHeight"] = 320;
            check(widgetSizeFromSettings(card,widget->widgetSize,values) == QSize(400,320), "radial dimensions use selected profile");
            values["spectrumLayout"] = "linear";
            check(widgetSizeFromSettings(card,widget->widgetSize,values) == QSize(368,122), "switching back restores linear dimensions");
            check(widgetSizeSetting(card,"spectrumLayout") && widgetSizeSetting(card,"ringWindowWidth")
                && !widgetSizeSetting(card,"bloomStrength"), "only profile geometry keys trigger native resizing");
            auto invalid = card.at("sizeProfiles"); invalid["selector"] = "padding";
            check(!validWidgetSizeProfiles(invalid,schema), "non-select size profile selector rejected");
            invalid = card.at("sizeProfiles"); invalid["profiles"]["radial"]["height"] = "spectrumGain";
            check(!validWidgetSizeProfiles(invalid,schema), "invalid size profile dimensions rejected");
            invalid = card.at("sizeProfiles"); invalid["profiles"].erase("radial");
            check(!validWidgetSizeProfiles(invalid,schema), "incomplete size profiles rejected");
            auto oversizedSchema = schema;
            for (auto& item : oversizedSchema) if (item.at("key")=="ringWindowHeight") item["max"]=601;
            check(!validWidgetSizeProfiles(card.at("sizeProfiles"),oversizedSchema),"size profiles reject content height limits above 600");
            QFile generated(QDir(root).filePath("widgets/spectrum/widget-settings.js"));
            check(generated.open(QIODevice::ReadOnly), "offline schema is readable");
            const auto line = generated.readLine();
            const auto begin = line.indexOf('=') + 1, end = line.lastIndexOf(';');
            const auto offline = Json::parse(line.mid(begin,end-begin).toStdString(),nullptr,false);
            check(offline == schema, "offline defaults exactly match Manifest schema");
        }
        check(std::any_of(widgets.begin(), widgets.end(), [](const Package& item) { return item.card.at("id") == "io.muse.clock"; }), "clock widget package discovered");
        check(std::any_of(widgets.begin(), widgets.end(), [](const Package& item) { return item.card.at("id") == "io.muse.media"; }), "media widget package discovered");
    }
    return failures ? 1 : 0;
}
