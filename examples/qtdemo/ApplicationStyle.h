#pragma once
#include <QApplication>
#include <QFontDatabase>

inline void configureDemoApplication(QApplication &app)
{
    app.setApplicationName("muse");
    const auto fonts = qEnvironmentVariable("WINDIR", "C:/Windows") + "/Fonts/";
    QFontDatabase::addApplicationFont(fonts + "msyh.ttc");
    app.setFont(QFont("Microsoft YaHei UI", 10));
    app.setStyleSheet(
        "QWidget{background:#0d151e;color:#e4edf4;} QLabel{background:transparent;}"
        "QPushButton,QComboBox,QSpinBox,QDoubleSpinBox{background:#1c2c39;border:1px solid "
        "#354c5d;border-radius:4px;padding:6px;}"
        "QTabBar::tab{background:#14212b;color:#becfda;border:1px solid #354c5d;padding:6px 12px;}"
        "QTabBar::tab:selected{background:#1c2c39;color:#e4edf4;border-bottom:2px solid #70dcc4;}"
        "QPushButton:hover{border-color:#70dcc4;} QPushButton:disabled{color:#5b6e7b;}"
        "QCheckBox::indicator{width:14px;height:14px;border:1px solid #5d7787;border-radius:3px;}"
        "QCheckBox::indicator:checked{background:#70dcc4;}");
}
