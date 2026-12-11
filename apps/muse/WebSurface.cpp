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
#include <QMimeDatabase>
#include <QMouseEvent>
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
#include <QWindow>
#include <algorithm>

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
    LocalRequests(QString host, QObject* parent) : QWebEngineUrlRequestInterceptor(parent), host(std::move(host)) {}
    void interceptRequest(QWebEngineUrlRequestInfo& request) override
    {
        const auto url = request.requestUrl();
        const bool local = url.scheme() == "muse" && url.host() == host && url.userInfo().isEmpty()
            && url.port() == -1;
        const bool image = url.scheme() == "data" && request.resourceType() == QWebEngineUrlRequestInfo::ResourceTypeImage;
        request.block(!local && !image);
    }
private:
    QString host;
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

QString bridgeSource(bool widget, bool hub, bool initialLight)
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
  let host;
  const bridge = Object.freeze({
    postMessage(data) {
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
    host.message.connect(text => events.dispatchEvent(new MessageEvent('message', {data: JSON.parse(text)})));
    for (const text of queue.splice(0)) host.postMessage(text);
  });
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

void WebBridge::startDrag() { if (drag) drag(); }
void WebBridge::toggleToolbar() { if (toolbar) toolbar(); }

void WebSurface::registerScheme()
{
    QWebEngineUrlScheme scheme("muse");
    scheme.setSyntax(QWebEngineUrlScheme::Syntax::Host);
    scheme.setFlags(QWebEngineUrlScheme::SecureScheme | QWebEngineUrlScheme::LocalScheme
                    | QWebEngineUrlScheme::LocalAccessAllowed | QWebEngineUrlScheme::FetchApiAllowed);
    QWebEngineUrlScheme::registerScheme(scheme);
}

WebSurface::WebSurface(const QString& root, const QString& host, const QString& entry, Role role, bool initialLight)
    : profile(new QWebEngineProfile(this)), view(new QWebEngineView(this)), bridge(new WebBridge(this)), role(role)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(view);
    if (role == Role::Widget) {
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
    profile->setUrlRequestInterceptor(new LocalRequests(host, profile));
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
    script.setSourceCode(bridgeSource(role == Role::Widget, role == Role::Hub, initialLight));
    page->scripts().insert(script);
    bridge->receive = [this](const auto& message) { if (receive) receive(message); };
    bridge->drag = [this] {
        if (this->role == Role::Widget && windowHandle()) windowHandle()->startSystemMove();
    };
    bridge->toolbar = [this] { if (this->role == Role::Widget && toolbarRequested) toolbarRequested(); };
    connect(view, &QWebEngineView::loadFinished, this, [this](bool ok) {
        if (!ok && !loaded && failed) failed();
        loaded = loaded || ok;
    });
    connect(page, &QWebEnginePage::renderProcessTerminated, this, [this] { if (failed) failed(); });
    qApp->installEventFilter(this);
    view->load(url);
}

WebSurface::~WebSurface()
{
    retire();
    qApp->removeEventFilter(this);
    delete view;
    delete profile;
}

void WebSurface::setSurfaceBackground(const QColor& color)
{
    if (view && view->page()) view->page()->setBackgroundColor(color);
}
void WebSurface::post(const nlohmann::json& message) { postJson(message.dump()); }
nlohmann::json WebSurface::diagnostics() const
{
    return {{"loaded", loaded}, {"errors", pageErrors}, {"width", width()}, {"height", height()}};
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
void WebSurface::retire()
{
    setWidgetEditing(false);
    retired = true;
    receive = {};
    failed = closing = geometryChanged = toolbarRequested = resizedByUser = {};
    bridge->receive = {};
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
