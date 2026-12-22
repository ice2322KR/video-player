// Video Player - 작고 빠른 Windows 동영상 플레이어 (Win32 + libmpv)
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <GL/gl.h>
#include <string>
#include <vector>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "opengl32.lib")
#pragma comment(lib, "dwmapi.lib")

// ---------- libmpv 동적 로딩 ----------
typedef struct mpv_handle mpv_handle;
typedef struct mpv_render_context mpv_render_context;
struct mpv_event { int event_id; int error; uint64_t reply_userdata; void* data; };
struct mpv_event_end_file { int reason; int error; int64_t playlist_entry_id; int64_t playlist_insert_id; int playlist_insert_num_entries; };
struct mpv_render_param { int type; void* data; };
struct mpv_opengl_init_params { void* (*get_proc_address)(void*, const char*); void* get_proc_address_ctx; };
struct mpv_opengl_fbo { int fbo; int w; int h; int internal_format; };

enum { MPV_FORMAT_FLAG = 3, MPV_FORMAT_INT64 = 4, MPV_FORMAT_DOUBLE = 5 };
enum { MPV_EVENT_END_FILE = 7, MPV_EVENT_FILE_LOADED = 8 };
enum { MPV_RENDER_PARAM_API_TYPE = 1, MPV_RENDER_PARAM_OPENGL_INIT_PARAMS = 2,
       MPV_RENDER_PARAM_OPENGL_FBO = 3, MPV_RENDER_PARAM_FLIP_Y = 4,
       MPV_RENDER_PARAM_ADVANCED_CONTROL = 10 };
#define MPV_RENDER_API_TYPE_OPENGL "opengl"

static HMODULE g_mpvDll = nullptr;
static mpv_handle* (*p_mpv_create)() = nullptr;
static int (*p_mpv_initialize)(mpv_handle*) = nullptr;
static void (*p_mpv_terminate_destroy)(mpv_handle*) = nullptr;
static int (*p_mpv_set_option_string)(mpv_handle*, const char*, const char*) = nullptr;
static int (*p_mpv_command)(mpv_handle*, const char**) = nullptr;
static int (*p_mpv_set_property)(mpv_handle*, const char*, int, void*) = nullptr;
static int (*p_mpv_get_property)(mpv_handle*, const char*, int, void*) = nullptr;
static mpv_event* (*p_mpv_wait_event)(mpv_handle*, double) = nullptr;
static int (*p_mpv_render_context_create)(mpv_render_context**, mpv_handle*, mpv_render_param*) = nullptr;
static void (*p_mpv_render_context_set_update_callback)(mpv_render_context*, void (*)(void*), void*) = nullptr;
static int (*p_mpv_render_context_render)(mpv_render_context*, mpv_render_param*) = nullptr;
static void (*p_mpv_render_context_report_swap)(mpv_render_context*) = nullptr;
static void (*p_mpv_render_context_free)(mpv_render_context*) = nullptr;

template <typename T> static bool loadFn(T& fn, const char* name) {
    fn = (T)GetProcAddress(g_mpvDll, name);
    return fn != nullptr;
}
static bool loadMpv() {
    g_mpvDll = LoadLibraryW(L"libmpv-2.dll");
    if (!g_mpvDll) g_mpvDll = LoadLibraryW(L"mpv-2.dll");
    if (!g_mpvDll) return false;
    return loadFn(p_mpv_create, "mpv_create") &&
           loadFn(p_mpv_initialize, "mpv_initialize") &&
           loadFn(p_mpv_terminate_destroy, "mpv_terminate_destroy") &&
           loadFn(p_mpv_set_option_string, "mpv_set_option_string") &&
           loadFn(p_mpv_command, "mpv_command") &&
           loadFn(p_mpv_set_property, "mpv_set_property") &&
           loadFn(p_mpv_get_property, "mpv_get_property") &&
           loadFn(p_mpv_wait_event, "mpv_wait_event") &&
           loadFn(p_mpv_render_context_create, "mpv_render_context_create") &&
           loadFn(p_mpv_render_context_set_update_callback, "mpv_render_context_set_update_callback") &&
           loadFn(p_mpv_render_context_render, "mpv_render_context_render") &&
           loadFn(p_mpv_render_context_report_swap, "mpv_render_context_report_swap") &&
           loadFn(p_mpv_render_context_free, "mpv_render_context_free");
}

// ---------- 유틸 ----------
static std::string toUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
static std::wstring lowerExt(const std::wstring& p) {
    size_t d = p.find_last_of(L'.');
    if (d == std::wstring::npos) return {};
    std::wstring e = p.substr(d + 1);
    for (auto& c : e) c = (wchar_t)towlower(c);
    return e;
}
static bool isVideoFile(const std::wstring& p) {
    static const wchar_t* exts[] = {L"mp4",L"mkv",L"avi",L"mov",L"webm",L"wmv",L"flv",L"m4v",
        L"mpg",L"mpeg",L"ts",L"m2ts",L"mts",L"3gp",L"ogv",L"vob",L"rmvb",L"asf",L"divx",L"f4v",L"m3u8"};
    std::wstring e = lowerExt(p);
    for (auto x : exts) if (e == x) return true;
    return false;
}
static std::wstring fmtTime(double sec) {
    if (sec < 0 || std::isnan(sec)) sec = 0;
    int t = (int)sec, h = t / 3600, m = (t % 3600) / 60, s = t % 60;
    wchar_t buf[32];
    if (h > 0) swprintf(buf, 32, L"%d:%02d:%02d", h, m, s);
    else swprintf(buf, 32, L"%02d:%02d", m, s);
    return buf;
}
static double clampd(double v, double lo, double hi) { return std::min(hi, std::max(lo, v)); }
static std::wstring dirOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return (slash == std::wstring::npos) ? L"." : path.substr(0, slash);
}
static std::wstring nameOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return (slash == std::wstring::npos) ? path : path.substr(slash + 1);
}
static const wchar_t* DEFAULT_DIR = L"D:\\downloads";
static bool ensureDefaultDir() {
    DWORD attr = GetFileAttributesW(DEFAULT_DIR);
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) return true;
    return CreateDirectoryW(DEFAULT_DIR, nullptr) != 0 ||
           GetFileAttributesW(DEFAULT_DIR) != INVALID_FILE_ATTRIBUTES;
}

// ---------- 전역 상태 ----------
static HWND g_main = nullptr, g_bar = nullptr, g_panel = nullptr, g_list = nullptr;
static HDC g_dc = nullptr;
static HGLRC g_glrc = nullptr;
static mpv_handle* g_mpv = nullptr;
static mpv_render_context* g_render = nullptr;
static std::vector<std::wstring> g_playlist;
static int g_index = -1;
static bool g_loaded = false, g_paused = true, g_muted = false, g_fullscreen = false;
static double g_timePos = 0, g_duration = 0, g_volume = 80, g_speed = 1.0;
static double g_brightness = 0, g_contrast = 0, g_gamma = 0;
static int g_corner = -1; // 0 좌상 1 우상 2 우하 3 좌하
static DWORD g_lastMouse = 0;
static POINT g_lastCursorPos = {-1, -1};
static bool g_barVisible = true, g_panelVisible = false, g_listVisible = false;
struct ListEntry { std::wstring path; bool isDir; bool isParent; };
static std::vector<ListEntry> g_listFiles;
static std::wstring g_listDir;
static int g_listScroll = 0, g_listHover = -1;
static RECT g_savedRect = {};
static RECT g_normalRect = {};
static bool g_cornerMode = false;
static DWORD g_lastEsc = 0;
static int g_lastShownSecond = -1;
static bool g_lastShownPaused = true;
static LONG g_savedStyle = 0;
static int g_dragMode = 0; // 1 탐색 2 볼륨 3 패널 슬라이더
static int g_dragSlider = -1;
static HFONT g_font = nullptr, g_fontSmall = nullptr, g_fontBig = nullptr;
static HFONT g_fontBar = nullptr, g_fontBarSmall = nullptr;
static const int BAR_H = 80, PANEL_W = 300, PANEL_H = 218;
static const UINT WM_MPV_UPDATE = WM_APP + 1;

static void mpvCmd(std::initializer_list<const char*> args) {
    std::vector<const char*> v(args);
    v.push_back(nullptr);
    if (g_mpv) p_mpv_command(g_mpv, v.data());
}
static void mpvSetDouble(const char* name, double v) { if (g_mpv) p_mpv_set_property(g_mpv, name, MPV_FORMAT_DOUBLE, &v); }
static void mpvSetFlag(const char* name, int v) { if (g_mpv) p_mpv_set_property(g_mpv, name, MPV_FORMAT_FLAG, &v); }
static double mpvGetDouble(const char* name, double def = 0) {
    double v = def;
    if (g_mpv && p_mpv_get_property(g_mpv, name, MPV_FORMAT_DOUBLE, &v) < 0) return def;
    return v;
}
static int mpvGetFlag(const char* name, int def = 0) {
    int v = def;
    if (g_mpv && p_mpv_get_property(g_mpv, name, MPV_FORMAT_FLAG, &v) < 0) return def;
    return v;
}
static void showBar(bool show = true);
static void toggleList(bool forceShow = false);
static void refreshBar();
static void closeList();
static void layoutChildren();
static void updateTitle();

// ---------- 재생 목록 ----------
static void buildPlaylist(const std::wstring& file) {
    g_playlist.clear(); g_index = -1;
    size_t slash = file.find_last_of(L"\\/");
    std::wstring dir = (slash == std::wstring::npos) ? L"." : file.substr(0, slash);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring name = fd.cFileName;
            if (isVideoFile(name)) g_playlist.push_back(dir + L"\\" + name);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::sort(g_playlist.begin(), g_playlist.end(),
              [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    for (int i = 0; i < (int)g_playlist.size(); i++)
        if (_wcsicmp(g_playlist[i].c_str(), file.c_str()) == 0) { g_index = i; break; }
    if (g_index < 0) { g_playlist.push_back(file); g_index = (int)g_playlist.size() - 1; }
}
static void playIndex(int idx) {
    if (idx < 0 || idx >= (int)g_playlist.size() || !g_mpv) return;
    g_index = idx;
    std::string path = toUtf8(g_playlist[idx]);
    const char* args[] = {"loadfile", path.c_str(), nullptr};
    p_mpv_command(g_mpv, args);
    g_loaded = true;
    updateTitle();
    showBar(); refreshBar();
}
static void openFile(const std::wstring& file) {
    buildPlaylist(file);
    playIndex(g_index);
}
static void playNext(int delta) {
    if (g_playlist.empty()) return;
    int n = g_index + delta;
    if (n < 0 || n >= (int)g_playlist.size()) return;
    playIndex(n);
}
static void togglePause() {
    if (!g_loaded) return;
    mpvCmd({"cycle", "pause"});
}
static void seekBy(double sec) {
    if (!g_loaded) return;
    std::string s = std::to_string(sec);
    mpvCmd({"seek", s.c_str(), "relative"});
    showBar();
}
static void setSpeed(double v) {
    g_speed = clampd(v, 0.25, 3.0);
    mpvSetDouble("speed", g_speed);
    showBar(); refreshBar();
}
static void setVolume(double v) {
    g_volume = clampd(v, 0, 130);
    mpvSetDouble("volume", g_volume);
    if (g_muted && g_volume > 0) { g_muted = false; mpvSetFlag("mute", 0); }
    showBar(); refreshBar();
}
static void applyAdjust() {
    mpvSetDouble("brightness", g_brightness);
    mpvSetDouble("contrast", g_contrast);
    mpvSetDouble("gamma", g_gamma);
}
static void updateTitle() {
    std::wstring title = L"Video Player";
    if (g_index >= 0 && g_index < (int)g_playlist.size()) {
        const std::wstring& p = g_playlist[g_index];
        size_t s = p.find_last_of(L"\\/");
        title = (s == std::wstring::npos ? p : p.substr(s + 1)) + L" - Video Player";
    }
    SetWindowTextW(g_main, title.c_str());
}

// ---------- 창 배치: 전체화면 / 귀퉁이 ----------
static void setFullscreen(bool fs) {
    if (fs == g_fullscreen) return;
    g_fullscreen = fs;
    if (fs) {
        GetWindowRect(g_main, &g_savedRect);
        g_savedStyle = GetWindowLongW(g_main, GWL_STYLE);
        HMONITOR mon = MonitorFromWindow(g_main, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = {sizeof(mi)};
        GetMonitorInfoW(mon, &mi);
        SetWindowLongW(g_main, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(g_main, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED);
    } else {
        SetWindowLongW(g_main, GWL_STYLE, g_savedStyle);
        SetWindowPos(g_main, nullptr, g_savedRect.left, g_savedRect.top,
                     g_savedRect.right - g_savedRect.left,
                     g_savedRect.bottom - g_savedRect.top, SWP_FRAMECHANGED | SWP_NOZORDER);
    }
    layoutChildren();
    showBar();
}
static void moveToCorner() {
    if (g_fullscreen) setFullscreen(false);
    if (!g_cornerMode) { GetWindowRect(g_main, &g_normalRect); g_cornerMode = true; }
    g_corner = (g_corner + 1) % 4;
    HMONITOR mon = MonitorFromWindow(g_main, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    RECT wa = mi.rcWork;
    int w = (wa.right - wa.left) / 2;
    int h = (wa.bottom - wa.top) / 2;
    int x = (g_corner == 1 || g_corner == 2) ? wa.right - w : wa.left;
    int y = (g_corner >= 2) ? wa.bottom - h : wa.top;
    ShowWindow(g_main, SW_RESTORE);
    SetWindowPos(g_main, HWND_TOPMOST, x, y, w, h, SWP_SHOWWINDOW);
    // 잠시 최상위 유지 후 해제 (다른 창 작업을 방해하지 않도록)
    SetTimer(g_main, 99, 300, nullptr);
    layoutChildren();
    showBar();
}
static void restoreNormalSize() {
    if (g_fullscreen) { setFullscreen(false); return; }
    if (g_cornerMode) {
        g_cornerMode = false;
        g_corner = -1;
        ShowWindow(g_main, SW_RESTORE);
        SetWindowPos(g_main, HWND_NOTOPMOST, g_normalRect.left, g_normalRect.top,
                     g_normalRect.right - g_normalRect.left,
                     g_normalRect.bottom - g_normalRect.top, SWP_SHOWWINDOW);
        layoutChildren();
        showBar(); refreshBar();
    }
}
static void layoutChildren() {
    if (!g_main) return;
    RECT rc; GetClientRect(g_main, &rc);
    int W = rc.right, H = rc.bottom;
    if (g_bar) MoveWindow(g_bar, 0, H - BAR_H, W, BAR_H, FALSE);
    if (g_panel) MoveWindow(g_panel, std::max(8, W - PANEL_W - 12), H - BAR_H - PANEL_H - 10, PANEL_W, PANEL_H, FALSE);
    if (g_list) {
        int lw = std::min(360, std::max(240, W * 2 / 5));
        MoveWindow(g_list, W - lw, 0, lw, std::max(0, H - BAR_H), FALSE);
    }
    InvalidateRect(g_main, nullptr, FALSE);
}

static void drawRoundRect(HDC dc, RECT r, COLORREF fill);
static void drawTextC(HDC dc, const std::wstring& t, RECT r, COLORREF color, HFONT font);
static void drawSlider(HDC dc, RECT r, double frac, COLORREF accent);
// ---------- 상태/컨트롤 바 표시 ----------
static void showBar(bool show) {
    if (show) {
        g_lastMouse = GetTickCount();
        if (!g_barVisible) {
            g_barVisible = true;
            ShowWindow(g_bar, SW_SHOWNA);
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            InvalidateRect(g_bar, nullptr, FALSE);
        }
        // 이미 보이는 상태에서는 다시 그리지 않음 (떨림 방지)
    } else if (g_barVisible) {
        g_barVisible = false;
        ShowWindow(g_bar, SW_HIDE);
        if (g_panelVisible) { g_panelVisible = false; ShowWindow(g_panel, SW_HIDE); }
        SetCursor(nullptr);
    }
}
// 커서가 실제로 움직였을 때만 true. 창 표시/숨김 변화로 발생하는
// 가짜 WM_MOUSEMOVE(같은 좌표)가 자동 숨김 타이머를 리셋하지 않게 한다.
static bool cursorMoved() {
    POINT pt; GetCursorPos(&pt);
    if (pt.x == g_lastCursorPos.x && pt.y == g_lastCursorPos.y) return false;
    g_lastCursorPos = pt;
    return true;
}
static void refreshBar() {  // 표시 내용이 바뀐 경우에만 호출
    if (g_barVisible && g_bar) InvalidateRect(g_bar, nullptr, FALSE);
    if (g_panelVisible && g_panel) InvalidateRect(g_panel, nullptr, FALSE);
}
static void togglePanel() {
    g_panelVisible = !g_panelVisible;
    ShowWindow(g_panel, g_panelVisible ? SW_SHOWNA : SW_HIDE);
    if (g_panelVisible) { showBar(); InvalidateRect(g_panel, nullptr, FALSE); }
}

// ---------- 우클릭 파일 목록 ----------
static const int LIST_HEADER_H = 52, LIST_ITEM_H = 36;
static std::wstring joinPath(const std::wstring& dir, const std::wstring& name) {
    if (dir.empty()) return name;
    wchar_t last = dir.back();
    if (last == L'\\' || last == L'/') return dir + name;
    return dir + L"\\" + name;
}
static std::wstring parentDirOf(const std::wstring& dir) {
    std::wstring d = dir;
    while (d.size() > 3 && (d.back() == L'\\' || d.back() == L'/')) d.pop_back();
    size_t slash = d.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return L"";
    if (slash == 2 && d.size() >= 2 && d[1] == L':') return d.substr(0, 3); // D:\\downloads -> D:\\
    if (slash == 0) return L"";
    std::wstring parent = d.substr(0, slash);
    if (parent.size() == 2 && parent[1] == L':') parent += L"\\";
    if (parent == d) return L"";
    return parent;
}
static void loadListDir(const std::wstring& dir) {
    g_listDir = dir;
    while (g_listDir.size() > 3 && (g_listDir.back() == L'\\' || g_listDir.back() == L'/'))
        g_listDir.pop_back();
    std::vector<ListEntry> dirs, files;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(joinPath(g_listDir, L"*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring name = fd.cFileName;
            if (name == L"." || name == L"..") continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) continue;
                dirs.push_back({joinPath(g_listDir, name), true, false});
            } else if (isVideoFile(name)) {
                files.push_back({joinPath(g_listDir, name), false, false});
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    auto byName = [](const ListEntry& a, const ListEntry& b) {
        return _wcsicmp(a.path.c_str(), b.path.c_str()) < 0;
    };
    std::sort(dirs.begin(), dirs.end(), byName);
    std::sort(files.begin(), files.end(), byName);
    g_listFiles.clear();
    std::wstring parent = parentDirOf(g_listDir);
    if (!parent.empty()) g_listFiles.push_back({parent, true, true});
    g_listFiles.insert(g_listFiles.end(), dirs.begin(), dirs.end());
    g_listFiles.insert(g_listFiles.end(), files.begin(), files.end());
    g_listScroll = 0; g_listHover = -1;
    // 현재 파일이 보이도록 스크롤
    if (g_index >= 0 && g_index < (int)g_playlist.size()) {
        for (int i = 0; i < (int)g_listFiles.size(); i++)
            if (!g_listFiles[i].isDir &&
                _wcsicmp(g_listFiles[i].path.c_str(), g_playlist[g_index].c_str()) == 0) {
                g_listScroll = std::max(0, i - 3);
                break;
            }
    }
}
static void populateList() {
    if (g_loaded && g_index >= 0 && g_index < (int)g_playlist.size())
        loadListDir(dirOf(g_playlist[g_index]));
    else {
        ensureDefaultDir();
        loadListDir(DEFAULT_DIR);
    }
}
static void goParentList() {
    std::wstring parent = parentDirOf(g_listDir);
    if (!parent.empty()) {
        loadListDir(parent);
        InvalidateRect(g_list, nullptr, FALSE);
    }
}
static void closeList() {
    if (!g_listVisible) return;
    g_listVisible = false;
    if (g_list) ShowWindow(g_list, SW_HIDE);
    if (g_main) SetFocus(g_main);
}
static void toggleList(bool forceShow) {
    if (g_listVisible && !forceShow) { closeList(); return; }
    populateList();
    g_listVisible = true;
    layoutChildren();
    ShowWindow(g_list, SW_SHOWNA);
    BringWindowToTop(g_list);
    showBar();
    InvalidateRect(g_list, nullptr, FALSE);
}
static int listVisibleCount(HWND hwnd) {
    RECT rc; GetClientRect(hwnd, &rc);
    return std::max(1, (int)(rc.bottom - LIST_HEADER_H) / LIST_ITEM_H);
}
static void paintList(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC dc0 = BeginPaint(hwnd, &ps);
    RECT rc; GetClientRect(hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    HDC dc = CreateCompatibleDC(dc0);
    HBITMAP bmp = CreateCompatibleBitmap(dc0, W, H);
    SelectObject(dc, bmp);
    HBRUSH bg = CreateSolidBrush(RGB(16, 16, 20));
    FillRect(dc, &rc, bg); DeleteObject(bg);
    // 왼쪽 경계선
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(52, 52, 62));
    HGDIOBJ op = SelectObject(dc, pen);
    MoveToEx(dc, 0, 0, nullptr); LineTo(dc, 0, H);
    SelectObject(dc, op); DeleteObject(pen);
    SetBkMode(dc, TRANSPARENT);
    RECT hr = {16, 6, W - 12, 30};
    SetTextColor(dc, RGB(240, 240, 245)); SelectObject(dc, g_font);
    DrawTextW(dc, L"파일 목록", -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    RECT dr = {16, 28, W - 12, LIST_HEADER_H};
    SetTextColor(dc, RGB(150, 150, 162)); SelectObject(dc, g_fontSmall);
    DrawTextW(dc, g_listDir.c_str(), -1, &dr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);
    int count = listVisibleCount(hwnd);
    int maxScroll = std::max(0, (int)g_listFiles.size() - count);
    g_listScroll = std::min(g_listScroll, maxScroll);
    bool hasVideo = false;
    for (auto& e : g_listFiles) if (!e.isDir) { hasVideo = true; break; }
    if (!hasVideo) {
        RECT er = {16, H - 56, W - 16, H - 8};
        SetTextColor(dc, RGB(170, 170, 180)); SelectObject(dc, g_fontSmall);
        DrawTextW(dc, L"이 폴더에 동영상 파일이 없습니다.", -1, &er,
                  DT_LEFT | DT_TOP | DT_WORDBREAK);
    }
    std::wstring current;
    if (g_index >= 0 && g_index < (int)g_playlist.size()) current = g_playlist[g_index];
    for (int row = 0; row < count; row++) {
        int i = g_listScroll + row;
        if (i >= (int)g_listFiles.size()) break;
        RECT ir = {6, LIST_HEADER_H + row * LIST_ITEM_H, W - 6,
                   LIST_HEADER_H + (row + 1) * LIST_ITEM_H};
        const ListEntry& e = g_listFiles[i];
        bool isCurrent = !e.isDir && !current.empty() &&
            _wcsicmp(e.path.c_str(), current.c_str()) == 0;
        if (isCurrent) drawRoundRect(dc, ir, RGB(0, 110, 220));
        else if (i == g_listHover) drawRoundRect(dc, ir, RGB(40, 40, 50));
        RECT tr = {ir.left + 12, ir.top, ir.right - 8, ir.bottom};
        SetTextColor(dc, isCurrent ? RGB(255, 255, 255)
                                   : e.isDir ? RGB(255, 205, 110) : RGB(225, 225, 232));
        SelectObject(dc, g_fontSmall);
        std::wstring label = e.isParent ? L"⬆  상위 폴더 (..)"
                             : e.isDir  ? L"📁  " + nameOf(e.path)
                             : (isCurrent ? L"▶  " : L"") + nameOf(e.path);
        DrawTextW(dc, label.c_str(), -1, &tr,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    // 스크롤바
    if ((int)g_listFiles.size() > count) {
        int trackH = H - LIST_HEADER_H - 8;
        int thumbH = std::max(30, trackH * count / (int)g_listFiles.size());
        int thumbY = LIST_HEADER_H + 4 +
            (maxScroll > 0 ? (trackH - thumbH) * g_listScroll / maxScroll : 0);
        RECT sb = {W - 7, thumbY, W - 3, thumbY + thumbH};
        drawRoundRect(dc, sb, RGB(90, 90, 104));
    }
    BitBlt(dc0, 0, 0, W, H, dc, 0, 0, SRCCOPY);
    DeleteObject(bmp); DeleteDC(dc);
    EndPaint(hwnd, &ps);
}
static LRESULT CALLBACK ListProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paintList(hwnd); return 0;
    case WM_MOUSEMOVE: {
        if (cursorMoved()) showBar();
        int y = GET_Y_LPARAM(lp);
        int row = (y - LIST_HEADER_H) / LIST_ITEM_H;
        int idx = (y >= LIST_HEADER_H) ? g_listScroll + row : -1;
        if (idx >= (int)g_listFiles.size()) idx = -1;
        if (idx != g_listHover) { g_listHover = idx; InvalidateRect(hwnd, nullptr, FALSE); }
        TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        g_listHover = -1; InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        int count = listVisibleCount(hwnd);
        int maxScroll = std::max(0, (int)g_listFiles.size() - count);
        g_listScroll = std::min(maxScroll, std::max(0, g_listScroll + (delta > 0 ? -3 : 3)));
        showBar();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int y = GET_Y_LPARAM(lp);
        if (y >= LIST_HEADER_H) {
            int idx = g_listScroll + (y - LIST_HEADER_H) / LIST_ITEM_H;
            if (idx >= 0 && idx < (int)g_listFiles.size()) {
                ListEntry e = g_listFiles[idx];
                if (e.isDir) {
                    loadListDir(e.path);
                } else {
                    openFile(e.path);
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        showBar();
        return 0;
    }
    case WM_RBUTTONDOWN:
        closeList();
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) closeList();
        else if (wp == VK_BACK) goParentList();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------- 컨트롤 바 ----------
struct BarLayout {
    RECT seek, prev, play, next, time, volIcon, vol, speed, adjust, corner, full;
};
static BarLayout barLayout(int W) {
    BarLayout L;
    L.seek = {16, 10, W - 16, 26};
    int y = 34, h = 40;
    L.prev = {12, y, 58, y + h};
    L.play = {62, y, 120, y + h};
    L.next = {124, y, 170, y + h};
    L.full = {W - 66, y, W - 12, y + h};
    L.corner = {W - 152, y, W - 70, y + h};
    L.adjust = {W - 222, y, W - 156, y + h};
    L.speed = {W - 292, y, W - 226, y + h};
    if (W >= 860) {
        L.time = {180, y, 400, y + h};
        L.vol = {W - 432, y + 10, W - 302, y + 30};
        L.volIcon = {W - 482, y, W - 436, y + h};
    } else {
        L.time = {180, y, std::max(180, W - 300), y + h};
        L.vol = {0, 0, 0, 0};
        L.volIcon = {0, 0, 0, 0};
    }
    return L;
}
static void drawRoundRect(HDC dc, RECT r, COLORREF fill) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, fill);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, 8, 8);
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(br); DeleteObject(pen);
}
static void drawTextC(HDC dc, const std::wstring& t, RECT r, COLORREF color, HFONT font) {
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    SelectObject(dc, font);
    DrawTextW(dc, t.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
static void drawSlider(HDC dc, RECT r, double frac, COLORREF accent) {
    int cy = (r.top + r.bottom) / 2;
    RECT track = {r.left, cy - 3, r.right, cy + 3};
    drawRoundRect(dc, track, RGB(70, 70, 78));
    int fx = r.left + (int)((r.right - r.left) * clampd(frac, 0, 1));
    if (fx > r.left) { RECT f = {r.left, cy - 3, fx, cy + 3}; drawRoundRect(dc, f, accent); }
    HBRUSH br = CreateSolidBrush(RGB(240, 240, 245));
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(240, 240, 245));
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
    Ellipse(dc, fx - 7, cy - 7, fx + 7, cy + 7);
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(br); DeleteObject(pen);
}
static void paintBar(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC dc0 = BeginPaint(hwnd, &ps);
    RECT rc; GetClientRect(hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    HDC dc = CreateCompatibleDC(dc0);
    HBITMAP bmp = CreateCompatibleBitmap(dc0, W, H);
    SelectObject(dc, bmp);
    HBRUSH bg = CreateSolidBrush(RGB(18, 18, 22));
    FillRect(dc, &rc, bg); DeleteObject(bg);
    BarLayout L = barLayout(W);
    double frac = (g_duration > 0) ? g_timePos / g_duration : 0;
    drawSlider(dc, L.seek, frac, RGB(0, 140, 255));
    COLORREF white = RGB(240, 240, 245), dim = RGB(170, 170, 180);
    drawTextC(dc, L"◀◀", L.prev, white, g_fontBar);
    drawTextC(dc, g_paused ? L"▶" : L"❚❚", L.play, white, g_fontBig);
    drawTextC(dc, L"▶▶", L.next, white, g_fontBar);
    std::wstring time = fmtTime(g_timePos) + L" / " + fmtTime(g_duration);
    RECT tr = L.time;
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, white); SelectObject(dc, g_fontBarSmall);
    DrawTextW(dc, time.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (L.volIcon.right > L.volIcon.left) drawTextC(dc, g_muted ? L"무음" : L"소리", L.volIcon, white, g_fontBarSmall);
    if (L.vol.right > L.vol.left) drawSlider(dc, L.vol, g_muted ? 0 : g_volume / 130.0, RGB(0, 200, 160));
    wchar_t spd[16]; swprintf(spd, 16, L"%.2gx", g_speed);
    drawTextC(dc, spd, L.speed, white, g_fontBarSmall);
    drawTextC(dc, L"명암", L.adjust, white, g_fontBarSmall);
    drawTextC(dc, L"귀퉁이", L.corner, white, g_fontBarSmall);
    drawTextC(dc, g_fullscreen ? L"창" : L"전체", L.full, white, g_fontBarSmall);
    BitBlt(dc0, 0, 0, W, H, dc, 0, 0, SRCCOPY);
    DeleteObject(bmp); DeleteDC(dc);
    EndPaint(hwnd, &ps);
}
static bool inRect(const RECT& r, int x, int y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
static void barSeekTo(int x, int W) {
    BarLayout L = barLayout(W);
    double frac = clampd((double)(x - L.seek.left) / std::max(1, (int)(L.seek.right - L.seek.left)), 0, 1);
    if (g_duration > 0) {
        mpvSetDouble("time-pos", frac * g_duration);
        g_timePos = frac * g_duration;
    }
}
static void barVolTo(int x, int W) {
    BarLayout L = barLayout(W);
    double frac = clampd((double)(x - L.vol.left) / std::max(1, (int)(L.vol.right - L.vol.left)), 0, 1);
    setVolume(frac * 130.0);
}
static LRESULT CALLBACK BarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    RECT rc; GetClientRect(hwnd, &rc);
    int W = rc.right;
    BarLayout L = barLayout(W);
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paintBar(hwnd); return 0;
    case WM_MOUSEMOVE: {
        if (cursorMoved()) showBar();
        int x = GET_X_LPARAM(lp);
        if (g_dragMode == 1) { barSeekTo(x, W); InvalidateRect(hwnd, nullptr, FALSE); }
        else if (g_dragMode == 2) { barVolTo(x, W); InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        SetCapture(hwnd);
        if (inRect(L.seek, x, y)) { g_dragMode = 1; barSeekTo(x, W); }
        else if (inRect(L.vol, x, y)) { g_dragMode = 2; barVolTo(x, W); }
        else if (inRect(L.play, x, y)) togglePause();
        else if (inRect(L.prev, x, y)) playNext(-1);
        else if (inRect(L.next, x, y)) playNext(1);
        else if (inRect(L.volIcon, x, y)) { g_muted = !g_muted; mpvSetFlag("mute", g_muted ? 1 : 0); }
        else if (inRect(L.speed, x, y) || inRect(L.adjust, x, y)) togglePanel();
        else if (inRect(L.corner, x, y)) moveToCorner();
        else if (inRect(L.full, x, y)) setFullscreen(!g_fullscreen);
        showBar();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: g_dragMode = 0; ReleaseCapture(); g_lastMouse = GetTickCount(); return 0;
    case WM_RBUTTONDOWN: toggleList(); return 0;
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (GetKeyState(VK_CONTROL) & 0x8000) setSpeed(g_speed + (delta > 0 ? 0.1 : -0.1));
        else setVolume(g_volume + (delta > 0 ? 5 : -5));
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------- 명암/속도 패널 ----------
struct PanelRow { const wchar_t* label; double* value; double lo, hi; const wchar_t* unit; };
static PanelRow panelRows[4] = {
    {L"속도", &g_speed, 0.25, 3.0, L"x"},
    {L"밝기", &g_brightness, -100, 100, L""},
    {L"대비", &g_contrast, -100, 100, L""},
    {L"감마", &g_gamma, -100, 100, L""},
};
static RECT panelSliderRect(int i) { return {86, 34 + i * 40, PANEL_W - 64, 34 + i * 40 + 22}; }
static RECT panelResetRect() { return {PANEL_W - 92, PANEL_H - 40, PANEL_W - 14, PANEL_H - 12}; }
static void panelApply(int i) {
    if (i == 0) mpvSetDouble("speed", g_speed);
    else applyAdjust();
}
static void paintPanel(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC dc0 = BeginPaint(hwnd, &ps);
    RECT rc; GetClientRect(hwnd, &rc);
    HDC dc = CreateCompatibleDC(dc0);
    HBITMAP bmp = CreateCompatibleBitmap(dc0, rc.right, rc.bottom);
    SelectObject(dc, bmp);
    drawRoundRect(dc, rc, RGB(26, 26, 32));
    RECT title = {14, 6, 200, 30};
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(240, 240, 245)); SelectObject(dc, g_font);
    DrawTextW(dc, L"속도 · 명암 조절", -1, &title, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    for (int i = 0; i < 4; i++) {
        PanelRow& r = panelRows[i];
        RECT lr = {14, 34 + i * 40, 82, 34 + i * 40 + 22};
        SetTextColor(dc, RGB(200, 200, 210)); SelectObject(dc, g_fontSmall);
        DrawTextW(dc, r.label, -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        double frac = (*r.value - r.lo) / (r.hi - r.lo);
        drawSlider(dc, panelSliderRect(i), frac, RGB(0, 140, 255));
        wchar_t buf[24];
        if (i == 0) swprintf(buf, 24, L"%.2gx", *r.value);
        else swprintf(buf, 24, L"%.0f", *r.value);
        RECT vr = {PANEL_W - 60, 34 + i * 40, PANEL_W - 10, 34 + i * 40 + 22};
        SetTextColor(dc, RGB(240, 240, 245));
        DrawTextW(dc, buf, -1, &vr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
    RECT rr = panelResetRect();
    drawRoundRect(dc, rr, RGB(52, 52, 62));
    drawTextC(dc, L"초기화", rr, RGB(240, 240, 245), g_fontSmall);
    BitBlt(dc0, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    DeleteObject(bmp); DeleteDC(dc);
    EndPaint(hwnd, &ps);
}
static void panelSetFromX(int i, int x) {
    RECT r = panelSliderRect(i);
    double frac = clampd((double)(x - r.left) / std::max(1, (int)(r.right - r.left)), 0, 1);
    PanelRow& row = panelRows[i];
    *row.value = row.lo + frac * (row.hi - row.lo);
    if (i > 0) *row.value = std::round(*row.value);
    panelApply(i);
}
static LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paintPanel(hwnd); return 0;
    case WM_MOUSEMOVE:
        if (cursorMoved()) showBar();
        if (g_dragMode == 3 && g_dragSlider >= 0) {
            panelSetFromX(g_dragSlider, GET_X_LPARAM(lp));
            InvalidateRect(hwnd, nullptr, FALSE);
            InvalidateRect(g_bar, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        SetCapture(hwnd);
        if (inRect(panelResetRect(), x, y)) {
            g_speed = 1.0; g_brightness = g_contrast = g_gamma = 0;
            mpvSetDouble("speed", 1.0); applyAdjust();
        } else {
            for (int i = 0; i < 4; i++) {
                RECT r = panelSliderRect(i);
                RECT hit = {r.left - 6, r.top - 8, r.right + 6, r.bottom + 8};
                if (inRect(hit, x, y)) { g_dragMode = 3; g_dragSlider = i; panelSetFromX(i, x); break; }
            }
        }
        showBar();
        InvalidateRect(hwnd, nullptr, FALSE);
        InvalidateRect(g_bar, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: g_dragMode = 0; g_dragSlider = -1; ReleaseCapture(); g_lastMouse = GetTickCount(); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------- 메인 창 ----------
static void openDialog() {
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW ofn = {sizeof(ofn)};
    ofn.hwndOwner = g_main;
    ofn.lpstrFilter = L"동영상 파일\0*.mp4;*.mkv;*.avi;*.mov;*.webm;*.wmv;*.flv;*.m4v;*.mpg;*.mpeg;*.ts;*.m2ts;*.3gp;*.ogv\0모든 파일\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle = L"동영상 열기";
    if (ensureDefaultDir()) ofn.lpstrInitialDir = DEFAULT_DIR;
    if (GetOpenFileNameW(&ofn)) openFile(file);
}
static void renderFrame() {
    if (!g_render || !g_glrc) return;
    wglMakeCurrent(g_dc, g_glrc);
    RECT rc; GetClientRect(g_main, &rc);
    int w = std::max(1, (int)rc.right), h = std::max(1, (int)rc.bottom);
    if (!g_loaded) {
        glViewport(0, 0, w, h);
        glClearColor(0.05f, 0.05f, 0.07f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        SwapBuffers(g_dc);
        return;
    }
    mpv_opengl_fbo fbo = {0, w, h, 0};
    int flip = 1;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
        {MPV_RENDER_PARAM_FLIP_Y, &flip},
        {0, nullptr},
    };
    p_mpv_render_context_render(g_render, params);
    SwapBuffers(g_dc);
    p_mpv_render_context_report_swap(g_render);
}
static void pollMpv() {
    if (!g_mpv) return;
    while (true) {
        mpv_event* ev = p_mpv_wait_event(g_mpv, 0);
        if (!ev || ev->event_id == 0) break;
        if (ev->event_id == MPV_EVENT_END_FILE) {
            auto* ef = (mpv_event_end_file*)ev->data;
            if (ef && ef->reason == 0) { // EOF: 다음 파일 자동 재생
                if (g_index + 1 < (int)g_playlist.size()) playNext(1);
                else { g_paused = true; }
            }
        } else if (ev->event_id == MPV_EVENT_FILE_LOADED) {
            g_loaded = true;
            applyAdjust();
            mpvSetDouble("speed", g_speed);
            mpvSetDouble("volume", g_volume);
        }
    }
    g_timePos = mpvGetDouble("time-pos", g_timePos);
    g_duration = mpvGetDouble("duration", g_duration);
    g_paused = mpvGetFlag("pause", g_paused ? 1 : 0) != 0;
    int shownSecond = (int)g_timePos;
    if (g_barVisible && (shownSecond != g_lastShownSecond || g_paused != g_lastShownPaused)) {
        g_lastShownSecond = shownSecond;
        g_lastShownPaused = g_paused;
        InvalidateRect(g_bar, nullptr, FALSE);
    }
}
static LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_MPV_UPDATE:
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps; BeginPaint(hwnd, &ps);
        renderFrame();
        if (!g_loaded) {
            RECT rc; GetClientRect(hwnd, &rc);
            SetBkMode(g_dc, TRANSPARENT);
            SetTextColor(g_dc, RGB(200, 200, 210));
            SelectObject(g_dc, g_fontBig);
            RECT tr = {0, rc.bottom / 2 - 60, rc.right, rc.bottom / 2};
            DrawTextW(g_dc, L"동영상 파일을 끌어다 놓거나 Ctrl+O로 여세요", -1, &tr,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SIZE:
        layoutChildren();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_MOUSEMOVE:
        if (cursorMoved()) showBar();
        return 0;
    case WM_SETCURSOR:
        if (!g_barVisible && LOWORD(lp) == HTCLIENT) { SetCursor(nullptr); return TRUE; }
        break;
    case WM_LBUTTONDOWN:
        SetFocus(hwnd);
        if (g_listVisible) closeList();
        showBar();
        return 0;
    case WM_RBUTTONDOWN:
        SetFocus(hwnd);
        toggleList();
        return 0;
    case WM_LBUTTONDBLCLK:
        setFullscreen(!g_fullscreen);
        return 0;
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (GetKeyState(VK_CONTROL) & 0x8000) setSpeed(g_speed + (delta > 0 ? 0.1 : -0.1));
        else setVolume(g_volume + (delta > 0 ? 5 : -5));
        return 0;
    }
    case WM_DROPFILES: {
        HDROP drop = (HDROP)wp;
        wchar_t path[MAX_PATH];
        if (DragQueryFileW(drop, 0, path, MAX_PATH)) openFile(path);
        DragFinish(drop);
        return 0;
    }
    case WM_TIMER:
        if (wp == 1) {
            pollMpv();
            // 커서가 바 위에 있어도 숨긴다. 슬라이더 드래그 중이거나
            // 파일 목록이 열려 있을 때만 유지한다.
            if (g_barVisible && !g_listVisible && g_dragMode == 0 &&
                GetTickCount() - g_lastMouse > 2500) {
                showBar(false);
            }
        } else if (wp == 99) {
            KillTimer(hwnd, 99);
            SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        }
        return 0;
    case WM_KEYDOWN: {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        switch (wp) {
        case VK_SPACE: togglePause(); showBar(); break;
        case VK_LEFT: seekBy(ctrl ? -30 : -5); break;
        case VK_RIGHT: seekBy(ctrl ? 30 : 5); break;
        case VK_UP: setVolume(g_volume + 5); break;
        case VK_DOWN: setVolume(g_volume - 5); break;
        case 'M': g_muted = !g_muted; mpvSetFlag("mute", g_muted ? 1 : 0); showBar(); break;
        case 'F': setFullscreen(!g_fullscreen); break;
        case 'C': moveToCorner(); break;
        case 'O': if (ctrl) openDialog(); break;
        case 'L': toggleList(); break;
        case VK_BACK: if (g_listVisible) goParentList(); break;
        case VK_OEM_4: setSpeed(g_speed - 0.1); break; // [
        case VK_OEM_6: setSpeed(g_speed + 0.1); break; // ]
        case VK_NEXT: playNext(1); break;
        case VK_PRIOR: playNext(-1); break;
        case VK_ESCAPE: {
            if (g_listVisible) { closeList(); g_lastEsc = 0; break; }
            if (g_panelVisible) { togglePanel(); g_lastEsc = 0; break; }
            DWORD now = GetTickCount();
            if (g_lastEsc && now - g_lastEsc < 450) {
                // Esc 빠르게 두 번: 창을 최소화해 작업 화면이 보이게
                g_lastEsc = 0;
                ShowWindow(hwnd, SW_MINIMIZE);
            } else {
                // Esc 한 번: 원래 창 크기로 복원
                g_lastEsc = now;
                restoreNormalSize();
            }
            break;
        }
        }
        refreshBar();
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
static void onMpvUpdate(void*) {
    if (g_main) PostMessageW(g_main, WM_MPV_UPDATE, 0, 0);
}
static void* glGetProc(void*, const char* name) {
    void* p = (void*)wglGetProcAddress(name);
    if (!p) {
        static HMODULE gl = LoadLibraryW(L"opengl32.dll");
        if (gl) p = (void*)GetProcAddress(gl, name);
    }
    return p;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR cmdLine, int showCmd) {
    SetProcessDPIAware();
    if (!loadMpv()) {
        MessageBoxW(nullptr, L"libmpv-2.dll을 찾을 수 없습니다.\n프로그램 폴더에 DLL이 있는지 확인하세요.",
                    L"Video Player", MB_OK | MB_ICONERROR);
        return 1;
    }
    g_font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Malgun Gothic");
    g_fontSmall = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Malgun Gothic");
    g_fontBig = CreateFontW(-26, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Malgun Gothic");
    g_fontBar = CreateFontW(-20, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Malgun Gothic");
    g_fontBarSmall = CreateFontW(-18, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Malgun Gothic");

    WNDCLASSW wc = {};
    wc.style = CS_DBLCLKS | CS_OWNDC;
    wc.lpfnWndProc = MainProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"VideoPlayerMain";
    RegisterClassW(&wc);
    WNDCLASSW bc = {};
    bc.lpfnWndProc = BarProc;
    bc.hInstance = inst;
    bc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    bc.lpszClassName = L"VideoPlayerBar";
    RegisterClassW(&bc);
    WNDCLASSW lc = {};
    lc.lpfnWndProc = ListProc;
    lc.hInstance = inst;
    lc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    lc.lpszClassName = L"VideoPlayerList";
    RegisterClassW(&lc);
    WNDCLASSW pc = {};
    pc.lpfnWndProc = PanelProc;
    pc.hInstance = inst;
    pc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    pc.lpszClassName = L"VideoPlayerPanel";
    RegisterClassW(&pc);

    g_main = CreateWindowExW(WS_EX_ACCEPTFILES, L"VideoPlayerMain", L"Video Player",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 960, 600,
        nullptr, nullptr, inst, nullptr);
    if (!g_main) return 1;
    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_main, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));

    g_bar = CreateWindowExW(0, L"VideoPlayerBar", L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
        0, 0, 960, BAR_H, g_main, nullptr, inst, nullptr);
    g_panel = CreateWindowExW(0, L"VideoPlayerPanel", L"", WS_CHILD | WS_CLIPSIBLINGS,
        0, 0, PANEL_W, PANEL_H, g_main, nullptr, inst, nullptr);
    g_list = CreateWindowExW(0, L"VideoPlayerList", L"", WS_CHILD | WS_CLIPSIBLINGS,
        0, 0, 340, 400, g_main, nullptr, inst, nullptr);
    ensureDefaultDir();

    // OpenGL 컨텍스트
    g_dc = GetDC(g_main);
    PIXELFORMATDESCRIPTOR pfd = {sizeof(pfd), 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER,
        PFD_TYPE_RGBA, 32, 0, 0, 0, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0, 24, 8, 0, PFD_MAIN_PLANE, 0, 0, 0, 0};
    int pf = ChoosePixelFormat(g_dc, &pfd);
    SetPixelFormat(g_dc, pf, &pfd);
    g_glrc = wglCreateContext(g_dc);
    wglMakeCurrent(g_dc, g_glrc);

    // mpv 초기화
    g_mpv = p_mpv_create();
    if (!g_mpv) { MessageBoxW(nullptr, L"mpv 초기화에 실패했습니다.", L"Video Player", MB_OK | MB_ICONERROR); return 1; }
    p_mpv_set_option_string(g_mpv, "vo", "libmpv");
    p_mpv_set_option_string(g_mpv, "hwdec", "auto-safe");
    p_mpv_set_option_string(g_mpv, "osc", "no");
    p_mpv_set_option_string(g_mpv, "input-default-bindings", "no");
    p_mpv_set_option_string(g_mpv, "input-vo-keyboard", "no");
    p_mpv_set_option_string(g_mpv, "keep-open", "no");
    p_mpv_set_option_string(g_mpv, "volume", "80");
    if (p_mpv_initialize(g_mpv) < 0) {
        MessageBoxW(nullptr, L"mpv 초기화에 실패했습니다.", L"Video Player", MB_OK | MB_ICONERROR);
        return 1;
    }
    mpv_opengl_init_params glParams = {glGetProc, nullptr};
    int advanced = 1;
    mpv_render_param rparams[] = {
        {MPV_RENDER_PARAM_API_TYPE, (void*)MPV_RENDER_API_TYPE_OPENGL},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glParams},
        {MPV_RENDER_PARAM_ADVANCED_CONTROL, &advanced},
        {0, nullptr},
    };
    if (p_mpv_render_context_create(&g_render, g_mpv, rparams) < 0) {
        MessageBoxW(nullptr, L"렌더러 초기화에 실패했습니다.", L"Video Player", MB_OK | MB_ICONERROR);
        return 1;
    }
    p_mpv_render_context_set_update_callback(g_render, onMpvUpdate, nullptr);

    layoutChildren();
    ShowWindow(g_main, showCmd);
    UpdateWindow(g_main);
    SetFocus(g_main);
    SetTimer(g_main, 1, 200, nullptr);
    g_lastMouse = GetTickCount();

    // 명령행 인자로 파일 열기
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 1 && argv[1][0]) openFile(argv[1]);
    if (argv) LocalFree(argv);
    (void)cmdLine;

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    KillTimer(g_main, 1);
    if (g_render) p_mpv_render_context_free(g_render);
    if (g_mpv) p_mpv_terminate_destroy(g_mpv);
    if (g_glrc) { wglMakeCurrent(nullptr, nullptr); wglDeleteContext(g_glrc); }
    if (g_dc) ReleaseDC(g_main, g_dc);
    return 0;
}
