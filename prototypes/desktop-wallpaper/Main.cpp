#include <windows.h>
#include <wrl.h>
#include <WebView2.h>
#include <cstdio>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {
constexpr wchar_t windowClass[] = L"MuseDesktopProbe";
constexpr UINT_PTR timeoutTimer = 1;
constexpr UINT_PTR healthTimer = 2;
constexpr int remountRequested = 3;
ComPtr<ICoreWebView2Controller> controller;
HWND desktopParent = nullptr;
HWND probe = nullptr;
bool receivedFrame = false;
unsigned heartbeatCount = 0;
bool simulateHostLoss = false;
bool closingNormally = false;
unsigned windowGeneration = 0;

void sampleDesktop()
{
    const int width = GetSystemMetrics(SM_CXSCREEN);
    const int height = GetSystemMetrics(SM_CYSCREEN);
    HDC screen = GetDC(nullptr);
    if (!screen) {
        return;
    }
    unsigned matches = 0;
    constexpr int samplePositions[] = {3, 5, 7};
    for (int fraction : samplePositions) {
        if (GetPixel(screen, width * fraction / 10, height / 2) == RGB(16, 22, 36)) {
            ++matches;
        }
    }
    ReleaseDC(nullptr, screen);
    std::printf("heartbeat=%u visible=%d parentMatches=%d backgroundSamples=%u/3\n",
                heartbeatCount, IsWindowVisible(probe), GetParent(probe) == desktopParent,
                matches);
}

BOOL CALLBACK findDesktopLayer(HWND window, LPARAM parameter)
{
    if (!FindWindowExW(window, nullptr, L"SHELLDLL_DefView", nullptr)) {
        return TRUE;
    }

    auto& layer = *reinterpret_cast<HWND*>(parameter);
    layer = FindWindowExW(window, nullptr, L"WorkerW", nullptr);
    if (!layer) {
        layer = FindWindowExW(nullptr, window, L"WorkerW", nullptr);
    }
    if (layer && FindWindowExW(layer, nullptr, L"SHELLDLL_DefView", nullptr)) {
        layer = nullptr;
    }
    return FALSE;
}

HWND findDesktopParent()
{
    HWND programManager = FindWindowW(L"Progman", nullptr);
    if (!programManager) {
        return nullptr;
    }
    DWORD_PTR result = 0;
    SendMessageTimeoutW(programManager, 0x052C, 0xD, 1,
                        SMTO_ABORTIFHUNG, 1000, &result);

    HWND layer = nullptr;
    EnumWindows(findDesktopLayer, reinterpret_cast<LPARAM>(&layer));
    return layer;
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message) {
    case WM_SIZE:
        if (controller) {
            RECT bounds{};
            GetClientRect(window, &bounds);
            controller->put_Bounds(bounds);
        }
        return 0;
    case WM_TIMER:
        if (wParam == healthTimer && desktopParent &&
            ((simulateHostLoss && receivedFrame && heartbeatCount >= 2)
             || !IsWindow(desktopParent) || GetParent(window) != desktopParent)) {
            std::printf("desktop host lost; simulated=%d\n", simulateHostLoss);
            DestroyWindow(window);
            return 0;
        }
        if (wParam == timeoutTimer) {
            std::printf("timeout; parentMatches=%d visible=%d frame=%d\n",
                        GetParent(window) == desktopParent, IsWindowVisible(window),
                        receivedFrame);
            closingNormally = true;
            DestroyWindow(window);
        }
        return 0;
    case WM_DESTROY:
        if (controller) {
            controller->Close();
            controller.Reset();
        }
        PostQuitMessage(desktopParent && !closingNormally ? remountRequested
                                                         : receivedFrame ? 0 : 1);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

HRESULT startWebView()
{
    const unsigned generation = windowGeneration;
    return CreateCoreWebView2EnvironmentWithOptions(nullptr, L"profile", nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [generation](HRESULT result, ICoreWebView2Environment* environment) -> HRESULT {
                if (generation != windowGeneration || !IsWindow(probe)) {
                    return S_OK;
                }
                std::printf("environment=0x%08lX\n", static_cast<unsigned long>(result));
                if (FAILED(result) || !environment) {
                    DestroyWindow(probe);
                    return S_OK;
                }
                const HRESULT creation = environment->CreateCoreWebView2Controller(probe,
                    Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                        [generation](HRESULT result, ICoreWebView2Controller* created) -> HRESULT {
                            if (generation != windowGeneration || !IsWindow(probe)) {
                                if (created) {
                                    created->Close();
                                }
                                return S_OK;
                            }
                            std::printf("controller=0x%08lX\n", static_cast<unsigned long>(result));
                            if (FAILED(result) || !created) {
                                DestroyWindow(probe);
                                return S_OK;
                            }
                            controller = created;
                            SendMessageW(probe, WM_SIZE, 0, 0);
                            controller->put_IsVisible(TRUE);
                            ComPtr<ICoreWebView2> view;
                            controller->get_CoreWebView2(&view);
                            EventRegistrationToken token{};
                            view->add_WebMessageReceived(
                                Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                                    [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                                        PWSTR message = nullptr;
                                        if (SUCCEEDED(args->TryGetWebMessageAsString(&message)) && message) {
                                            if (lstrcmpW(message, L"animation-ready") == 0) {
                                                receivedFrame = true;
                                                std::puts("animationReady=1");
                                            } else if (lstrcmpW(message, L"heartbeat") == 0) {
                                                ++heartbeatCount;
                                                sampleDesktop();
                                            }
                                            CoTaskMemFree(message);
                                        }
                                        return S_OK;
                                    }).Get(), &token);
                            return view->NavigateToString(LR"HTML(
<!doctype html><meta charset="utf-8">
<style>
  body { margin: 0; background: #101624; color: #b9ecff; font: 24px system-ui; }
  main { position: absolute; right: 10%; bottom: 16%; text-align: center; }
  i { display: block; height: 4px; margin-top: 12px; background: #62d9ff; }
</style>
<main>muse desktop probe<i></i></main>
<script>
let frames = 0;
let lastHeartbeat = 0;
const bar = document.querySelector('i');
function frame(time) {
  bar.style.transform = 'scaleX(' + (0.55 + 0.4 * Math.sin(time / 180)) + ')';
  if (++frames === 30) chrome.webview.postMessage('animation-ready');
  if (time - lastHeartbeat >= 1000) {
    lastHeartbeat = time;
    chrome.webview.postMessage('heartbeat');
  }
  requestAnimationFrame(frame);
}
requestAnimationFrame(frame);
</script>
)HTML");
                        }).Get());
                if (FAILED(creation)) {
                    std::printf("createController=0x%08lX\n", static_cast<unsigned long>(creation));
                    DestroyWindow(probe);
                }
                return S_OK;
            }).Get());
}
}

int runWindow(bool preview, bool extended)
{
    ++windowGeneration;
    receivedFrame = false;
    heartbeatCount = 0;
    closingNormally = false;
    const auto instance = GetModuleHandleW(nullptr);
    const DWORD style = preview ? WS_OVERLAPPEDWINDOW : WS_CHILD | WS_CLIPSIBLINGS;
    const int width = preview ? 960 : GetSystemMetrics(SM_CXSCREEN);
    const int height = preview ? 540 : GetSystemMetrics(SM_CYSCREEN);
    POINT origin{};
    if (desktopParent) {
        ScreenToClient(desktopParent, &origin);
    }
    probe = CreateWindowExW(0, windowClass, L"muse desktop probe", style,
                            origin.x, origin.y, width, height,
                            desktopParent, nullptr, instance, nullptr);
    std::printf("parent=%p probe=%p lastError=%lu\n", static_cast<void*>(desktopParent),
                static_cast<void*>(probe), probe ? 0UL : GetLastError());
    if (!probe) {
        return desktopParent ? remountRequested : 1;
    }
    SetWindowPos(probe, HWND_BOTTOM, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetTimer(probe, timeoutTimer, extended ? 45000 : 12000, nullptr);
    if (desktopParent) {
        SetTimer(probe, healthTimer, 250, nullptr);
    }
    const HRESULT started = startWebView();
    if (FAILED(started)) {
        std::printf("startWebView=0x%08lX\n", static_cast<unsigned long>(started));
        DestroyWindow(probe);
    }
    MSG message{};
    int status = 0;
    while ((status = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return status < 0 ? 1 : static_cast<int>(message.wParam);
}

int wmain(int argc, wchar_t** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    const wchar_t* mode = argc == 2 ? argv[1] : L"";
    const bool preview = lstrcmpW(mode, L"--preview") == 0;
    const bool extended = lstrcmpW(mode, L"--extended") == 0;
    const bool simulateMissingLayer = lstrcmpW(mode, L"--missing-layer") == 0;
    simulateHostLoss = lstrcmpW(mode, L"--host-loss") == 0;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
        return 1;
    }
    WNDCLASSW windowType{};
    windowType.lpfnWndProc = windowProc;
    windowType.hInstance = GetModuleHandleW(nullptr);
    windowType.lpszClassName = windowClass;
    if (!RegisterClassW(&windowType)) {
        CoUninitialize();
        return 1;
    }

    if (!preview && !simulateMissingLayer) {
        desktopParent = findDesktopParent();
    }
    if (!preview && !desktopParent) {
        std::puts("No eligible WorkerW; opening window preview.");
    }
    int result = runWindow(!desktopParent, extended);
    if (result == remountRequested) {
        simulateHostLoss = false;
        desktopParent = nullptr;
        for (int attempt = 0; attempt < 8 && !desktopParent; ++attempt) {
            desktopParent = findDesktopParent();
            if (!desktopParent) {
                Sleep(250);
            }
        }
        std::puts(desktopParent ? "Recreating desktop mount." : "Desktop host unavailable; opening window preview.");
        result = runWindow(!desktopParent, extended);
        if (result == remountRequested) {
            desktopParent = nullptr;
            std::puts("Desktop mount failed again; opening window preview.");
            result = runWindow(true, extended);
        }
    }
    CoUninitialize();
    return result;
}
