#include "ExampleWidget.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QFontDatabase>
#include <QTimer>
#include <algorithm>

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("SpectrumEngine");
    const auto fonts = qEnvironmentVariable("WINDIR", "C:/Windows") + "/Fonts/";
    QFontDatabase::addApplicationFont(fonts + "msyh.ttc"); app.setFont(QFont("Microsoft YaHei UI", 10));
    app.setStyleSheet("QWidget{background:#0d151e;color:#e4edf4;} QLabel{background:transparent;}"
        "QPushButton,QComboBox,QDoubleSpinBox{background:#1c2c39;border:1px solid #354c5d;border-radius:4px;padding:6px;}"
        "QPushButton:hover{border-color:#70dcc4;} QPushButton:disabled{color:#5b6e7b;}"
        "QCheckBox::indicator{width:14px;height:14px;border:1px solid #5d7787;border-radius:3px;}"
        "QCheckBox::indicator:checked{background:#70dcc4;}");
    QCommandLineParser parser; parser.addHelpOption();
    parser.addOption({"file", "Open an audio file", "path"});
    parser.addOption({"output-device", "Capture a render endpoint; omitted follows the default", "id"});
    parser.addOption({"silent", "Analyse files without sound playback"});
    parser.addOption({"snapshot", "Save a live screenshot and JSON after three seconds", "path"});
    parser.addOption({"quit-after", "Exit after a number of milliseconds", "ms"});
    parser.process(app);
    ExampleWidget window;
    if (parser.isSet("output-device")) window.selectOutput(parser.value("output-device"));
    if (parser.isSet("silent")) window.setSilent(true);
    if (parser.isSet("file")) window.openFile(parser.value("file"));
    window.show();
    bool saved = true;
    if (parser.isSet("snapshot")) QTimer::singleShot(3000, &window, [&] { saved = window.saveSnapshot(parser.value("snapshot")); });
    if (parser.isSet("quit-after")) QTimer::singleShot(std::max(100, parser.value("quit-after").toInt()), &app, &QApplication::quit);
    const int result = app.exec();
    return saved ? result : 2;
}
