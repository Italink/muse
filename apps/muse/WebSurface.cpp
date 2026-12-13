#include "WebSurface.h"
#include "WidgetEditFrame.h"
#include <QPainter>

#include <QApplication>
#include <QBuffer>
#include <QCloseEvent>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMetaObject>
#include <QMimeDatabase>
#include <QMouseEvent>
#include <QQuickRenderControl>
#include <QQuickWidget>
#include <QQuickWindow>
#include <private/qquickwidget_p.h>
#include <QVBoxLayout>
#include <QWebChannel>
#include <QWebEngineDownloadRequest>
#include <QWebEnginePage>
#include <QWebEnginePermission>
#include <QWebEngineProfile>
#include <QWebEngineScript>
#include <QWebEngineScriptCollection>
#include <QWebEngineSettings>
#include <QWebEngineUrlRequestInfo>
#include <QWebEngineUrlRequestInterceptor>
#include <QWebEngineUrlRequestJob>
#include <QWebEngineUrlScheme>
#include <QWebEngineUrlSchemeHandler>
#include <QWebEngineView>
#include <QTimer>
#include <QTimerEvent>
#include <QWindow>
#include <algorithm>
#include <cmath>

namespace {
class PackageFiles final : public QWebEngineUrlSchemeHandler {
public:
    PackageFiles(QString root, QString host, QObject* parent)
        : QWebEngineUrlSchemeHandler(parent), root(QFileInfo(root).canonicalFilePath()), host(std::move(host)) {}
    void requestStarted(QWebEngineUrlRequestJob* job) override
    {
        const auto url = job->requestUrl();
        const auto path = url.path(QUrl::FullyDecoded);
        if (job->requestMethod() != "GET" || url.host() != host || root.isEmpty() || path.contains(QChar('\0'))
            || path.contains('\\') || path.split('/').contains("..")) {
            job->fail(QWebEngineUrlRequestJob::RequestDenied);
            return;
        }
        const auto filePath = QDir(root).filePath(path.mid(1));
        const QFileInfo info(filePath);
        const auto canonical = info.canonicalFilePath();
        if (!info.isFile() || canonical.isEmpty() || !canonical.startsWith(root + '/')) {
            job->fail(QWebEngineUrlRequestJob::UrlNotFound);
            return;
        }
        for (auto parent = info; parent.absoluteFilePath() != root; parent = QFileInfo(parent.absolutePath())) {
            if (parent.isSymLink() || parent.absoluteFilePath() == parent.absolutePath()) {
                job->fail(QWebEngineUrlRequestJob::RequestDenied);
                return;
            }
        }
        auto* file = new QFile(canonical, job);
        if (!file->open(QIODevice::ReadOnly)) {
            job->fail(QWebEngineUrlRequestJob::RequestFailed);
            return;
        }
        job->reply(QMimeDatabase().mimeTypeForFile(canonical).name().toUtf8(), file);
    }
private:
    QString root, host;
};

class LocalRequests final : public QWebEngineUrlRequestInterceptor {
public:
    LocalRequests(QString host, QObject* parent, std::function<void(const QString&)> onBlocked = {})
        : QWebEngineUrlRequestInterceptor(parent), host(std::move(host)), blockedCallback(std::move(onBlocked)) {}
    void interceptRequest(QWebEngineUrlRequestInfo& request) override
    {
        const auto url = request.requestUrl();
        const bool local = url.scheme() == "muse" && url.host() == host && url.userInfo().isEmpty()
            && url.port() == -1;
        const bool image = url.scheme() == "data" && request.resourceType() == QWebEngineUrlRequestInfo::ResourceTypeImage;
        const bool block = !local && !image;
        request.block(block);
        if (block && blockedCallback) blockedCallback(url.toString());
    }
private:
    QString host;
    std::function<void(const QString&)> blockedCallback;
};

class PackagePage final : public QWebEnginePage {
public:
    PackagePage(QWebEngineProfile* profile, QUrl entry, QObject* parent,
                std::function<void(const QString&, int, const QString&)> report)
        : QWebEnginePage(profile, parent), entry(std::move(entry)), report(std::move(report)) {}
protected:
    bool acceptNavigationRequest(const QUrl& url, NavigationType, bool mainFrame) override
    {
        return mainFrame && url.adjusted(QUrl::RemoveFragment) == entry;
    }
    QStringList chooseFiles(FileSelectionMode, const QStringList&, const QStringList&) override { return {}; }
    QWebEnginePage* createWindow(WebWindowType) override { return nullptr; }
    void javaScriptConsoleMessage(JavaScriptConsoleMessageLevel level, const QString& message,
                                  int line, const QString& source) override
    {
        if (level == ErrorMessageLevel) {
            qWarning().noquote() << source << line << message;
            report(message, line, source);
        }
    }
private:
    QUrl entry;
    std::function<void(const QString&, int, const QString&)> report;
};

QString bridgeSource(bool widget, bool hub, bool initialLight, bool offscreen)
{
    QFile channel(":/qtwebchannel/qwebchannel.js");
    if (!channel.open(QIODevice::ReadOnly)) qFatal("Qt WebChannel JavaScript resource is missing");
    QString source = QString::fromUtf8(channel.readAll());
    if (hub) {
        source += initialLight
            ? QStringLiteral("\n;window.__museInitialTheme='light';\n")
            : QStringLiteral("\n;window.__museInitialTheme='dark';\n");
        source += QStringLiteral(
            "document.addEventListener('readystatechange', () => {"
            " if (document.documentElement && !document.documentElement.dataset.theme)"
            " document.documentElement.dataset.theme = window.__museInitialTheme;"
            "}, {once: true});\n");
    }
    source += R"JS(
;(() => {
  const events = new EventTarget();
  const queue = [];
  const warningQueue = [];
  let host;
  let syncCtx = null;
  let syncZero = null;
  const ensureSyncCanvas = () => {
    if (syncCtx || !document.body) return;
    const c = document.createElement('canvas');
    c.width = 1;
    c.height = 1;
    c.setAttribute('aria-hidden', 'true');
    c.style.position = 'fixed';
    c.style.left = '0px';
    c.style.top = '0px';
    c.style.width = '1px';
    c.style.height = '1px';
    c.style.pointerEvents = 'none';
    c.style.zIndex = '2147483647';
    document.body.appendChild(c);
    syncCtx = c.getContext('2d');
    if (syncCtx) syncZero = syncCtx.createImageData(1, 1);
  };
  const touchOffscreenCompositor = () => {
    ensureSyncCanvas();
    if (syncCtx && syncZero) syncCtx.putImageData(syncZero, 0, 0);
  };
  const offscreenMode = )JS" + QString(offscreen ? "true" : "false") + R"JS(;
  let lastOfflineWarmup = false;
  if (offscreenMode) {
    if (document.body) ensureSyncCanvas();
    else document.addEventListener('DOMContentLoaded', ensureSyncCanvas, {once: true});
  }
  const bridge = Object.freeze({
    postMessage(data) {
      if (offscreenMode && data && data.version === 1) {
        if (data.type === 'ready') ensureSyncCanvas();
        else if (data.type === 'frameDone' && !lastOfflineWarmup && !data.warmup) touchOffscreenCompositor();
      }
      const text = JSON.stringify(data);
      if (text.length > 4096) return;
      if (host) host.postMessage(text); else queue.push(text);
    },
    addEventListener: events.addEventListener.bind(events),
    removeEventListener: events.removeEventListener.bind(events),
  });
  Object.defineProperty(window, 'muse', {value: bridge});
  window.chrome ??= {};
  Object.defineProperty(window.chrome, 'webview', {value: bridge});
  new QWebChannel(qt.webChannelTransport, channel => {
    host = channel.objects.host;
    host.message.connect(text => {
      const parsed = JSON.parse(text);
      if (offscreenMode && parsed && parsed.version === 1 && parsed.type === 'frame' && parsed.mode === 'offline') {
        lastOfflineWarmup = Boolean(parsed.warmup);
      }
      events.dispatchEvent(new MessageEvent('message', {data: parsed}));
    });
    for (const text of queue.splice(0)) host.postMessage(text);
    for (const detail of warningQueue.splice(0)) host.reportResourceWarning(detail);
  });
)JS";
    if (offscreen) source += R"JS(
  window.addEventListener('error', event => {
    const target = event && event.target;
    if (!target || target === window || !(target instanceof Element)) return;
    const url = target.getAttribute('href') || target.getAttribute('src') || target.currentSrc || '';
    if (!url) return;
    const detail = target.tagName.toLowerCase() + ' ' + url.slice(0, 512);
    if (host) host.reportResourceWarning(detail);
    else if (warningQueue.length < 32) warningQueue.push(detail);
  }, true);
)JS";
    if (widget) source += R"JS(
  document.addEventListener('pointerdown', event => {
    if (event.button !== 0 || !host) return;
    for (let node = event.target; node instanceof Element; node = node.parentElement) {
      const region = getComputedStyle(node).getPropertyValue('app-region') ||
        getComputedStyle(node).getPropertyValue('-webkit-app-region');
      if (region.trim() === 'no-drag') return;
      if (region.trim() === 'drag') { host.startDrag(); return; }
    }
  });
)JS";
    source += "})();";
    return source;
}
}

void WebBridge::postMessage(const QString& text)
{
    if (text.size() > 4096 || !receive) return;
    try {
        auto message = nlohmann::json::parse(text.toStdString());
        if (message.is_object()) receive(message);
    } catch (const nlohmann::json::exception&) {}
}

void WebBridge::reportResourceWarning(const QString& detail)
{
    if (!detail.isEmpty() && detail.size() <= 1024 && resourceWarning) resourceWarning(detail);
}

void WebBridge::startDrag() { if (drag) drag(); }
void WebBridge::toggleToolbar() { if (toolbar) toolbar(); }

struct WebSurface::RhiReadbackState {
    QRhi* rhi = nullptr;
    std::shared_ptr<QRhiReadbackResult> result;
    std::shared_ptr<bool> completed;
    bool yUp = false;
};

void WebSurface::registerScheme()
{
    QWebEngineUrlScheme scheme("muse");
    scheme.setSyntax(QWebEngineUrlScheme::Syntax::Host);
    scheme.setFlags(QWebEngineUrlScheme::SecureScheme | QWebEngineUrlScheme::LocalScheme
                    | QWebEngineUrlScheme::LocalAccessAllowed | QWebEngineUrlScheme::FetchApiAllowed);
    QWebEngineUrlScheme::registerScheme(scheme);
}

WebSurface::WebSurface(const QString& root, const QString& host, const QString& entry, Role role,
                       bool initialLight, bool offscreen)
    : profile(new QWebEngineProfile(this)), view(new QWebEngineView(this)), bridge(new WebBridge(this)),
      role(role), offscreenMode(offscreen)
{
    if (offscreenMode) {
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput);
        setAttribute(Qt::WA_ShowWithoutActivating, true);
        setAttribute(Qt::WA_DontShowOnScreen, true);
        if (role == Role::Widget) setAttribute(Qt::WA_TranslucentBackground, true);
    }
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(view);
    if (role == Role::Widget && !offscreenMode) {
        editFrame = new WidgetEditFrame(this);
        editFrame->finished = [this] { if (!retired && resizedByUser) resizedByUser(); };
    }
    QUrl url;
    url.setScheme("muse");
    url.setHost(host);
    url.setPath('/' + entry);
    profile->setHttpCacheType(QWebEngineProfile::MemoryHttpCache);
    profile->setPersistentCookiesPolicy(QWebEngineProfile::NoPersistentCookies);
    profile->installUrlSchemeHandler("muse", new PackageFiles(root, host, profile));
    const auto alive = aliveFlag;
    profile->setUrlRequestInterceptor(new LocalRequests(host, profile, [this, alive](const QString& blockedUrl) {
        if (!alive->load(std::memory_order_acquire)) return;
        QMetaObject::invokeMethod(this, [this, alive, blockedUrl] {
            if (!alive->load(std::memory_order_acquire) || retired) return;
            if (blockedUrls.size() < 32) blockedUrls.push_back(blockedUrl.toStdString());
            if (resourceBlocked) resourceBlocked(blockedUrl);
        }, Qt::QueuedConnection);
    }));
    connect(profile, &QWebEngineProfile::downloadRequested, this, [](QWebEngineDownloadRequest* download) { download->cancel(); });
    auto* page = new PackagePage(profile, url, view, [this](const QString& message, int line, const QString& source) {
        if (pageErrors.size() >= 64) pageErrors.erase(pageErrors.begin());
        pageErrors.push_back({{"message", message.left(2048).toStdString()}, {"line", line}, {"source", source.left(1024).toStdString()}});
    });
    view->setPage(page);
    page->setAudioMuted(true);
    page->setBackgroundColor(role == Role::Widget ? Qt::transparent
        : role == Role::Hub ? QColor(initialLight ? "#f4f7fb" : "#0f1924") : QColor("#0f1924"));
    const auto settings = page->settings();
    settings->setAttribute(QWebEngineSettings::JavascriptCanOpenWindows, false);
    settings->setAttribute(QWebEngineSettings::JavascriptCanAccessClipboard, false);
    settings->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, false);
    settings->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, false);
    settings->setAttribute(QWebEngineSettings::FullScreenSupportEnabled, false);
    settings->setAttribute(QWebEngineSettings::ScreenCaptureEnabled, false);
    view->setContextMenuPolicy(Qt::NoContextMenu);
    connect(page, &QWebEnginePage::permissionRequested, this, [](QWebEnginePermission permission) { permission.deny(); });
    auto* channel = new QWebChannel(page);
    channel->registerObject("host", bridge);
    page->setWebChannel(channel);
    QWebEngineScript script;
    script.setName("muse-host-bridge-v1");
    script.setInjectionPoint(QWebEngineScript::DocumentCreation);
    script.setWorldId(QWebEngineScript::MainWorld);
    script.setRunsOnSubFrames(false);
    script.setSourceCode(bridgeSource(role == Role::Widget && !offscreenMode, role == Role::Hub, initialLight, offscreenMode));
    page->scripts().insert(script);
    bridge->resourceWarning = [this](const QString& detail) {
        if (retired) return;
        if (blockedUrls.size() < 32) blockedUrls.push_back(detail.toStdString());
        if (resourceBlocked) resourceBlocked(detail);
    };
    bridge->receive = [this](const auto& message) {
        if (retired) return;
        const auto type = message.value("type", std::string());
        if (type == "ready" && message.value("version", 0) == 1) {
            pageReady = true;
            const auto caps = message.find("capabilities");
            frameClockCapable = caps != message.end() && caps->is_object()
                && caps->value("frameClock", false);
            parallelSliceCapable = caps != message.end() && caps->is_object()
                && caps->value("parallelSlice", false);
        } else if (type == "frameDone" && message.value("version", 0) == 1) {
            const auto index = message.find("frameIndex");
            if (index != message.end() && index->is_number_unsigned()) {
                if (frameDone) frameDone(index->get<std::uint64_t>());
            } else if (index != message.end() && index->is_number_integer() && index->get<std::int64_t>() >= 0) {
                if (frameDone) frameDone(static_cast<std::uint64_t>(index->get<std::int64_t>()));
            }
        }
        if (receive) receive(message);
    };
    bridge->drag = [this] {
        if (!offscreenMode && this->role == Role::Widget && windowHandle()) windowHandle()->startSystemMove();
    };
    bridge->toolbar = [this] { if (!offscreenMode && this->role == Role::Widget && toolbarRequested) toolbarRequested(); };
    connect(view, &QWebEngineView::loadFinished, this, [this](bool ok) {
        if (!ok && !loaded) {
            loadFailed = true;
            if (lastFailure.empty()) lastFailure = "Failed to load package page";
            if (failed) failed();
        }
        loaded = loaded || ok;
        if (loadCompleted) loadCompleted(ok);
    });
    connect(page, &QWebEnginePage::renderProcessTerminated, this,
        [this](QWebEnginePage::RenderProcessTerminationStatus status, int code) {
            processCrashed = true;
            lastFailure = "Render process terminated (status=" + std::to_string(static_cast<int>(status))
                + ", exitCode=" + std::to_string(code) + ")";
            if (failed) failed();
        });
    if (offscreenMode) {
        view->installEventFilter(this);
        ensureFrameSwapAttached();
    } else {
        qApp->installEventFilter(this);
    }
    view->load(url);
}

WebSurface::~WebSurface()
{
    aliveFlag->store(false, std::memory_order_release);
    retire();
    if (view) view->removeEventFilter(this);
    qApp->removeEventFilter(this);
    delete view;
    delete profile;
}

void WebSurface::setSurfaceBackground(const QColor& color)
{
    if (view && view->page()) view->page()->setBackgroundColor(color);
}
void WebSurface::post(const nlohmann::json& message) { postJson(message.dump()); }
nlohmann::json WebSurface::frameMessage(double timestamp, double delta, std::string_view mode,
                                        std::optional<std::uint64_t> frameIndex, bool warmup)
{
    nlohmann::json message{
        {"type", "frame"},
        {"version", 1},
        {"mode", std::string(mode)},
        {"timestamp", std::isfinite(timestamp) && timestamp >= 0.0 ? timestamp : 0.0},
        {"delta", std::isfinite(delta) && delta >= 0.0 ? delta : 0.0},
    };
    if (frameIndex) message["frameIndex"] = *frameIndex;
    if (warmup) message["warmup"] = true;
    return message;
}
void WebSurface::sendFrame(double timestamp, double delta)
{
    if (!retired) post(frameMessage(timestamp, delta, "realtime"));
}
void WebSurface::sendOfflineFrame(std::uint64_t frameIndex, double timestamp, double delta, bool warmup)
{
    if (!retired) {
        if (!warmup) ensureFrameSwapAttached();
        post(frameMessage(timestamp, delta, "offline", frameIndex, warmup));
    }
}
nlohmann::json WebSurface::diagnostics() const
{
    return {{"loaded", loaded}, {"ready", pageReady}, {"frameClock", frameClockCapable},
            {"parallelSlice", parallelSliceCapable},
            {"errors", pageErrors}, {"width", width()}, {"height", height()},
            {"devicePixelRatio", devicePixelRatioF()}};
}
void WebSurface::postJson(const std::string& text) { emit bridge->message(QString::fromStdString(text)); }
void WebSurface::setWallpaperPaused(bool paused)
{
    if (role != Role::Wallpaper || paused == view->isHidden()) return;
    if (paused) {
        pausedFrame = view->grab();
        view->hide();
        view->page()->setVisible(false);
        view->page()->setLifecycleState(QWebEnginePage::LifecycleState::Frozen);
    } else {
        view->page()->setLifecycleState(QWebEnginePage::LifecycleState::Active);
        view->show();
        pausedFrame = {};
    }
    update();
}

void WebSurface::evaluate(const QString& script, std::function<void(const QVariant&)> result)
{
    if (retired) return;
    if (result) view->page()->runJavaScript(script, [guard = QPointer<WebSurface>(this), result = std::move(result)](const QVariant& value) {
        if (guard && !guard->retired) result(value);
    });
    else view->page()->runJavaScript(script);
}
void WebSurface::stopLoading()
{
    if (view) view->stop();
}

void WebSurface::flushPendingReadback()
{
    if (!rhiCapture) return;
    auto state = std::move(rhiCapture);
    if (state->completed && !*state->completed && state->rhi && !state->rhi->isRecordingFrame()) {
        state->rhi->finish();
    }
}

void WebSurface::beginOfflineFrame()
{
    if (retired || !offscreenMode) return;
    ensureFrameSwapAttached();
    captureArmed = false;
    rhiCaptureArmedForPass = false;
    dirtySinceDispatch = !renderControlAttached;
}

void WebSurface::armFrameCapture()
{
    if (retired || !offscreenMode) return;
    ensureFrameSwapAttached();
    flushPendingReadback();
    ++captureGeneration;
    captureArmed = true;
    rhiCaptureArmedForPass = false;
    if (renderControlAttached && dirtySinceDispatch && quickWidget) {
        if (auto* priv = QQuickWidgetPrivate::get(quickWidget)) {
            if (priv->updateTimer.isActive()) {
                const std::uint64_t gen = captureGeneration;
                if (dirtyDispatchGen != gen) {
                    dirtyDispatchGen = gen;
                    QTimer::singleShot(1, Qt::PreciseTimer, this, [guard = QPointer<WebSurface>(this), gen] {
                        if (!guard || guard->retired || !guard->captureArmed || guard->captureGeneration != gen) return;
                        guard->pumpRenderTimer();
                    });
                }
            }
        }
    }
}

void WebSurface::pumpRenderTimer()
{
    if (retired || capturingFramebuffer || !captureArmed || !dirtySinceDispatch || !quickWidget) return;
    if (auto* priv = QQuickWidgetPrivate::get(quickWidget)) {
        if (priv->updateTimer.isActive()) {
            QTimerEvent te(priv->updateTimer.timerId());
            QCoreApplication::sendEvent(quickWidget, &te);
        }
    }
}

void WebSurface::ensureFrameSwapAttached()
{
    if (retired || !view) return;
    auto* found = view->findChild<QQuickWidget*>();
    if (!found || found == quickWidget) return;
    flushPendingReadback();
    if (quickWindowConn) {
        QObject::disconnect(quickWindowConn);
        quickWindowConn = {};
    }
    if (quickAfterRenderConn) {
        QObject::disconnect(quickAfterRenderConn);
        quickAfterRenderConn = {};
    }
    if (quickSceneInvalidatedConn) {
        QObject::disconnect(quickSceneInvalidatedConn);
        quickSceneInvalidatedConn = {};
    }
    if (quickSceneChangedConn) {
        QObject::disconnect(quickSceneChangedConn);
        quickSceneChangedConn = {};
    }
    renderControlAttached = false;
    quickWidget = found;
    auto* qwin = quickWidget->quickWindow();
    if (!qwin) return;
    quickSceneInvalidatedConn = connect(qwin, &QQuickWindow::sceneGraphInvalidated, this, [this] {
        rhiCapture.reset();
    }, Qt::DirectConnection);
    auto* priv = QQuickWidgetPrivate::get(quickWidget);
    QQuickRenderControl* rc = priv ? priv->renderControl : nullptr;
    if (rc) {
        renderControlAttached = true;
        quickSceneChangedConn = connect(rc, &QQuickRenderControl::sceneChanged, this, [this] {
            if (retired || capturingFramebuffer) return;
            dirtySinceDispatch = true;
            if (!captureArmed) return;
            const std::uint64_t gen = captureGeneration;
            if (dirtyDispatchGen == gen) return;
            dirtyDispatchGen = gen;
            QTimer::singleShot(1, Qt::PreciseTimer, this, [guard = QPointer<WebSurface>(this), gen] {
                if (!guard || guard->retired || !guard->captureArmed || guard->captureGeneration != gen) return;
                guard->pumpRenderTimer();
            });
        }, Qt::DirectConnection);
    }
    quickAfterRenderConn = connect(qwin, &QQuickWindow::afterRendering, this, [this] {
        if (retired || capturingFramebuffer || !captureArmed || !quickWidget) return;
        if (renderControlAttached && !dirtySinceDispatch) return;
        rhiCaptureArmedForPass = true;
        auto* window = quickWidget->quickWindow();
        if (!window) return;
        auto* ri = window->rendererInterface();
        if (!ri || !QSGRendererInterface::isApiRhiBased(ri->graphicsApi())) return;
        auto* rhi = static_cast<QRhi*>(ri->getResource(window, QSGRendererInterface::RhiResource));
        auto* cb = static_cast<QRhiCommandBuffer*>(ri->getResource(window, QSGRendererInterface::RhiRedirectCommandBuffer));
        auto* rt = static_cast<QRhiTextureRenderTarget*>(ri->getResource(window, QSGRendererInterface::RhiRedirectRenderTarget));
        if (!rhi || !cb || !rt) return;
        const auto desc = rt->description();
        if (desc.colorAttachmentCount() <= 0) return;
        const auto* att = desc.colorAttachmentAt(0);
        if (!att) return;
        QRhiTexture* colorTex = att->resolveTexture() ? att->resolveTexture() : att->texture();
        if (!colorTex) return;
        const auto fmt = colorTex->format();
        if (fmt != QRhiTexture::RGBA8 && fmt != QRhiTexture::BGRA8) return;
        auto* rub = rhi->nextResourceUpdateBatch();
        if (!rub) return;

        auto state = std::make_unique<RhiReadbackState>();
        state->rhi = rhi;
        state->result = std::make_shared<QRhiReadbackResult>();
        state->completed = std::make_shared<bool>(false);
        state->yUp = rhi->isYUpInFramebuffer();
        auto doneFlag = state->completed;
        state->result->completed = [doneFlag] { *doneFlag = true; };

        rub->readBackTexture(QRhiReadbackDescription(colorTex), state->result.get());
        cb->resourceUpdate(rub);
        rhiCapture = std::move(state);
        captureArmed = false;
    }, Qt::DirectConnection);
    quickWindowConn = connect(qwin, &QQuickWindow::afterFrameEnd, this, [this] {
        if (retired || capturingFramebuffer) return;
        if (renderControlAttached) {
            if (!rhiCaptureArmedForPass) {
                dirtySinceDispatch = false;
                return;
            }
            rhiCaptureArmedForPass = false;
            dirtySinceDispatch = false;
        }
        ++swapCount;
        if (!swapNotifyPending) {
            swapNotifyPending = true;
            QMetaObject::invokeMethod(this, [guard = QPointer<WebSurface>(this)] {
                if (!guard || guard->retired) return;
                guard->swapNotifyPending = false;
                if (guard->frameSwapped) guard->frameSwapped(guard->swapCount);
            }, Qt::QueuedConnection);
        }
    }, Qt::DirectConnection);
}

void WebSurface::setOffscreenSize(const QSize& targetSize)
{
    if (!targetSize.isValid() || targetSize.width() <= 0 || targetSize.height() <= 0) return;
    setMinimumSize(1, 1);
    setMaximumSize(16777215, 16777215);
    resize(targetSize);
    if (view) {
        view->setZoomFactor(1.0);
        view->resize(targetSize);
    }
    ensureFrameSwapAttached();
}

QImage WebSurface::captureImage(const QSize& targetSize)
{
    if (!targetSize.isValid() || targetSize.width() <= 0 || targetSize.height() <= 0) return {};
    ensureFrameSwapAttached();
    captureArmed = false;
    if (rhiCapture) {
        auto state = std::move(rhiCapture);
        if (state->completed && !*state->completed && state->rhi && !state->rhi->isRecordingFrame()) {
            state->rhi->finish();
        }
        if (state->completed && *state->completed && state->result
            && !state->result->data.isEmpty() && state->result->pixelSize == targetSize) {
            const auto fmt = state->result->format;
            if (fmt == QRhiTexture::RGBA8 || fmt == QRhiTexture::BGRA8) {
                const QImage::Format imgFmt = (fmt == QRhiTexture::RGBA8)
                    ? QImage::Format_RGBA8888_Premultiplied
                    : QImage::Format_ARGB32_Premultiplied;
                const qsizetype expectedBytes = static_cast<qsizetype>(targetSize.width())
                    * static_cast<qsizetype>(targetSize.height()) * 4;
                if (state->result->data.size() >= expectedBytes) {
                    auto* storage = new QByteArray(std::move(state->result->data));
                    QImage image(reinterpret_cast<const uchar*>(storage->constData()),
                                 targetSize.width(), targetSize.height(),
                                 targetSize.width() * 4,
                                 imgFmt,
                                 [](void* ptr) { delete static_cast<QByteArray*>(ptr); },
                                 storage);
                    image.setDevicePixelRatio(1.0);
                    return state->yUp ? image.flipped(Qt::Vertical) : image;
                }
            }
        }
    }
    if (quickWidget) {
        capturingFramebuffer = true;
        QImage image = quickWidget->grabFramebuffer();
        capturingFramebuffer = false;
        if (!image.isNull()) {
            image.setDevicePixelRatio(1.0);
            if (image.size() == targetSize) {
                return image;
            }
            const bool rgbaOrder = image.format() == QImage::Format_RGBA8888_Premultiplied
                || image.format() == QImage::Format_RGBA8888
                || image.format() == QImage::Format_RGBX8888;
            QImage output(targetSize, rgbaOrder
                ? QImage::Format_RGBA8888_Premultiplied
                : QImage::Format_ARGB32_Premultiplied);
            output.setDevicePixelRatio(1.0);
            output.fill(Qt::transparent);
            QPainter painter(&output);
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
            painter.drawImage(QRect(QPoint(0, 0), targetSize), image);
            painter.end();
            return output;
        }
    }
    const QPixmap pixmap = grab();
    if (pixmap.isNull()) return {};
    if (pixmap.size() == targetSize) {
        QImage image = pixmap.toImage();
        image.setDevicePixelRatio(1.0);
        return image.format() == QImage::Format_ARGB32_Premultiplied
            ? image : image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }
    QImage output(targetSize, QImage::Format_ARGB32_Premultiplied);
    output.setDevicePixelRatio(1.0);
    output.fill(Qt::transparent);
    QPainter painter(&output);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.drawPixmap(QRect(QPoint(0, 0), targetSize), pixmap);
    painter.end();
    return output;
}

void WebSurface::retire()
{
    setWidgetEditing(false);
    retired = true;
    captureArmed = false;
    renderControlAttached = false;
    dirtySinceDispatch = false;
    rhiCaptureArmedForPass = false;
    flushPendingReadback();
    if (quickWindowConn) {
        QObject::disconnect(quickWindowConn);
        quickWindowConn = {};
    }
    if (quickAfterRenderConn) {
        QObject::disconnect(quickAfterRenderConn);
        quickAfterRenderConn = {};
    }
    if (quickSceneInvalidatedConn) {
        QObject::disconnect(quickSceneInvalidatedConn);
        quickSceneInvalidatedConn = {};
    }
    if (quickSceneChangedConn) {
        QObject::disconnect(quickSceneChangedConn);
        quickSceneChangedConn = {};
    }
    quickWidget = nullptr;
    swapNotifyPending = false;
    receive = {};
    frameDone = {};
    frameSwapped = {};
    loadCompleted = {};
    resourceBlocked = {};
    failed = closing = geometryChanged = toolbarRequested = resizedByUser = {};
    bridge->receive = {};
    bridge->resourceWarning = {};
    bridge->drag = bridge->toolbar = {};
}

void WebSurface::closeEvent(QCloseEvent* event)
{
    event->ignore();
    if (closing) closing();
}
void WebSurface::moveEvent(QMoveEvent* event)
{
    QWidget::moveEvent(event);
    if (geometryChanged) geometryChanged();
}
void WebSurface::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (editFrame) { editFrame->setGeometry(widgetContentRect()); if (editing) editFrame->raise(); }
    if (geometryChanged) geometryChanged();
}
QRect WebSurface::widgetContentRect() const
{
    return rect().adjusted(renderPadding,renderPadding,-renderPadding,-renderPadding);
}
void WebSurface::setWidgetRenderPadding(int padding)
{
    renderPadding = std::clamp(padding,0,256);
    if (editFrame) editFrame->setGeometry(widgetContentRect());
    update();
}
void WebSurface::setWidgetEditing(bool enabled)
{
    if (role != Role::Widget || !editFrame) return;
    editing = enabled;
    setProperty("museEditing",editing);
    editFrame->setGeometry(widgetContentRect());
    editFrame->setVisible(editing);
    if (editing) editFrame->raise();
    update();
}
void WebSurface::paintEvent(QPaintEvent* event)
{
    QWidget::paintEvent(event);
    if (!pausedFrame.isNull()) {
        QPainter painter(this);
        painter.drawPixmap(rect(), pausedFrame);
        return;
    }
    if (role != Role::Widget) return;
    QPainter painter(this);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(rect(),Qt::transparent);
    if (editing) WidgetEditFrame::paintBackground(painter,widgetContentRect());
}
bool WebSurface::eventFilter(QObject* target, QEvent* event)
{
    if (offscreenMode && target == view && event->type() == QEvent::ChildAdded) {
        QMetaObject::invokeMethod(this, [guard = QPointer<WebSurface>(this)] {
            if (guard && !guard->retired) guard->ensureFrameSwapAttached();
        }, Qt::QueuedConnection);
        return false;
    }
    auto* child = qobject_cast<QWidget*>(target);
    if (role == Role::Widget && child && (child == this || isAncestorOf(child))) {
        if (event->type() == QEvent::MouseButtonDblClick
            && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
            if (toolbarRequested) toolbarRequested();
            return true;
        }
        if (event->type() == QEvent::MouseButtonRelease
            && static_cast<QMouseEvent*>(event)->button() == Qt::RightButton) {
            if (toolbarRequested) toolbarRequested();
            return true;
        }
        if (editing && event->type() == QEvent::KeyPress
            && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            if (toolbarRequested) toolbarRequested();
            return true;
        }
    }
    return QWidget::eventFilter(target, event);
}
