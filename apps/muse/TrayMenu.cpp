#include "TrayMenu.h"
#include "PopupStyle.h"
#include <QAction>
#include <QPainter>

TrayMenu::TrayMenu()
{
    setObjectName("muse-tray-menu");
    setAccessibleName("muse 托盘菜单");
    setWindowFlag(Qt::FramelessWindowHint);
    setWindowFlag(Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setFont(PopupStyle::font());
    setMinimumWidth(192);
    entries[0] = addAction("打开 muse", this, [this] { if (openRequested) openRequested(); });
    entries[1] = addAction("muse 设置", this, [this] { if (settingsRequested) settingsRequested(); });
    entries[2] = addAction("深色主题", this, [this] { if (themeRequested) themeRequested(); });
    entries[3] = addAction("暂停壁纸", this, [this] { if (pauseRequested) pauseRequested(); });
    addSeparator();
    entries[4] = addAction("退出", this, [this] { if (exitRequested) exitRequested(); });
    const std::array names{"muse-tray-open", "muse-tray-settings", "muse-tray-theme", "muse-tray-pause", "muse-tray-exit"};
    for (size_t i = 0; i < entries.size(); ++i) entries[i]->setObjectName(names[i]);
    setTheme(true);
}

void TrayMenu::setTheme(bool useLight)
{
    light = useLight;
    setProperty("lightTheme", light);
    const std::array symbols{PopupStyle::Symbol::Open, PopupStyle::Symbol::Settings,
        light ? PopupStyle::Symbol::Moon : PopupStyle::Symbol::Sun,
        PopupStyle::Symbol::Pause, PopupStyle::Symbol::Exit};
    for (size_t i = 0; i < entries.size(); ++i)
        entries[i]->setIcon(i == 3 ? playbackIcon() : PopupStyle::icon(symbols[i], light));
    entries[2]->setText(light ? "深色主题" : "浅色主题");
    setStyleSheet(
        "QMenu#muse-tray-menu { background:transparent; border:none; padding:9px; }"
        "QMenu#muse-tray-menu::item { padding:8px 20px 8px 28px; border-radius:6px; }"
        "QMenu#muse-tray-menu::separator { height:1px; margin:5px 8px; }");
    update();
}

void TrayMenu::setPauseReason(WallpaperPlayback::Pause reason)
{
    if (pause == reason) return;
    pause = reason;
    entries[3]->setText(reason == WallpaperPlayback::Pause::Manual ? "恢复壁纸（手动暂停）" :
        reason == WallpaperPlayback::Pause::Fullscreen ? "恢复壁纸（全屏自动暂停）" : "暂停壁纸");
    entries[3]->setIcon(playbackIcon());
}

QIcon TrayMenu::playbackIcon() const
{
    return PopupStyle::icon(pause == WallpaperPlayback::Pause::None ?
        PopupStyle::Symbol::Pause : PopupStyle::Symbol::Play, light);
}

void TrayMenu::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    PopupStyle::paintPanel(painter, rect(), light);
    painter.setFont(font());
    for (auto* action : actions()) {
        if (!action->isVisible()) continue;
        const auto bounds = actionGeometry(action);
        if (action->isSeparator()) {
            painter.setPen(QColor(light ? "#e6edf4" : "#2b3b4c"));
            painter.drawLine(bounds.left() + 8, bounds.center().y(), bounds.right() - 8, bounds.center().y());
            continue;
        }
        const bool selected = action == activeAction() && action->isEnabled();
        const bool danger = action == entries.back();
        if (selected) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(danger ? (light ? "#fff0f2" : "#432b39") : (light ? "#e7f8fb" : "#203e4c")));
            painter.drawRoundedRect(bounds, 6, 6);
        }
        action->icon().paint(&painter, QRect(bounds.left() + 10, bounds.center().y() - 8, 16, 16), Qt::AlignCenter,
            !action->isEnabled() ? QIcon::Disabled : selected ? QIcon::Active : QIcon::Normal);
        auto itemFont = font();
        itemFont.setBold(action == entries.front());
        painter.setFont(itemFont);
        painter.setPen(QColor(!action->isEnabled() ? (light ? "#9ca9ba" : "#71869e") :
            selected && danger ? (light ? "#c43545" : "#ff8c9a") :
            selected ? (light ? "#00748a" : "#5ce1f2") : (light ? "#182230" : "#eaf1f8")));
        painter.drawText(bounds.adjusted(38, 0, -12, 0), Qt::AlignVCenter | Qt::AlignLeft, action->text());
    }
}
