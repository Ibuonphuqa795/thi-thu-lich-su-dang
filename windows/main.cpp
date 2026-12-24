// Windows shell for the mock exam. The web files are embedded in this .exe, so it works offline;
// newer versions of the exam are downloaded from the website (see exam_store.h).
// Pages are rendered by Microsoft Edge WebView2, which ships with Windows 11 and current Windows 10.
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl.h>
#include <map>
#include <memory>
#include <string>
#include "WebView2.h"
#include "exam_store.h"

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

static const std::wstring kOrigin = L"https://thi-thu-lsd.invalid/";
static const wchar_t* kTitle = L"Thi thử Lịch sử Đảng";
static HWND g_window;
static ComPtr<ICoreWebView2Controller> g_controller;
static ComPtr<ICoreWebView2> g_view;
static std::wstring g_selfTest;  // output folder when started with --self-test

static std::unique_ptr<ExamStore> g_store;

static const std::map<std::string, int> kEmbedded = {
    {"index.html", 101}, {"vendor/three.module.min.js", 102}, {"manifest.webmanifest", 103}, {"images/icon-180.png", 104}};

static const wchar_t* TypeOf(const std::string& name) {
    const std::string extension = name.substr(name.find_last_of('.') + 1);
    if (extension == "html") return L"text/html; charset=utf-8";
    if (extension == "js") return L"text/javascript; charset=utf-8";
    if (extension == "css") return L"text/css; charset=utf-8";
    if (extension == "png") return L"image/png";
    if (extension == "webmanifest") return L"application/manifest+json";
    return L"application/octet-stream";
}

static std::optional<std::string> ReadEmbedded(const std::string& name) {
    auto it = kEmbedded.find(name);
    HRSRC found = it == kEmbedded.end() ? nullptr : FindResourceW(nullptr, MAKEINTRESOURCEW(it->second), RT_RCDATA);
    if (!found) return std::nullopt;
    return std::string(static_cast<const char*>(LockResource(LoadResource(nullptr, found))), SizeofResource(nullptr, found));
}

static void Fail(const wchar_t* text) {
    if (g_selfTest.empty()) MessageBoxW(g_window, text, kTitle, MB_ICONERROR);
    ExitProcess(1);
}

static HRESULT Serve(ICoreWebView2Environment* env, ICoreWebView2WebResourceRequestedEventArgs* args) {
    ComPtr<ICoreWebView2WebResourceRequest> request;
    args->get_Request(&request);
    LPWSTR raw = nullptr;
    request->get_Uri(&raw);
    std::string name;
    for (const wchar_t* c = raw + kOrigin.size(); *c && *c != L'?' && *c != L'#'; ++c) name += *c < 128 ? static_cast<char>(*c) : '%';
    CoTaskMemFree(raw);
    if (name.empty()) name = "index.html";

    std::optional<std::string> data = g_store->Read(name);
    if (!data) data = ReadEmbedded(name);
    ComPtr<ICoreWebView2WebResourceResponse> response;
    if (!data) {
        env->CreateWebResourceResponse(nullptr, 404, L"Not Found", L"", &response);
    } else {
        ComPtr<IStream> body;
        body.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(data->data()), static_cast<UINT>(data->size())));
        const std::wstring headers = std::wstring(L"Content-Type: ") + TypeOf(name) + L"\r\nCache-Control: no-store";
        env->CreateWebResourceResponse(body.Get(), 200, L"OK", headers.c_str(), &response);
    }
    return args->put_Response(response.Get());
}

// Drops a downloaded exam that does not start and reopens the embedded one:
// still not running 5 seconds after a script error, or after 45 seconds.
static void CALLBACK WatchDownload(HWND, UINT, UINT_PTR timer, DWORD) {
    static int seconds = 0, failing = 0;
    if (!g_store->HasDownload()) {
        KillTimer(nullptr, timer);
        return;
    }
    ++seconds;
    g_view->ExecuteScript(L"window.__ ? 'running' : window.scriptFailed ? 'failed' : ''",
        Callback<ICoreWebView2ExecuteScriptCompletedHandler>([timer](HRESULT, LPCWSTR json) -> HRESULT {
            const std::wstring state = json ? json : L"";
            if (state == L"\"running\"") {
                KillTimer(nullptr, timer);
            } else {
                if (state == L"\"failed\"") ++failing;
                if ((failing >= 5 || seconds >= 45) && g_store->HasDownload()) {
                    KillTimer(nullptr, timer);
                    g_store->DropDownload();
                    g_view->Navigate((kOrigin + L"index.html").c_str());
                }
            }
            return S_OK;
        }).Get());
}

// Writes result.txt and page.png, then quits. Used by test_app.py to prove the .exe really runs.
static void CALLBACK SelfTest(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    g_view->ExecuteScript(
        L"JSON.stringify({scene:!!(window.__&&__.S),questions:window.__?__.CAU.length:0,screen:window.__?__.St.man:'',size:innerWidth+'x'+innerHeight,version:document.documentElement.dataset.version||'embedded'})",
        Callback<ICoreWebView2ExecuteScriptCompletedHandler>([](HRESULT, LPCWSTR json) -> HRESULT {
            HANDLE file = CreateFileW((g_selfTest + L"\\result.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
            char utf8[1024];
            int length = WideCharToMultiByte(CP_UTF8, 0, json, -1, utf8, sizeof utf8, nullptr, nullptr);
            DWORD written;
            if (length > 1) WriteFile(file, utf8, length - 1, &written, nullptr);
            CloseHandle(file);
            ComPtr<IStream> image;
            SHCreateStreamOnFileEx((g_selfTest + L"\\page.png").c_str(), STGM_CREATE | STGM_WRITE, FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &image);
            return g_view->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, image.Get(),
                Callback<ICoreWebView2CapturePreviewCompletedHandler>([image](HRESULT) -> HRESULT {
                    image->Commit(STGC_DEFAULT);
                    PostQuitMessage(0);
                    return S_OK;
                }).Get());
        }).Get());
}

static HRESULT OnController(ICoreWebView2Environment* env, HRESULT result, ICoreWebView2Controller* controller) {
    if (FAILED(result) || !controller) Fail(L"Không mở được khung hiển thị WebView2.");
    g_controller = controller;
    g_controller->get_CoreWebView2(&g_view);
    RECT bounds;
    GetClientRect(g_window, &bounds);
    g_controller->put_Bounds(bounds);

    ComPtr<ICoreWebView2Settings> settings;
    g_view->get_Settings(&settings);
    settings->put_AreDevToolsEnabled(FALSE);
    settings->put_IsStatusBarEnabled(FALSE);

    EventRegistrationToken token;
    ComPtr<ICoreWebView2Environment> keep = env;
    g_view->AddWebResourceRequestedFilter((kOrigin + L"*").c_str(), COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
    g_view->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
        [keep](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) { return Serve(keep.Get(), args); }).Get(), &token);

    // Links to other sites open in the default browser.
    g_view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
        [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
            LPWSTR uri = nullptr;
            args->get_Uri(&uri);
            std::wstring target = uri;
            CoTaskMemFree(uri);
            if (target.rfind(kOrigin, 0) != 0) {
                args->put_Cancel(TRUE);
                if (target.rfind(L"https://", 0) == 0) ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
            return S_OK;
        }).Get(), &token);
    g_view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
        [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
            LPWSTR uri = nullptr;
            args->get_Uri(&uri);
            args->put_Handled(TRUE);
            if (std::wstring(uri).rfind(L"https://", 0) == 0) ShellExecuteW(nullptr, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
            CoTaskMemFree(uri);
            return S_OK;
        }).Get(), &token);

    g_view->AddScriptToExecuteOnDocumentCreated(
        L"for (const e of ['error', 'unhandledrejection']) addEventListener(e, () => { window.scriptFailed = true })", nullptr);
    if (g_store->HasDownload()) SetTimer(nullptr, 0, 1000, WatchDownload);
    if (!g_selfTest.empty()) SetTimer(nullptr, 0, 15000, SelfTest);
    return g_view->Navigate((kOrigin + L"index.html").c_str());
}

static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM w, LPARAM l) {
    switch (message) {
    case WM_SIZE:
        if (g_controller) {
            RECT bounds;
            GetClientRect(window, &bounds);
            g_controller->put_IsVisible(w != SIZE_MINIMIZED);
            g_controller->put_Bounds(bounds);
        }
        return 0;
    case WM_SETFOCUS:
        if (g_controller) g_controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        return 0;
    case WM_DPICHANGED: {
        const RECT* r = reinterpret_cast<const RECT*>(l);
        SetWindowPos(window, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {420, 600};
        return 0;
    case WM_CLOSE:
        if (g_controller) g_controller->Close();  // lets the page save the unfinished exam
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    int count = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (count == 3 && !wcscmp(arguments[1], L"--self-test")) g_selfTest = arguments[2];
    LocalFree(arguments);

    WNDCLASSEXW type = {sizeof type};
    type.lpfnWndProc = WindowProc;
    type.hInstance = instance;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    type.hbrBackground = CreateSolidBrush(RGB(38, 13, 38));
    type.lpszClassName = L"ThiThuLSD";
    RegisterClassExW(&type);
    const int dpi = GetDpiForSystem();
    g_window = CreateWindowExW(0, type.lpszClassName, kTitle, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                               MulDiv(1280, dpi, 96), MulDiv(800, dpi, 96), nullptr, nullptr, instance, nullptr);
    ShowWindow(g_window, show);

    PWSTR local = nullptr;
    SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local);
    std::wstring data = std::wstring(local) + L"\\ThiThuLSD";
    CoTaskMemFree(local);
    std::wstring source = L"https://ibuonphuqa795.github.io/thi-thu-lich-su-dang/";
    if (!g_selfTest.empty()) {  // tests use a local web server
        wchar_t address[256];
        const DWORD length = GetEnvironmentVariableW(L"TEST_SOURCE", address, ARRAYSIZE(address));
        source = length && length < ARRAYSIZE(address) ? address : L"";
    }
    g_store = std::make_unique<ExamStore>(data + L"\\exam", ReadEmbedded("index.html").value_or(""), source);
    if (!source.empty()) g_store->StartUpdates();
    HRESULT started = CreateCoreWebView2EnvironmentWithOptions(nullptr, data.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([](HRESULT result, ICoreWebView2Environment* env) -> HRESULT {
            if (FAILED(result) || !env) Fail(L"Không khởi động được WebView2.");
            ComPtr<ICoreWebView2Environment> keep = env;
            return env->CreateCoreWebView2Controller(g_window, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [keep](HRESULT r, ICoreWebView2Controller* c) { return OnController(keep.Get(), r, c); }).Get());
        }).Get());
    if (FAILED(started)) Fail(L"Máy này chưa có Microsoft Edge WebView2 Runtime.\nHãy cài từ trang chính thức của Microsoft rồi mở lại.");

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
