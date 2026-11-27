#include "App.h"
#include "WebSurface.h"
#include "WidgetToolbar.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <QTimer>
#include <iostream>

int main(int argc, char** argv)
{
    WebSurface::registerScheme();
    QApplication app(argc,argv);
    app.setQuitOnLastWindowClosed(false);
    QTemporaryDir data;
    QFile file(data.filePath("settings.json"));
    if (!file.open(QIODevice::WriteOnly)) return 1;
    file.write(R"({"widgets":[{"id":"io.muse.now-playing"}],"widgetTopmost":{"io.muse.now-playing":false},"windows":{"io.muse.now-playing":{"x":200,"y":200}},"widgetValues":{"io.muse.now-playing":{"windowWidth":368,"windowHeight":122,"padding":11,"spectrumGain":1.25,"showLyrics":true,"showCover":true}}})");
    file.close();
    const auto output = app.arguments().at(2);
    QDir().mkpath(output);
    AppOptions options;
    options.dataDirectory = data.path(); options.preview = true; options.audioFile = app.arguments().at(1);
    QPointer<WebSurface> hub, widget;
    QPointer<WidgetToolbar> toolbar;
    int phase = 0, failures = 0;
    bool pending = false;
    QTimer timer;
    QElapsedTimer elapsed;
    elapsed.start();
    const auto check = [&](bool value, const char* label) {
        std::cout << (value ? "PASS " : "FAIL ") << label << '\n'; if (!value) ++failures;
    };
    const auto setting = [&](const char* key, const nlohmann::json& value) {
        const nlohmann::json message{{"type","widgetSetting"},{"id","io.muse.now-playing"},{"key",key},{"value",value}};
        hub->evaluate("muse.postMessage(" + QString::fromStdString(message.dump()) + ")");
    };
    const auto capture = [&](const char* name) {
        const auto image = widget->grab().toImage();
        check(image.save(output + '/' + name + ".png"), "actual native widget screenshot saved");
        check(image.pixelColor(0,0).alpha() == 0, "native widget corner remains alpha transparent");
        return image;
    };
    QObject::connect(&timer,&QTimer::timeout,&app,[&] {
        if (elapsed.elapsed() > 16000) { check(false,"widget Host test timed out"); app.exit(1); return; }
        if (pending) return;
        for (auto* window : QApplication::topLevelWidgets()) {
            if (auto* view = dynamic_cast<WebSurface*>(window)) {
                if (view->objectName() == "muse-hub") hub = view;
                else if (view->windowType() == Qt::Tool && view->isVisible()) widget = view;
            }
            if (auto* view = dynamic_cast<WidgetToolbar*>(window)) toolbar = view;
        }
        if (phase == 6 && (!widget || !widget->isVisible())) {
            check(true,"widget closes after resized dimensions saved");
            hub->evaluate("muse.postMessage({type:'widget',id:'io.muse.now-playing',enabled:true})");
            widget = nullptr; phase = 7; return;
        }
        if (!hub || !widget || !toolbar || elapsed.elapsed() < 1500) return;
        if (phase == 0) {
            pending = true;
            widget->evaluate("window.museWidgetStats?.frames > 0 && settings.padding===11 && settings.spectrumGain===1.25",[&](const QVariant& value) {
                pending = false; if (!value.toBool()) return;
                check(widget->widgetContentRect().size() == QSize(368,122),"old logical content dimensions restored under stable ID");
                check(widget->mapToGlobal(widget->widgetContentRect().topLeft()) == QPoint(200,200),"content position restored independently of transparent overflow");
                check(!widget->windowFlags().testFlag(Qt::WindowStaysOnTopHint),"old topmost state restored");
                check(widget->testAttribute(Qt::WA_TranslucentBackground),"native alpha transparency configured");
                check(!widget->windowFlags().testFlag(Qt::WindowTransparentForInput),"existing non-click-through interaction retained");
                capture("linear-legacy");
                setting("spectrumLayout","radial"); phase = 1;
            });
        } else if (phase == 1 && widget->widgetContentRect().size() == QSize(300,300)) {
            pending = true;
            widget->evaluate("window.museWidgetGeometry?.layout==='radial'",[&](const QVariant& value) {
                pending = false; if (!value.toBool()) return;
                check(true,"layout selection resizes actual Qt window");
                const auto image = capture("radial-default");
                check(image.pixelColor(image.width()/2,image.height()/2).alpha() == 0,"actual radial center remains transparent");
                setting("ringWindowWidth",400); setting("ringWindowHeight",320); phase = 2;
            });
        } else if (phase == 2 && widget->widgetContentRect().size() == QSize(400,320)) {
            check(true,"radial profile dimensions affect native window");
            setting("spectrumLayout","linear"); phase = 3;
        } else if (phase == 3 && widget->widgetContentRect().size() == QSize(368,122)) {
            check(true,"returning to linear restores independent dimensions");
            check(widget->mapToGlobal(widget->widgetContentRect().topLeft()) == QPoint(200,200),"layout round trip does not drift the saved position");
            setting("windowWidth",520); setting("windowHeight",144); phase = 4;
        } else if (phase == 4 && widget->widgetContentRect().size() == QSize(520,144)) {
            check(true,"linear profile remains independently adjustable");
            setting("spectrumLayout","radial"); phase = 5;
        } else if (phase == 5 && widget->widgetContentRect().size() == QSize(400,320)) {
            check(true,"returning to radial restores adjusted dimensions");
            QFile saved(data.filePath("settings.json"));
            check(saved.open(QIODevice::ReadOnly),"persisted state readable");
            const auto state = nlohmann::json::parse(saved.readAll().toStdString());
            saved.close();
            const auto& current = state["widgetValues"]["io.muse.now-playing"];
            check(current["windowWidth"] == 520 && current["ringWindowWidth"] == 400 && current["padding"] == 11,
                "both size profiles and compatible old values persisted");
            check(!current.contains("showLyrics") && !current.contains("showCover"),"obsolete media values excluded from active settings");
            QMouseEvent event(QEvent::MouseButtonDblClick,QPointF(20,20),QPointF(widget->mapToGlobal(QPoint(20,20))),
                Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(widget,&event);
            check(toolbar->isVisible() && toolbar->target() == widget,"double-click still opens actual Host toolbar");
            check(widget->property("museEditing").toBool(),"double-click also enters widget editing mode");
            auto* frame = widget->findChild<QWidget*>("muse-widget-edit-frame");
            check(frame && frame->isVisible(),"editing frame exposes resize edges");
            const auto editing = capture("radial-editing");
            const auto background = editing.pixelColor(editing.width()/2,editing.height()/2);
            check(background.alpha() > 0 && background.alpha() < 160 && background.lightness() > 200,
                "editing mode has a translucent light background");
            if (!frame) { timer.stop(); app.exit(1); return; }
            const QPoint local(frame->width()-6,frame->height()-6), delta(40,30);
            const QPointF global = frame->mapToGlobal(local);
            QMouseEvent press(QEvent::MouseButtonPress,QPointF(local),global,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
            QMouseEvent move(QEvent::MouseMove,QPointF(local+delta),global+delta,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QMouseEvent release(QEvent::MouseButtonRelease,QPointF(local+delta),global+delta,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(frame,&press); QApplication::sendEvent(frame,&move); QApplication::sendEvent(frame,&release);
            check(widget->widgetContentRect().size() == QSize(440,350),"dragging resize corner changes the real Qt window");
            QFile resized(data.filePath("settings.json"));
            check(resized.open(QIODevice::ReadOnly),"resized state readable");
            const auto updated = nlohmann::json::parse(resized.readAll().toStdString());
            resized.close();
            const auto& dimensions = updated["widgetValues"]["io.muse.now-playing"];
            check(dimensions["ringWindowWidth"] == 440 && dimensions["ringWindowHeight"] == 350,
                "edge resize persists current radial profile dimensions");
            check(dimensions["windowWidth"] == 520 && dimensions["windowHeight"] == 144,
                "edge resize leaves the other layout profile unchanged");
            QApplication::sendEvent(widget,&event);
            check(!widget->property("museEditing").toBool() && !frame->isVisible(),"second double-click exits editing mode");
            const auto transparent = capture("radial-editing-exited");
            check(transparent.pixelColor(transparent.width()/2,transparent.height()/2).alpha() == 0,
                "leaving editing restores actual transparent center");
            hub->evaluate("muse.postMessage({type:'widget',id:'io.muse.now-playing',enabled:false})");
            phase = 6;
        } else if (phase == 7 && widget->isVisible() && widget->widgetContentRect().size() == QSize(440,350)) {
            check(true,"reopening restores persisted resized dimensions");
            check(!widget->widgetEditing(),"reopened widget starts transparent rather than in editing mode");
            hub->hide();
            check(widget->isVisible(),"closing Hub does not hide widget");
            timer.stop(); app.exit(failures ? 1 : 0);
        }
    });
    timer.start(150);
    return runMuse(options);
}
