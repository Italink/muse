#include "WidgetEditFrame.h"
#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QDir>
#include <QImage>
#include <iostream>

int main(int argc, char** argv)
{
    QApplication app(argc,argv);
    QWidget owner;
    owner.setWindowFlags(Qt::Tool | Qt::FramelessWindowHint);
    owner.setMinimumSize(180,64); owner.setMaximumSize(640,600); owner.setSizeIncrement(2,2);
    owner.setGeometry(200,200,400,240); owner.show();
    WidgetEditFrame frame(&owner);
    frame.show();
    int failures = 0, finished = 0;
    frame.finished = [&] {++finished;};
    const auto check = [&](bool passed, const char* label) {
        std::cout << (passed ? "PASS " : "FAIL ") << label << '\n'; if (!passed) ++failures;
    };
    const auto drag = [&](QPoint local, QPoint delta) {
        frame.setGeometry(owner.rect());
        const QPointF global = frame.mapToGlobal(local);
        QMouseEvent press(QEvent::MouseButtonPress,QPointF(local),global,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent move(QEvent::MouseMove,QPointF(local+delta),global+delta,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease,QPointF(local+delta),global+delta,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(&frame,&press); QApplication::sendEvent(&frame,&move); QApplication::sendEvent(&frame,&release);
    };
    for (int y=-1;y<=1;y++) for (int x=-1;x<=1;x++) {
        if (!x && !y) continue;
        owner.setGeometry(200,200,400,240);
        const auto before = finished;
        drag(QPoint(x<0 ? 4 : x>0 ? 395 : 200,y<0 ? 4 : y>0 ? 235 : 120),QPoint(x*20,y*16));
        check(owner.size() == QSize(400+(x?20:0),240+(y?16:0)),"edge or corner adjusts only selected axes");
        check(owner.geometry().topLeft() == QPoint(200-(x<0?20:0),200-(y<0?16:0)),"opposite edge stays anchored");
        check(finished == before+1,"one drag commits exactly once");
    }
    owner.setGeometry(200,200,400,240);
    drag(QPoint(395,235),QPoint(1000,1000));
    check(owner.size() == QSize(640,600),"maximum content height is 600 logical pixels");
    drag(QPoint(635,595),QPoint(-1000,-1000));
    check(owner.size() == QSize(180,64),"minimum dimensions enforced");
    owner.setGeometry(200,200,400,240); owner.setSizeIncrement(7,5);
    drag(QPoint(395,235),QPoint(23,23));
    check((owner.width()-180)%7 == 0 && (owner.height()-64)%5 == 0,"dimensions snap to Manifest step from minimum");
    const auto before = owner.geometry();
    const auto count = finished;
    drag(QPoint(100,100),QPoint(20,20));
    check(owner.geometry() == before && finished == count,"center is not a resize handle");
    owner.setMinimumSize(290,174); owner.setMaximumSize(750,710); owner.setSizeIncrement(2,2);
    owner.setGeometry(145,145,510,350);
    frame.setGeometry(owner.rect().adjusted(55,55,-55,-55));
    const QPoint local(frame.width()-5,frame.height()-5);
    const QPointF global = frame.mapToGlobal(local);
    QMouseEvent press(QEvent::MouseButtonPress,QPointF(local),global,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent move(QEvent::MouseMove,QPointF(local+QPoint(40,30)),global+QPoint(40,30),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease,QPointF(local+QPoint(40,30)),global+QPoint(40,30),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(&frame,&press); QApplication::sendEvent(&frame,&move); QApplication::sendEvent(&frame,&release);
    check(owner.size()-QSize(110,110) == QSize(440,270),"inset resize frame changes content size without saving overflow");
    check(owner.pos()+QPoint(55,55) == QPoint(200,200),"inset corner resize preserves content origin");
    QImage overlay(640,480,QImage::Format_ARGB32_Premultiplied); overlay.fill(Qt::transparent);
    const QRect content(55,55,530,370);
    {
        QPainter painter(&overlay);
        WidgetEditFrame::paintBackground(painter,content);
    }
    const auto center = overlay.pixelColor(320,240);
    check(center.alpha()>0 && center.alpha()<=12 && center.lightness()>200,"editing fill stays light but below five percent opacity");
    check(overlay.pixelColor(10,10).alpha()==0,"glow overflow is never covered by the editing backdrop");
    check(overlay.pixelColor(content.left()+1,content.top()+1).alpha()>0,
        "editing backdrop has square corners rather than a rounded cutout");
    frame.resize(content.size());
    {
        QPainter painter(&overlay);
        frame.render(&painter,content.topLeft(),QRegion(),QWidget::DrawChildren);
    }
    bool joined = true, aligned = true;
    for (int y : {0,1}) for (int x : {0,1}) {
        const auto cx = x ? content.right() : content.left(), cy = y ? content.bottom() : content.top();
        const auto dx = x ? -1 : 1, dy = y ? -1 : 1;
        joined &= overlay.pixelColor(cx,cy).alpha()>120
            && overlay.pixelColor(cx+dx*7,cy).alpha()>120
            && overlay.pixelColor(cx,cy+dy*7).alpha()>120;
        aligned &= overlay.pixelColor(cx+dx*7,cy+dy*2).alpha()<=12
            && overlay.pixelColor(cx+dx*2,cy+dy*7).alpha()<=12;
    }
    check(joined,"four corner handles form continuous L shapes on the rectangular outline");
    check(aligned,"corner handles are not inset inside the frame");
    const auto index = app.arguments().indexOf("--snapshot");
    if (index>0 && index+1<app.arguments().size()) {
        QDir directory(app.arguments().at(index+1)); directory.mkpath(".");
        check(overlay.save(directory.filePath("edit-frame-transparent.png")),"offscreen transparent frame snapshot saved");
        for (const auto& entry : {std::pair{"dark",QColor("#10151f")},std::pair{"light",QColor("#e8edf3")}}) {
            QImage image(overlay.size(),QImage::Format_ARGB32_Premultiplied); image.fill(entry.second);
            { QPainter painter(&image); painter.drawImage(0,0,overlay); }
            check(image.save(directory.filePath(QString("edit-frame-%1.png").arg(entry.first))),"offscreen desktop contrast snapshot saved");
        }
    }
    return failures ? 1 : 0;
}
