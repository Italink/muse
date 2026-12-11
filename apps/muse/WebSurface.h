#pragma once

#include <QPointer>
#include <QPixmap>
#include <QUrl>
#include <QWidget>
#include <functional>
#include <json.hpp>

class QWebEngineView;
class QWebEngineProfile;
class WidgetEditFrame;

class WebBridge final : public QObject {
    Q_OBJECT
public:
    explicit WebBridge(QObject* parent = nullptr) : QObject(parent) {}
    std::function<void(const nlohmann::json&)> receive;
    std::function<void()> drag, toolbar;
    Q_INVOKABLE void postMessage(const QString& text);
    Q_INVOKABLE void startDrag();
    Q_INVOKABLE void toggleToolbar();
signals:
    void message(const QString& text);
};

class WebSurface final : public QWidget {
public:
    enum class Role { Hub, Wallpaper, Widget };
    WebSurface(const QString& root, const QString& host, const QString& entry, Role role, bool initialLight = false);
    ~WebSurface() override;
    static void registerScheme();
    void setSurfaceBackground(const QColor& color);
    void post(const nlohmann::json& message);
    void postJson(const std::string& text);
    void evaluate(const QString& script, std::function<void(const QVariant&)> result = {});
    void retire();
    void setWallpaperPaused(bool paused);
    void setWidgetEditing(bool enabled);
    bool widgetEditing() const { return editing; }
    void setWidgetRenderPadding(int padding);
    QRect widgetContentRect() const;
    QWebEngineView* browser() const { return view; }
    nlohmann::json diagnostics() const;
    std::function<void(const nlohmann::json&)> receive;
    std::function<void()> failed, closing, geometryChanged, toolbarRequested, resizedByUser;
protected:
    void paintEvent(QPaintEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* target, QEvent* event) override;
private:
    nlohmann::json pageErrors = nlohmann::json::array();
    QWebEngineProfile* profile;
    QWebEngineView* view;
    WebBridge* bridge;
    Role role;
    QPixmap pausedFrame;
    WidgetEditFrame* editFrame = nullptr;
    bool editing = false;
    int renderPadding = 0;
    bool retired = false, loaded = false;
};
