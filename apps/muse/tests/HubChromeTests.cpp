#include "App.h"
#include "WebSurface.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QWebEngineView>
#include <algorithm>
#include <iostream>

int main(int argc, char** argv)
{
    WebSurface::registerScheme();
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    app.setStyle("Fusion");
    QTemporaryDir data;
    QFile settings(data.filePath("settings.json"));
    if (!settings.open(QIODevice::WriteOnly)) return 1;
    settings.write(R"({"lightTheme":true,"selected":"io.muse.spectrum-bars","values":{"io.muse.spectrum-bars":{"gain":1.25}},"widgetValues":{"io.muse.now-playing":{"padding":11}}})");
    settings.close();
    const auto writeText = [](const QString& path, const QByteArray& content) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(content) == content.size();
    };
    const auto detailDir = data.filePath("wallpapers/detail-sample");
    const auto legacyDir = data.filePath("wallpapers/legacy-sample");
    if (!QDir().mkpath(detailDir) || !QDir().mkpath(legacyDir)) return 1;
    QImage sampleCover(640, 360, QImage::Format_RGB32);
    {
        QPainter painter(&sampleCover);
        QLinearGradient gradient(0, 0, 640, 360);
        gradient.setColorAt(0.0, QColor("#0d2238"));
        gradient.setColorAt(0.55, QColor("#155a74"));
        gradient.setColorAt(1.0, QColor("#081421"));
        painter.fillRect(sampleCover.rect(), gradient);
    }
    if (!sampleCover.save(detailDir + "/thumbnail.png", "PNG")) return 1;
    if (!writeText(detailDir + "/index.html", "<!doctype html><title>Detail Sample</title>")) return 1;
    if (!writeText(detailDir + "/wallpaper.json",
            R"({"schemaVersion":1,"bridgeVersion":1,"id":"io.muse.detail-sample","name":"极光星海示例","version":"2.1.0","author":"italink","description":"用于验收左图右信息详情页与作者、版本、描述字段展示的动态壁纸示例。","entry":"index.html","thumbnail":"thumbnail.png","settings":[]})"))
        return 1;
    if (!writeText(legacyDir + "/index.html", "<!doctype html><title>Legacy Sample</title>")) return 1;
    if (!writeText(legacyDir + "/wallpaper.json",
            R"({"schemaVersion":1,"bridgeVersion":1,"id":"io.muse.legacy-sample","name":"旧版壁纸示例","entry":"index.html","settings":[]})"))
        return 1;
    const auto output = app.arguments().at(2);
    QDir().mkpath(output);
    AppOptions options;
    options.dataDirectory = data.path();
    options.audioFile = app.arguments().at(1);
    options.preview = true;
    int failures = 0, phase = 0;
    int audioMinCanvasH = 0, audioMinWindowH = 0;
    bool pending = false;
    QPointer<WebSurface> hub;
    QTimer timer;
    QElapsedTimer elapsed;
    elapsed.start();
    const auto check = [&](bool condition, const char* label) {
        std::cout << (condition ? "PASS " : "FAIL ") << label << '\n';
        if (!condition) ++failures;
    };
    const auto button = [&](const char* name) { return hub->findChild<QToolButton*>(name); };
    const auto capture = [&](const QString& name) { check(hub->grab().save(output + '/' + name + ".png"), "actual window screenshot saved"); };
    const auto probe = [&](const QString& script, std::function<void(const QVariant&)> result) {
        pending = true;
        hub->evaluate(script, [&, result = std::move(result)](const QVariant& value) {
            pending = false;
            result(value);
        });
    };
    QObject::connect(&timer, &QTimer::timeout, &app, [&] {
        if (elapsed.elapsed() > 22000) { std::cout << "FAIL test timeout, phase=" << phase << '\n'; app.exit(1); return; }
        if (pending) return;
        if (!hub) {
            for (auto* window : QApplication::topLevelWidgets())
                if (window->objectName() == "muse-hub") hub = dynamic_cast<WebSurface*>(window);
        }
        if (!hub || elapsed.elapsed() < 300) return;
        if (phase == 0) {
            probe(R"JS((() => {
                if (!document.querySelector('.card-name strong')) return {};
                return {font:getComputedStyle(document.documentElement).fontFamily,
                    accent:getComputedStyle(document.documentElement).getPropertyValue('--accent').trim(),
                    columns:getComputedStyle(document.querySelector('.dashboard')).gridTemplateColumns,
                    wallpaperName:document.querySelector('#current-card .card-name strong')?.textContent,
                    imagesReady:[...document.images].every(image => image.complete && image.naturalWidth > 0)};
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty() || !record.value("imagesReady").toBool()) return;
                check(hub->windowFlags().testFlag(Qt::FramelessWindowHint), "single custom caption without native titlebar");
                int iconOnly = 0;
                for (const auto* control : hub->findChildren<QToolButton*>())
                    if (control->text().isEmpty() && !control->accessibleName().isEmpty()) ++iconOnly;
                check(iconOnly == 5, "five accessible icon-only caption controls");
                const auto* caption = hub->findChild<QWidget*>("muse-titlebar");
                check(caption && caption->height() == 36, "compact 36 logical pixel caption height");
                check(record.value("font").toString().contains("Microsoft YaHei UI"), "explicit CJK sans-serif fallback");
                check(record.value("accent").toString() == "#00abc7", "reference cyan accent in light theme");
                check(record.value("columns").toString().split(' ').size() == 2, "reference two-pane layout");
                check(record.value("wallpaperName").toString() == "壁纸示例", "Hub displays renamed wallpaper example");
                capture("home-light");
                std::cout << "DevicePixelRatio=" << hub->devicePixelRatioF() << '\n';
                button("muse-nav-widgets")->click();
                phase = 1;
            });
        } else if (phase == 1) {
            probe(R"JS(({ready:document.querySelector('#page-title').textContent === '桌面挂件' && !!document.querySelector('#gallery [data-widget]'),
                name:document.querySelector('#gallery [data-widget] .card-name strong')?.textContent}))JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (!record.value("ready").toBool()) return;
                check(record.value("name").toString() == "挂件示例", "Hub displays renamed widget example");
                check(button("muse-nav-widgets")->isChecked(), "native navigation and real gallery stay synchronized");
                capture("widgets-light");
                button("muse-settings")->click();
                phase = 2;
            });
        } else if (phase == 2) {
            probe(R"JS((() => {
                if (document.querySelector('#app-settings').hidden) return {};
                const visible = element => !!element && element.getClientRects().length > 0;
                const back = document.querySelector('#app-settings-back');
                const grid = document.querySelector('.app-settings-grid');
                return {headings:[...document.querySelectorAll('h1')].filter(visible).length,
                    browseHeading:visible(document.querySelector('.page-heading')),
                    audioEntry:visible(document.querySelector('#quick-settings')),
                    captureCard:visible(document.querySelector('#capture-section')),
                    pauseFullscreen:visible(document.querySelector('#pause-on-fullscreen')),
                    back:visible(back),
                    backLeft:back ? Math.round(back.getBoundingClientRect().left) : 9999,
                    gridCols:grid ? getComputedStyle(grid).gridTemplateColumns.split(' ').length : 0,
                    wide:window.innerWidth >= 960};
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                check(true, "caption settings opens real application settings");
                check(record.value("headings").toInt() == 1, "application settings has one visible page title");
                check(!record.value("browseHeading").toBool(), "application settings omits duplicate browse header");
                check(!record.value("audioEntry").toBool() && !record.value("captureCard").toBool(),
                    "application settings stays focused on app preferences without redundant audio controls");
                check(record.value("pauseFullscreen").toBool() && record.value("back").toBool(),
                    "application settings preserves desktop preference and back action");
                check(record.value("backLeft").toInt() <= 48, "application settings back button stays anchored top-left");
                check(!record.value("wide").toBool() || record.value("gridCols").toInt() == 2,
                    "wide application settings uses two-column card grid");
                capture("settings-light");
                button("muse-theme")->click();
                phase = 3;
            });
        } else if (phase == 3) {
            probe("document.documentElement.dataset.theme === 'dark'", [&](const QVariant& value) {
                if (!value.toBool()) return;
                check(!hub->findChild<QWidget*>("muse-titlebar")->property("lightTheme").toBool(), "native and Web dark themes match");
                capture("settings-dark");
                button("muse-nav-wallpapers")->click();
                phase = 4;
            });
        } else if (phase == 4) {
            probe("!document.querySelector('#wallpapers').hidden && !!document.querySelector('#gallery [data-package]')", [&](const QVariant& value) {
                if (!value.toBool()) return;
                capture("home-dark");
                button("muse-maximize")->click();
                phase = 5;
            });
        } else if (phase == 5) {
            check(hub->isMaximized() && hub->mask().isEmpty(), "maximize removes frame mask");
            capture("home-dark-maximized");
            button("muse-maximize")->click();
            check(!hub->isMaximized(), "maximize control restores window");
            button("muse-minimize")->click();
            check(hub->isMinimized(), "caption minimizes window");
            hub->showNormal();
            button("muse-close")->click();
            check(!hub->isVisible(), "caption close preserves hide-to-tray behavior");
            hub->show();
            button("muse-theme")->click();
            hub->resize(440, 720);
            phase = 6;
        } else if (phase == 6) {
            probe(R"JS(({light:document.documentElement.dataset.theme === 'light',
                fits:document.documentElement.scrollWidth <= document.documentElement.clientWidth,
                columns:getComputedStyle(document.querySelector('.dashboard')).gridTemplateColumns}))JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (!record.value("light").toBool()) return;
                check(record.value("fits").toBool(), "narrow viewport has no horizontal overflow");
                check(record.value("columns").toString().split(' ').size() == 1, "narrow viewport stacks content panes");
                check(!button("muse-nav-wallpapers")->isVisible(), "narrow caption keeps controls clear");
                capture("home-light-narrow");
                hub->resize(1100, 720);
                hub->evaluate("document.querySelector('#current-card .card').click()");
                phase = 7;
            });
        } else if (phase == 7 || phase == 12) {
            probe(R"JS((() => {
                if (document.querySelector('#settings').hidden) return {};
                const visible = element => element.getClientRects().length > 0;
                const schema = settingsWidgetId ? widgetCatalog.packages.find(item => item.id === settingsWidgetId).settings
                    : state.packages.find(item => item.id === state.selected).settings;
                const node = key => document.querySelector('[data-setting-key="'+key+'"]');
                return {headings:[...document.querySelectorAll('h1')].filter(visible).length,
                    browseHeading:visible(document.querySelector('.page-heading')),
                    controls:document.querySelectorAll('#settings-content [data-setting]').length,
                    nested:schema.every(item => Object.keys(item.visibleWhen || {}).every(key => node(key).contains(node(item.key))
                        && node(key).closest('.settings-column') === node(item.key).closest('.settings-column'))),
                    title:document.querySelector('#settings-wallpaper-name').textContent,
                    savedGain:document.querySelector('[data-setting="gain"]')?.value,
                    savedPadding:document.querySelector('[data-setting="padding"]')?.value,
                    reset:visible(document.querySelector('#reset-settings')),
                    backLeft:Math.round(document.querySelector('#settings [data-back]').getBoundingClientRect().left),
                    widgetToggle:visible(document.querySelector('#widget-toggle'))};
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                check(record.value("headings").toInt() == 1 && !record.value("browseHeading").toBool(),
                    phase == 7 ? "wallpaper settings has one header" : "widget settings has one header");
                check(record.value("backLeft").toInt() <= 48, "package settings back button stays anchored top-left");
                check(record.value("controls").toInt() >= (phase == 7 ? 61 : 39) && record.value("reset").toBool(),
                    "package settings preserves real controls and reset action");
                check(record.value("nested").toBool(),"conditional controls stay under their owners in the same column");
                check(record.value("title").toString() == (phase == 7 ? "壁纸示例" : "挂件示例"), "settings header uses renamed example");
                check(phase == 7 ? record.value("savedGain").toDouble() == 1.25 : record.value("savedPadding").toInt() == 11,
                    "old package ID restores existing custom parameter value");
                check(record.value("widgetToggle").toBool() == (phase == 12), "widget enable action remains contextual");
                capture(phase == 7 ? "wallpaper-settings-light" : "widget-settings-light");
                button("muse-settings")->click();
                ++phase;
            });
        } else if (phase == 8 || phase == 13) {
            probe("!document.querySelector('#app-settings').hidden", [&](const QVariant& value) {
                if (!value.toBool()) return;
                hub->evaluate("document.querySelector('#app-settings-back').click()");
                ++phase;
            });
        } else if (phase == 9 || phase == 14) {
            probe("!document.querySelector('#settings').hidden && !document.querySelector('.page-heading').getClientRects().length", [&](const QVariant& value) {
                if (!value.toBool()) return;
                check(true, phase == 9 ? "application settings returns to wallpaper settings" : "application settings returns to widget settings");
                if (phase == 9) hub->evaluate("document.querySelector('#settings [data-back]').click()");
                else hub->resize(440, 720);
                ++phase;
            });
        } else if (phase == 10) {
            probe("!document.querySelector('#wallpapers').hidden && !!document.querySelector('.page-heading').getClientRects().length && !document.querySelector('#quick-settings')", [&](const QVariant& value) {
                if (!value.toBool()) return;
                check(true, "returning to library restores browse heading without redundant audio button");
                button("muse-nav-widgets")->click();
                phase = 11;
            });
        } else if (phase == 11) {
            probe("!!document.querySelector('#gallery [data-widget]')", [&](const QVariant& value) {
                if (!value.toBool()) return;
                hub->evaluate("document.querySelector('#gallery [data-widget]').click()");
                phase = 12;
            });
        } else if (phase == 15) {
            probe("document.documentElement.scrollWidth <= document.documentElement.clientWidth", [&](const QVariant& value) {
                check(value.toBool(), "narrow widget settings has no horizontal overflow");
                capture("widget-settings-narrow");
                hub->evaluate("document.querySelector('#settings [data-back]').click()");
                phase = 16;
            });
        } else if (phase == 16 || phase == 19) {
            probe("!document.querySelector('#wallpapers').hidden && document.querySelector('#library-widgets').getAttribute('aria-selected') === 'true'", [&](const QVariant& value) {
                if (!value.toBool()) return;
                check(button("muse-nav-widgets")->isChecked(), "settings back preserves widget library and native navigation");
                if (phase == 16) {
                    button("muse-settings")->click();
                    phase = 17;
                    return;
                }
                hub->resize(1100, 720);
                phase = 20;
            });
        } else if (phase == 20) {
            probe(R"JS((() => {
                const card = document.querySelector('#gallery [data-widget]');
                if (!card || window.innerWidth < 900) return {};
                const r = card.getBoundingClientRect();
                return {x: Math.round(r.left + r.width / 2), y: Math.round(r.top + r.height / 2)};
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                auto* target = hub->browser()->focusProxy() ? hub->browser()->focusProxy() : static_cast<QWidget*>(hub->browser());
                const QPointF local(record.value("x").toDouble(), record.value("y").toDouble());
                const QPointF global = target->mapToGlobal(local.toPoint());
                QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::RightButton, Qt::RightButton, Qt::NoModifier);
                QMouseEvent release(QEvent::MouseButtonRelease, local, global, Qt::RightButton, Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(target, &press);
                QApplication::sendEvent(target, &release);
                phase = 21;
            });
        } else if (phase == 21) {
            probe(R"JS((() => {
                const menu = document.querySelector('#context-menu');
                if (!menu || menu.hidden) return {};
                return {actions: [...menu.querySelectorAll('[data-menu-action]')].map(el => el.dataset.menuAction)};
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                const auto actions = record.value("actions").toStringList();
                check(actions.contains("enable") && actions.contains("settings") && actions.contains("open-dir") && actions.contains("copy-id"),
                      "widget card right-click opens themed context menu");
                capture("context-menu-widget");
                hub->evaluate("document.querySelector('#context-menu [data-menu-action=\"enable\"]').click()");
                phase = 22;
            });
        } else if (phase == 22) {
            probe(R"JS((() => {
                const active = document.querySelector('#widget-active [data-widget]');
                if (!active) return {};
                const r = active.getBoundingClientRect();
                return {x: Math.round(r.left + r.width / 2), y: Math.round(r.top + r.height / 2)};
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                auto* target = hub->browser()->focusProxy() ? hub->browser()->focusProxy() : static_cast<QWidget*>(hub->browser());
                const QPointF local(record.value("x").toDouble(), record.value("y").toDouble());
                const QPointF global = target->mapToGlobal(local.toPoint());
                QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::RightButton, Qt::RightButton, Qt::NoModifier);
                QMouseEvent release(QEvent::MouseButtonRelease, local, global, Qt::RightButton, Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(target, &press);
                QApplication::sendEvent(target, &release);
                phase = 23;
            });
        } else if (phase == 23) {
            probe(R"JS((() => {
                const menu = document.querySelector('#context-menu');
                if (!menu || menu.hidden) return {};
                return {actions: [...menu.querySelectorAll('[data-menu-action]')].map(el => el.dataset.menuAction)};
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                const auto actions = record.value("actions").toStringList();
                check(actions.contains("topmost") && actions.contains("edit") && actions.contains("disable"),
                      "active widget right-click exposes topmost, edit mode and disable");
                capture("context-menu-widget-active");
                hub->evaluate("document.querySelector('#context-menu [data-menu-action=\"disable\"]').click()");
                button("muse-nav-wallpapers")->click();
                phase = 24;
            });
        } else if (phase == 24) {
            probe(R"JS((() => {
                const card = document.querySelector('#gallery [data-package="io.muse.spectrum-bars"]');
                if (!card || document.querySelector('#widget-active [data-widget]')) return {};
                const r = card.getBoundingClientRect();
                return {x: Math.round(r.left + r.width / 2), y: Math.round(r.top + r.height / 2)};
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                auto* target = hub->browser()->focusProxy() ? hub->browser()->focusProxy() : static_cast<QWidget*>(hub->browser());
                const QPointF local(record.value("x").toDouble(), record.value("y").toDouble());
                const QPointF global = target->mapToGlobal(local.toPoint());
                QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::RightButton, Qt::RightButton, Qt::NoModifier);
                QMouseEvent release(QEvent::MouseButtonRelease, local, global, Qt::RightButton, Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(target, &press);
                QApplication::sendEvent(target, &release);
                phase = 25;
            });
        } else if (phase == 25) {
            probe(R"JS((() => {
                const menu = document.querySelector('#context-menu');
                if (!menu || menu.hidden) return {};
                return {actions: [...menu.querySelectorAll('[data-menu-action]')].map(el => el.dataset.menuAction)};
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                const auto actions = record.value("actions").toStringList();
                check(actions.contains("settings") && actions.contains("pause") && actions.contains("open-dir") && actions.contains("copy-id"),
                      "wallpaper card right-click opens themed context menu");
                capture("context-menu-wallpaper");
                hub->evaluate("document.querySelector('#gallery [data-package=\"io.muse.detail-sample\"]').click()");
                button("muse-maximize")->click();
                phase = 26;
            });
        } else if (phase == 26) {
            probe(R"JS((() => {
                const page = document.querySelector('#details');
                if (!page || page.hidden) return {};
                const back = page.querySelector('[data-back]');
                const media = page.querySelector('.detail-media');
                const info = page.querySelector('.detail-info');
                const desc = page.querySelector('[data-detail-description]');
                const apply = page.querySelector('.detail-apply');
                const img = media?.querySelector('img');
                if (!back || !media || !info || !desc || !apply || (img && (!img.complete || !img.naturalWidth))) return {};
                const br = back.getBoundingClientRect();
                const mr = media.getBoundingClientRect();
                const ir = info.getBoundingClientRect();
                const dr = desc.getBoundingClientRect();
                const ar = apply.getBoundingClientRect();
                return {
                    backLeft: Math.round(br.left),
                    backTop: Math.round(br.top),
                    sideBySide: mr.right <= ir.left + 1 && Math.abs(mr.top - ir.top) <= 4,
                    applyBelowDesc: ar.top >= dr.bottom && ar.bottom <= ir.bottom + 2,
                    fits: document.documentElement.scrollWidth <= document.documentElement.clientWidth,
                    author: page.querySelector('[data-detail-author]')?.textContent,
                    version: page.querySelector('[data-detail-version]')?.textContent,
                    description: desc.textContent,
                    title: page.querySelector('.detail-title')?.textContent,
                    width: window.innerWidth
                };
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty() || !hub->isMaximized()) return;
                check(record.value("backLeft").toInt() <= 48 && record.value("backTop").toInt() <= 60,
                    "maximized detail page anchors back button at top-left");
                check(record.value("sideBySide").toBool(),
                    "wide detail page places preview image on the left and info panel on the right");
                check(record.value("applyBelowDesc").toBool(),
                    "detail page places apply button below description inside info panel");
                check(record.value("fits").toBool(), "maximized detail page has no horizontal overflow");
                check(record.value("title").toString() == "极光星海示例"
                    && record.value("author").toString() == "italink"
                    && record.value("version").toString() == "2.1.0"
                    && record.value("description").toString().contains("左图右信息"),
                    "detail page displays title, author, version and description");
                capture("detail-light-maximized");
                button("muse-theme")->click();
                phase = 27;
            });
        } else if (phase == 27) {
            probe("document.documentElement.dataset.theme === 'dark' && !document.documentElement.classList.contains('is-theme-switching') && !document.querySelector('#details').hidden", [&](const QVariant& value) {
                if (!value.toBool()) return;
                capture("detail-dark-maximized");
                button("muse-theme")->click();
                button("muse-maximize")->click();
                hub->resize(440, 720);
                phase = 28;
            });
        } else if (phase == 28) {
            probe(R"JS((() => {
                const page = document.querySelector('#details');
                if (!page || page.hidden || window.innerWidth > 500 || document.documentElement.dataset.theme !== 'light') return {};
                const br = page.querySelector('[data-back]').getBoundingClientRect();
                const mr = page.querySelector('.detail-media').getBoundingClientRect();
                const ir = page.querySelector('.detail-info').getBoundingClientRect();
                return {
                    backLeft: Math.round(br.left),
                    stacked: mr.bottom <= ir.top + 1,
                    fits: document.documentElement.scrollWidth <= document.documentElement.clientWidth
                };
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                check(record.value("backLeft").toInt() <= 48, "narrow detail page keeps back button at top-left");
                check(record.value("stacked").toBool(), "narrow detail page stacks preview above info panel");
                check(record.value("fits").toBool(), "narrow detail page has no horizontal overflow");
                capture("detail-light-narrow");
                hub->evaluate("document.querySelector('#details [data-back]').click()");
                hub->resize(1100, 720);
                phase = 29;
            });
        } else if (phase == 29) {
            probe("!!document.querySelector('#gallery [data-package=\"io.muse.legacy-sample\"]') && !document.querySelector('#wallpapers').hidden", [&](const QVariant& value) {
                if (!value.toBool()) return;
                hub->evaluate("document.querySelector('#gallery [data-package=\"io.muse.legacy-sample\"]').click()");
                phase = 30;
            });
        } else if (phase == 30) {
            probe(R"JS((() => {
                const page = document.querySelector('#details');
                if (!page || page.hidden || page.querySelector('.detail-id')?.textContent !== 'io.muse.legacy-sample') return {};
                return {
                    author: page.querySelector('[data-detail-author]')?.textContent,
                    version: page.querySelector('[data-detail-version]')?.textContent,
                    description: page.querySelector('[data-detail-description]')?.textContent
                };
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                check(record.value("author").toString() == "未署名"
                    && record.value("version").toString() == "—"
                    && record.value("description").toString() == "暂无描述",
                    "legacy package without optional metadata displays clean placeholders");
                button("muse-nav-audio")->click();
                phase = 31;
            });
        } else if (phase == 31) {
            probe(R"JS((() => {
                const page = document.querySelector('#audio-control');
                if (!page || page.hidden) return {};
                const canvas = document.querySelector('#ac-spectrum-canvas');
                const cr = canvas?.getBoundingClientRect();
                const grid = document.querySelector('.audio-console-grid');
                const params = document.querySelector('.audio-params-controls');
                const liveText = document.querySelector('#audio-live-text')?.textContent || '';
                const monitorText = document.querySelector('#ac-monitor-metrics')?.textContent || '';
                if (!cr || cr.width < 200 || !monitorText || monitorText === '等待音频输入') return {};
                return {
                    title: document.querySelector('#page-title')?.textContent,
                    noQuickSettings: !document.querySelector('#quick-settings'),
                    hasSmtc: !!document.querySelector('#ac-smtc-session'),
                    hasParams: !!document.querySelector('#ac-bands') && !!document.querySelector('#ac-gain'),
                    gridCols: grid ? getComputedStyle(grid).gridTemplateColumns.split(' ').length : 0,
                    fitsX: document.documentElement.scrollWidth <= document.documentElement.clientWidth,
                    fitsY: document.documentElement.scrollHeight <= document.documentElement.clientHeight,
                    paramsFitY: !params || params.scrollHeight <= params.clientHeight + 1,
                    liveReady: liveText.length > 0,
                    canvasH: Math.round(cr.height)
                };
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                check(button("muse-nav-audio")->isChecked(), "native navigation highlights Audio Control tab");
                check(record.value("title").toString() == "音频控制" && record.value("noQuickSettings").toBool(),
                    "Audio Control tab renders dedicated console heading without header audio-settings button");
                check(record.value("hasSmtc").toBool() && record.value("hasParams").toBool(),
                    "Audio Control tab exposes SMTC selector and full analysis controls");
                check(record.value("gridCols").toInt() == 2 && record.value("fitsX").toBool()
                    && record.value("fitsY").toBool() && record.value("paramsFitY").toBool(),
                    "Audio Control tab fits viewport cleanly with zero vertical or horizontal scrollbars");
                capture("audio-light");
                hub->evaluate(R"JS((() => {
                    const sel = document.querySelector('#ac-source');
                    sel.value = 'mixed';
                    sel.dispatchEvent(new Event('change', {bubbles: true}));
                    document.querySelector('[data-band-preset="128"]').click();
                })())JS");
                phase = 32;
            });
        } else if (phase == 32) {
            probe(R"JS((() => {
                if (document.querySelector('#ac-bands')?.value !== '128' || document.querySelector('#ac-source')?.value !== 'mixed') return {};
                const bar = document.querySelector('.audio-source-bar');
                const br = bar?.getBoundingClientRect();
                return {
                    singleRow: !!br && br.height <= 42,
                    fitsX: document.documentElement.scrollWidth <= document.documentElement.clientWidth,
                    fitsY: document.documentElement.scrollHeight <= document.documentElement.clientHeight
                };
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                QFile saved(data.filePath("settings.json"));
                if (!saved.open(QIODevice::ReadOnly)) return;
                const auto state = QJsonDocument::fromJson(saved.readAll()).object();
                if (state.value("audioAnalysis").toObject().value("bandCount").toInt() != 128) return;
                if (state.value("audioInput").toObject().value("mode").toString() != "mixed") return;
                check(true, "Audio Control analysis parameter and input mode persist to settings.json");
                check(record.value("singleRow").toBool() && record.value("fitsX").toBool() && record.value("fitsY").toBool(),
                    "mixed capture mode keeps source bar single-row with zero scrollbars");
                capture("audio-mixed-light");
                hub->evaluate("document.querySelector('#ac-tab-stems').click()");
                phase = 33;
            });
        } else if (phase == 33) {
            probe(R"JS((() => {
                const panel = document.querySelector('#ac-stems-panel');
                if (!panel || panel.hidden) return {};
                return {
                    tiles: panel.querySelectorAll('.audio-stem-tile').length,
                    fitsX: document.documentElement.scrollWidth <= document.documentElement.clientWidth,
                    fitsY: document.documentElement.scrollHeight <= document.documentElement.clientHeight
                };
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                check(record.value("tiles").toInt() == 4 && record.value("fitsX").toBool() && record.value("fitsY").toBool(),
                    "real-time 4-stem sub-tab renders four track monitors cleanly with zero scrollbars");
                capture("audio-stems-light");
                hub->evaluate("document.querySelector('#ac-tab-mix').click()");
                hub->resize(500, 400);
                phase = 34;
            });
        } else if (phase == 34) {
            probe(R"JS((() => {
                const mix = document.querySelector('#ac-mix-panel');
                const canvas = document.querySelector('#ac-spectrum-canvas');
                const params = document.querySelector('.audio-params-controls');
                if (!mix || mix.hidden || !canvas) return {};
                const cr = canvas.getBoundingClientRect();
                if (cr.height < 60) return {};
                return {
                    fitsX: document.documentElement.scrollWidth <= document.documentElement.clientWidth,
                    fitsY: document.documentElement.scrollHeight <= document.documentElement.clientHeight,
                    paramsFitY: !params || params.scrollHeight <= params.clientHeight + 1,
                    canvasH: Math.round(cr.height)
                };
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                const auto* screen = hub->screen() ? hub->screen() : QGuiApplication::primaryScreen();
                const QRect work = screen ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);
                const int expectedMinW = std::min(960, work.width());
                const int expectedMinH = std::min(640, work.height());
                check(hub->width() >= expectedMinW && hub->height() >= expectedMinH,
                    "Audio Control tab enforces minimum window size");
                check(record.value("fitsX").toBool() && record.value("fitsY").toBool() && record.value("paramsFitY").toBool(),
                    "minimum Audio Control window size stays free of scrollbars");
                audioMinCanvasH = record.value("canvasH").toInt();
                audioMinWindowH = hub->height();
                capture("audio-min-light");
                button("muse-theme")->click();
                button("muse-maximize")->click();
                phase = 35;
            });
        } else if (phase == 35) {
            probe(R"JS((() => {
                if (document.documentElement.dataset.theme !== 'dark'
                    || document.documentElement.classList.contains('is-theme-switching')
                    || document.querySelector('#ac-mix-panel').hidden) return {};
                const cr = document.querySelector('#ac-spectrum-canvas')?.getBoundingClientRect();
                if (!cr) return {};
                return {
                    fitsX: document.documentElement.scrollWidth <= document.documentElement.clientWidth,
                    fitsY: document.documentElement.scrollHeight <= document.documentElement.clientHeight,
                    canvasH: Math.round(cr.height)
                };
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty() || !hub->isMaximized()) return;
                const bool grew = (hub->height() <= audioMinWindowH + 20)
                    || (record.value("canvasH").toInt() > audioMinCanvasH);
                check(grew && record.value("fitsX").toBool() && record.value("fitsY").toBool(),
                    "maximized Audio Control tab adaptively stretches spectrum canvas with zero scrollbars");
                capture("audio-dark-maximized");
                button("muse-maximize")->click();
                button("muse-theme")->click();
                button("muse-nav-wallpapers")->click();
                phase = 36;
            });
        } else if (phase == 36) {
            probe(R"JS((() => {
                if (document.querySelector('#wallpapers').hidden || !document.querySelector('#audio-control').hidden) return {};
                const canvas = document.querySelector('#ac-spectrum-canvas');
                return {
                    activeClass: document.documentElement.classList.contains('audio-console-active'),
                    canvasW: canvas ? canvas.width : -1,
                    canvasH: canvas ? canvas.height : -1
                };
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                check(!record.value("activeClass").toBool()
                    && record.value("canvasW").toInt() == 0 && record.value("canvasH").toInt() == 0,
                    "leaving Audio Control tab immediately releases canvas buffers and viewport lock");
                check(hub->minimumWidth() <= 440 && hub->minimumHeight() <= 360,
                    "leaving Audio Control tab restores normal window minimum size");
                timer.stop();
                app.exit(failures ? 1 : 0);
            });
        } else if (phase == 17) {
            probe(R"JS((() => {
                if (document.querySelector('#app-settings').hidden) return {};
                const visible = element => !!element && element.getClientRects().length > 0;
                return {headings:[...document.querySelectorAll('h1')].filter(visible).length,
                    fits:document.documentElement.scrollWidth <= document.documentElement.clientWidth,
                    audioEntry:visible(document.querySelector('#quick-settings'))};
            })())JS", [&](const QVariant& value) {
                const auto record = value.toMap();
                if (record.isEmpty()) return;
                check(record.value("headings").toInt() == 1 && !record.value("audioEntry").toBool(),
                    "narrow application settings remains free of duplicate content");
                check(record.value("fits").toBool(), "narrow application settings has no horizontal overflow");
                capture("settings-light-narrow");
                hub->evaluate("const sw = document.querySelector('#pause-on-fullscreen'); sw.click()");
                phase = 18;
            });
        } else if (phase == 18) {
            probe("!document.querySelector('#pause-on-fullscreen').disabled && !document.querySelector('#pause-on-fullscreen').checked", [&](const QVariant& value) {
                if (!value.toBool()) return;
                QFile saved(data.filePath("settings.json"));
                if (!saved.open(QIODevice::ReadOnly)) { check(false, "settings state readable"); app.exit(1); return; }
                const auto state = QJsonDocument::fromJson(saved.readAll()).object();
                check(state.value("pauseOnFullscreen").toBool(true) == false, "app setting change reaches native persisted state");
                hub->evaluate("document.querySelector('#app-settings-back').click()");
                phase = 19;
            });
        }
    });
    timer.start(160);
    return runMuse(options);
}
