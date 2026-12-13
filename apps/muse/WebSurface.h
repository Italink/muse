#pragma once

#include <QImage>
#include <QMetaObject>
#include <QPointer>
#include <QPixmap>
#include <QUrl>
#include <QWidget>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <json.hpp>

class QQuickWidget;
class QWebEngineView;
class QWebEngineProfile;
class WidgetEditFrame;

class WebBridge final : public QObject {
    Q_OBJECT
public:
    explicit WebBridge(QObject* parent = nullptr) : QObject(parent) {}
    std::function<void(const nlohmann::json&)> receive;
    std::function<void(const QString&)> resourceWarning;
    std::function<void()> drag, toolbar;
    Q_INVOKABLE void postMessage(const QString& text);
    Q_INVOKABLE void reportResourceWarning(const QString& detail);
    Q_INVOKABLE void startDrag();
    Q_INVOKABLE void toggleToolbar();
signals:
    void message(const QString& text);
};

class WebSurface final : public QWidget {
public:
    enum class Role { Hub, Wallpaper, Widget };
    WebSurface(const QString& root, const QString& host, const QString& entry, Role role,
               bool initialLight = false, bool offscreen = false);
    ~WebSurface() override;
    static void registerScheme();
    void setSurfaceBackground(const QColor& color);
    void post(const nlohmann::json& message);
    void postJson(const std::string& text);
    void evaluate(const QString& script, std::function<void(const QVariant&)> result = {});
    void retire();
    void stopLoading();
    void setOffscreenSize(const QSize& targetSize);
    void beginOfflineFrame();
    void armFrameCapture();
    QImage captureImage(const QSize& targetSize);
    void ensureFrameSwapAttached();
    std::uint64_t frameSwapCount() const { return swapCount; }
    void setWallpaperPaused(bool paused);
    void setWidgetEditing(bool enabled);
    bool widgetEditing() const { return editing; }
    void setWidgetRenderPadding(int padding);
    QRect widgetContentRect() const;
    QWebEngineView* browser() const { return view; }
    bool isLoaded() const { return loaded; }
    bool isPageReady() const { return pageReady; }
    bool supportsFrameClock() const { return frameClockCapable; }
    bool supportsParallelSlice() const { return parallelSliceCapable; }
    bool hasFailed() const { return loadFailed || processCrashed; }
    const std::string& failureReason() const { return lastFailure; }
    const std::vector<std::string>& blockedResources() const { return blockedUrls; }
    static nlohmann::json frameMessage(double timestamp, double delta, std::string_view mode = "realtime",
                                       std::optional<std::uint64_t> frameIndex = std::nullopt,
                                       bool warmup = false);
    void sendFrame(double timestamp, double delta);
    void sendOfflineFrame(std::uint64_t frameIndex, double timestamp, double delta, bool warmup = false);
    nlohmann::json diagnostics() const;
    std::function<void(const nlohmann::json&)> receive;
    std::function<void(std::uint64_t)> frameDone;
    std::function<void(std::uint64_t)> frameSwapped;
    std::function<void(bool)> loadCompleted;
    std::function<void(const QString&)> resourceBlocked;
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
    QPointer<QQuickWidget> quickWidget;
    QMetaObject::Connection quickWindowConn;
    QMetaObject::Connection quickAfterRenderConn;
    QMetaObject::Connection quickSceneInvalidatedConn;
    QMetaObject::Connection quickSceneChangedConn;
    std::uint64_t swapCount = 0;
    std::uint64_t captureGeneration = 0;
    std::uint64_t dirtyDispatchGen = 0;
    bool swapNotifyPending = false;
    bool capturingFramebuffer = false;
    bool captureArmed = false;
    bool renderControlAttached = false;
    bool dirtySinceDispatch = false;
    bool rhiCaptureArmedForPass = false;
    struct RhiReadbackState;
    std::unique_ptr<RhiReadbackState> rhiCapture;
    void flushPendingReadback();
    void pumpRenderTimer();
    Role role;
    QPixmap pausedFrame;
    WidgetEditFrame* editFrame = nullptr;
    bool editing = false;
    bool offscreenMode = false;
    int renderPadding = 0;
    bool retired = false, loaded = false, pageReady = false, frameClockCapable = false, parallelSliceCapable = false;
    bool loadFailed = false, processCrashed = false;
    std::string lastFailure;
    std::vector<std::string> blockedUrls;
    std::shared_ptr<std::atomic<bool>> aliveFlag = std::make_shared<std::atomic<bool>>(true);
};
