#include "App.h"
#include "WebSurface.h"
#include "WidgetToolbar.h"
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMenu>
#include <QScreen>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QUuid>
#include <algorithm>
#include <algorithm>
#include <iostream>

int runWallpaperPlaybackTest(QApplication& app);

int main(int argc, char** argv)
{
    WebSurface::registerScheme();
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    app.setStyle("Fusion");
    if (app.arguments().contains("--playback") || app.arguments().contains("--foreground-probe"))
        return runWallpaperPlaybackTest(app);
    QTemporaryDir data;
    QFile settings(data.filePath("settings.json"));
    if (!settings.open(QIODevice::WriteOnly)) return 1;
    settings.write(R"({"lightTheme":true,"widgets":[{"id":"io.muse.now-playing"}]})");
    settings.close();
    const auto output = app.arguments().at(2);
    QDir().mkpath(output);
    AppOptions options;
    options.dataDirectory = data.path();
    options.audioFile = app.arguments().at(1);
    options.preview = true;
#ifdef Q_OS_WIN
    const auto temporaryKey = "muse-login-test-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    QSettings userSoftware("HKEY_CURRENT_USER\\Software", QSettings::NativeFormat);
    options.loginRegistryRoot = "HKEY_CURRENT_USER\\Software\\" + temporaryKey;
    options.loginProfile = data.path();
    QSettings startup(options.loginRegistryRoot + "\\Microsoft\\Windows\\CurrentVersion\\Run", QSettings::NativeFormat);
    QSettings approval(options.loginRegistryRoot + "\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run", QSettings::NativeFormat);
    startup.setValue("Unrelated", "leave this entry alone");
#endif
    QPointer<WebSurface> hub, widget;
    QPointer<WidgetToolbar> toolbar;
    QPointer<QMenu> menu;
    QList<QAction*> actions;
    int phase = 0, failures = 0;
    bool pending = false;
    QTimer timer;
    QElapsedTimer elapsed;
    elapsed.start();
    const auto check = [&](bool condition, const char* label) {
        std::cout << (condition ? "PASS " : "FAIL ") << label << '\n';
        if (!condition) ++failures;
    };
    const auto capture = [&](QWidget* window, const QString& name) {
        const auto snapshot = window->grab();
        check(snapshot.save(output + '/' + name + ".png"), "actual popup screenshot saved");
        check(snapshot.toImage().pixelColor(0, 0).alpha() == 0, "popup corner is truly transparent");
    };
    const auto state = [&] {
        QFile saved(data.filePath("settings.json"));
        if (!saved.open(QIODevice::ReadOnly)) return QJsonObject();
        return QJsonDocument::fromJson(saved.readAll()).object();
    };
    const auto probe = [&](const QString& script, std::function<void(bool)> result) {
        pending = true;
        hub->evaluate(script, [&, result = std::move(result)](const QVariant& value) {
            pending = false;
            result(value.toBool());
        });
    };
    const auto key = [&](int code) {
        QKeyEvent event(QEvent::KeyPress, code, Qt::NoModifier);
        QApplication::sendEvent(menu, &event);
    };
    QObject::connect(&timer, &QTimer::timeout, &app, [&] {
        if (elapsed.elapsed() > 16000) { check(false, "menu test timeout"); app.exit(1); return; }
        if (pending) return;
        if (phase == 0) {
            for (auto* window : QApplication::topLevelWidgets()) {
                if (auto* surface = dynamic_cast<WebSurface*>(window)) {
                    if (surface->objectName() == "muse-hub") hub = surface;
                    else if (surface->windowType() == Qt::Tool) widget = surface;
                }
                if (auto* candidate = dynamic_cast<WidgetToolbar*>(window)) toolbar = candidate;
                if (auto* candidate = dynamic_cast<QMenu*>(window); candidate && candidate->actions().size() >= 4) menu = candidate;
            }
            if (!hub || !widget || !toolbar || !menu || elapsed.elapsed() < 1800) return;
            if (toolbar->target() != widget && widget->toolbarRequested) widget->toolbarRequested();
            if (toolbar->target() != widget) return;
            for (auto* action : menu->actions()) if (!action->isSeparator()) actions.append(action);
            if (actions.size() != 5 || !menu->findChild<QAction*>("muse-tray-pause")) {
                check(false, "tray offers a wallpaper pause action"); app.exit(1); return;
            }
            check(std::all_of(actions.begin(), actions.end(), [](auto* action) { return !action->icon().isNull(); }), "tray actions have line icons");
            check(menu->font().pixelSize() == 13, "tray uses compact explicit UI font");
            check(menu->testAttribute(Qt::WA_TranslucentBackground) && menu->property("lightTheme").toBool(), "tray has themed rounded translucent surface");
            const auto buttons = toolbar->findChildren<QToolButton*>();
            check(buttons.size() == 3 && std::all_of(buttons.begin(), buttons.end(), [](auto* button) {
                return button->text().isEmpty() && !button->icon().isNull() && !button->accessibleName().isEmpty();
            }), "widget toolbar has three accessible icon-only actions");
            check(toolbar->width() <= 144 && toolbar->height() <= 54, "widget toolbar is compact");
            check(toolbar->testAttribute(Qt::WA_TranslucentBackground), "widget toolbar has transparent rounded corners");
            check(buttons.first()->isCheckable() && buttons.first()->isChecked(), "pin icon exposes current topmost state");
            const auto area = widget->screen()->availableGeometry();
            widget->move(area.topLeft());
            toolbar->reposition();
            check(area.contains(toolbar->frameGeometry()), "widget toolbar remains within work area at screen edge");
            capture(toolbar, "widget-light-pinned");
            menu->popup(area.center());
            phase = 1;
        } else if (phase == 1) {
            capture(menu, "tray-light");
            menu->setActiveAction(actions[0]);
            key(Qt::Key_Down);
            check(menu->activeAction() == actions[1], "tray supports keyboard selection");
            capture(menu, "tray-light-selected");
            key(Qt::Key_Escape);
            check(!menu->isVisible(), "tray dismisses with Escape");
            toolbar->findChildren<QToolButton*>().first()->click();
            phase = 2;
        } else if (phase == 2) {
            check(!widget->windowFlags().testFlag(Qt::WindowStaysOnTopHint), "pin action changes actual widget window flags");
            check(!state().value("widgetTopmost").toObject().value("io.muse.now-playing").toBool(true), "pin action persists native state");
            check(!toolbar->findChildren<QToolButton*>().first()->isChecked(), "pin icon follows unpinned state");
            capture(toolbar, "widget-light-unpinned");
            toolbar->findChildren<QToolButton*>().first()->click();
            check(widget->windowFlags().testFlag(Qt::WindowStaysOnTopHint), "pin action restores actual topmost state");
            toolbar->findChildren<QToolButton*>().first()->click();
            auto* close = toolbar->findChildren<QToolButton*>().at(2);
            close->setDown(true);
            capture(toolbar, "widget-close-pressed");
            close->setDown(false);
            toolbar->findChildren<QToolButton*>().at(1)->click();
            phase = 3;
        } else if (phase == 3) {
            probe("!document.querySelector('#settings').hidden && !document.querySelector('#widget-toggle').hidden", [&](bool ready) {
                if (!ready) return;
                check(!toolbar->isVisible(), "widget settings action opens real settings and dismisses toolbar");
                hub->hide();
                actions[0]->trigger();
                check(hub->isVisible(), "tray open action raises real Hub");
                menu->popup(widget->screen()->availableGeometry().center());
                menu->setActiveAction(actions[1]);
                key(Qt::Key_Return);
                check(!menu->isVisible(), "keyboard activation dismisses tray menu");
                phase = 4;
            });
        } else if (phase == 4) {
            probe("!document.querySelector('#app-settings').hidden", [&](bool ready) {
                if (!ready) return;
                check(true, "tray settings action opens real application settings");
#ifdef Q_OS_WIN
                phase = 8;
#else
                actions[2]->trigger();
                phase = 5;
#endif
            });
        }
#ifdef Q_OS_WIN
        else if (phase == 8) {
            probe("(() => { const x=document.querySelector('#login-startup'); if (!x || x.disabled || x.checked) return false; x.click(); return true; })()", [&](bool ready) {
                check(ready, "login startup defaults off in real Hub");
                phase = 9;
            });
        } else if (phase == 9) {
            probe("!document.querySelector('#login-startup').disabled && document.querySelector('#login-startup').checked", [&](bool ready) {
                if (!ready) return;
                const auto expected = '\"' + QDir::toNativeSeparators(app.applicationFilePath()) + "\" --login-start --data-dir \"" + data.path() + '"';
                check(startup.value("Italink.muse") == expected, "Hub registers the quoted login command in the isolated current-user registry key");
                approval.setValue("Italink.muse", QByteArray::fromHex("030000000000000000000000"));
                actions[1]->trigger();
                phase = 11;
            });
        } else if (phase == 11) {
            probe("document.querySelector('#login-startup-status').textContent.includes('Windows 禁用')", [&](bool ready) {
                if (!ready) return;
                check(true, "Hub distinguishes registration from Windows disabling startup");
                hub->evaluate("document.querySelector('#login-startup').click()");
                phase = 10;
            });
        } else if (phase == 10) {
            probe("!document.querySelector('#login-startup').disabled && !document.querySelector('#login-startup').checked", [&](bool ready) {
                if (!ready) return;
                check(!startup.contains("Italink.muse") && startup.value("Unrelated") == "leave this entry alone" &&
                      approval.value("Italink.muse").toByteArray().startsWith(char(3)),
                      "turning login off removes only the muse registration");
                actions[2]->trigger();
                phase = 5;
            });
        }
#endif
        else if (phase == 5) {
            probe("document.documentElement.dataset.theme === 'dark'", [&](bool ready) {
                if (!ready) return;
                check(menu->property("lightTheme").isValid() && !menu->property("lightTheme").toBool(), "tray theme follows real application theme");
                check(actions[2]->text() == "浅色主题", "tray theme label reflects next action");
                widget->toolbarRequested();
                check(toolbar->property("lightTheme").isValid() && !toolbar->property("lightTheme").toBool(), "widget toolbar follows real application theme");
                capture(toolbar, "widget-dark");
                menu->popup(widget->screen()->availableGeometry().center());
                phase = 6;
            });
        } else if (phase == 6) {
            menu->setActiveAction(actions.last());
            capture(menu, "tray-dark-selected");
            key(Qt::Key_Escape);
            toolbar->findChildren<QToolButton*>().at(2)->click();
            phase = 7;
        } else if (phase == 7) {
            if (widget) return;
            check(!toolbar->isVisible() && state().value("widgets").toArray().isEmpty(), "close action removes real widget and persists disabled state");
            std::cout << "DevicePixelRatio=" << hub->devicePixelRatioF() << '\n';
            timer.stop();
            actions.last()->trigger();
        }
    });
    timer.start(180);
    const int result = runMuse(options);
#ifdef Q_OS_WIN
    userSoftware.remove(temporaryKey);
#endif
    return failures ? 1 : result;
}
