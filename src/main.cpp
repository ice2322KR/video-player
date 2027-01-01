// Video Player - 작고 빠른 Windows 동영상 플레이어 (Win32 + libmpv)
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <commdlg.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <gdiplus.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <thread>
#include <mutex>
#include <GL/gl.h>
#include <string>
#include <vector>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <initializer_list>

#pragma comment(lib, "comctl32.lib")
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
static void (*p_mpv_free)(void*) = nullptr;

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
           loadFn(p_mpv_render_context_free, "mpv_render_context_free") &&
           loadFn(p_mpv_free, "mpv_free");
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
        L"mpg",L"mpeg",L"mpe",L"m1v",L"m2v",L"ts",L"tsv",L"tsa",L"m2ts",L"mts",L"m2t",L"tp",L"trp",
        L"3gp",L"3g2",L"ogv",L"vob",L"evo",L"rmvb",L"rm",L"asf",L"divx",L"f4v",L"m3u8",L"mxf",L"dav",L"264",L"265",L"hevc",L"h264"};
    std::wstring e = lowerExt(p);
    for (auto x : exts) if (e == x) return true;
    return false;
}
static bool isAudioFile(const std::wstring& p) {
    static const wchar_t* exts[] = {L"mp3",L"m4a",L"aac",L"flac",L"wav",L"ogg",L"oga",L"opus",L"wma",
        L"aiff",L"aif",L"alac",L"ape",L"mka",L"weba",L"ac3",L"dts",L"m4b",L"amr",L"mid",L"midi"};
    std::wstring e = lowerExt(p);
    for (auto x : exts) if (e == x) return true;
    return false;
}
static bool isMediaFile(const std::wstring& p) { return isVideoFile(p) || isAudioFile(p); }
static std::wstring fromUtf8(const char* s) {
    if (!s || !*s) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    std::wstring w(n ? n - 1 : 0, 0);
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    return w;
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
static HWND g_main = nullptr, g_bar = nullptr, g_panel = nullptr, g_list = nullptr, g_title = nullptr, g_osd = nullptr;
static HDC g_dc = nullptr;
static HGLRC g_glrc = nullptr;
static mpv_handle* g_mpv = nullptr;
static mpv_render_context* g_render = nullptr;
static std::vector<std::wstring> g_playlist;
static int g_index = -1;
static bool g_loaded = false, g_paused = true, g_muted = false, g_fullscreen = false;
static bool g_eofHandled = false;
static bool g_subUserVisible = true;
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
static bool g_savedZoomed = false;
static bool g_savedCornerMode = false;
static int g_savedCorner = -1;
static RECT g_chromeRect = {};
static bool g_aspectFitted = false;
static bool g_updateAvailable = false;
static DWORD g_lastEsc = 0;
static int g_lastShownSecond = -1;
static bool g_lastShownPaused = true;
static LONG g_savedStyle = 0;
static int g_dragMode = 0; // 1 탐색 2 볼륨 3 패널 슬라이더
static int g_dragSlider = -1;
static HFONT g_font = nullptr, g_fontSmall = nullptr, g_fontBig = nullptr;
static HFONT g_fontBar = nullptr, g_fontBarSmall = nullptr, g_fontTitle = nullptr;
static int g_dpi = 96;
static int S(int px) { return MulDiv(px, g_dpi, 96); }
static int BAR_H = 80, PANEL_W = 300, PANEL_H = 218;
static int TITLE_H = 40;
static const int BAR_MARGIN = 16;
static const UINT WM_MPV_UPDATE = WM_APP + 1;
static const UINT WM_PLAYLIST_READY = WM_APP + 2;
static bool g_audioMode = false;
static std::wstring g_mediaTitle, g_mediaArtist, g_mediaAlbum;
static HBITMAP g_art = nullptr;
static int g_scanGen = 0;
static bool g_menuOpen = false;
static DWORD g_ignoreMouseUntil = 0;
static int g_barHover = 0, g_barPress = 0;
static int g_titleHover = 0;
static bool g_titleUpdateHot = false;
static bool g_titleHot = false;
static int g_titleHotIndex = 0; // 1 최소화, 2 최대화, 3 닫기. 마우스 아래 원 하나만 켠다
static std::wstring g_osdText;
static DWORD g_osdUntil = 0;
static BYTE g_osdAlpha = 0;
static ULONG_PTR g_gdiplusToken = 0;
static bool g_dialogOpen = false;
static BYTE g_chromeAlpha = 255;
static BYTE g_chromeTarget = 255;
static DWORD g_fadeTick = 0;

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
static long long mpvGetInt64(const char* name, long long def = 0) {
    int64_t v = def;
    if (g_mpv && p_mpv_get_property(g_mpv, name, MPV_FORMAT_INT64, &v) < 0) return def;
    return (long long)v;
}
static void showBar(bool show = true);
static void toggleList(bool forceShow = false);
static void refreshBar();
static void closeList();
static void refreshUpdateTooltips();
static void showUpdateTip(HWND owner, RECT local);
static void hideUpdateTip();
static void layoutChildren();
static void loadExternalSubtitles();
static void updateSubtitleOverlay();
static int trafficClusterW();
static RECT trafficRect(int i);
static void updateTitle();
static void showOsd(const std::wstring& text, const std::wstring& action = L"", const std::wstring& folder = L"");
static void stepSpeed(int dir);
static void layoutOsd();
static void captureFrame();
static std::wstring speedText(double v);
static bool cursorMoved();
static bool cursorOverWindow(HWND h);
static void recreateFonts();

// ---------- 재생 목록 ----------
// 같은 폴더의 동영상+음악 파일을 탐색기식 자연 정렬로 모은다 (백그라운드 스레드에서 호출 가능)
static std::vector<std::wstring> scanFolderMedia(const std::wstring& file) {
    std::vector<std::wstring> out;
    std::wstring dir = dirOf(file);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring name = fd.cFileName;
            if (isMediaFile(name)) out.push_back(dir + L"\\" + name);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::sort(out.begin(), out.end(), [](const std::wstring& a, const std::wstring& b) {
        return StrCmpLogicalW(a.c_str(), b.c_str()) < 0;
    });
    out.erase(std::unique(out.begin(), out.end(), [](const std::wstring& a, const std::wstring& b) {
        return _wcsicmp(a.c_str(), b.c_str()) == 0;
    }), out.end());
    return out;
}
struct ScanResult { int gen; std::wstring opened; std::vector<std::wstring> files; };
static void startFolderScan(const std::wstring& file) {
    int gen = ++g_scanGen;
    std::wstring f = file;
    std::thread([gen, f]() {
        auto* res = new ScanResult{gen, f, scanFolderMedia(f)};
        if (!g_main || !PostMessageW(g_main, WM_PLAYLIST_READY, 0, (LPARAM)res)) delete res;
    }).detach();
}
static void populateList();
static void applyScanResult(ScanResult* res) {
    if (!res) return;
    if (res->gen == g_scanGen && g_index >= 0 && g_index < (int)g_playlist.size()) {
        std::wstring current = g_playlist[g_index];
        std::vector<std::wstring> files = std::move(res->files);
        int idx = -1;
        for (int i = 0; i < (int)files.size(); i++)
            if (_wcsicmp(files[i].c_str(), current.c_str()) == 0) { idx = i; break; }
        if (idx < 0) {
            auto it = std::lower_bound(files.begin(), files.end(), current,
                [](const std::wstring& a, const std::wstring& b) { return StrCmpLogicalW(a.c_str(), b.c_str()) < 0; });
            idx = (int)(it - files.begin());
            files.insert(it, current);
        }
        g_playlist = std::move(files);
        g_index = idx;
        if (g_listVisible) { populateList(); InvalidateRect(g_list, nullptr, FALSE); }
    }
    delete res;
}
static void repaintVideo();
static void playIndex(int idx) {
    if (idx < 0 || idx >= (int)g_playlist.size() || !g_mpv) return;
    g_index = idx;
    std::string path = toUtf8(g_playlist[idx]);
    const char* args[] = {"loadfile", path.c_str(), nullptr};
    p_mpv_command(g_mpv, args);
    mpvSetFlag("pause", 0); // keep-open이 끝에서 멈춘 뒤에도 다음 파일은 재생한다
    g_paused = false;
    g_eofHandled = false;
    g_loaded = true;
    g_audioMode = isAudioFile(g_playlist[idx]);
    g_timePos = 0;
    updateTitle();
    showBar(); refreshBar();
    layoutChildren();
    InvalidateRect(g_main, nullptr, FALSE);
    // 영상에서 음악으로 넘어갈 때 이전 영상 프레임이 남지 않도록 음악 화면을 바로 그린다
    if (g_audioMode) repaintVideo();
}
static void openLaunchFiles(const std::vector<std::wstring>& files);
static bool isSubtitleFile(const std::wstring& p);
static bool loadDroppedSubtitle(const std::wstring& path);
static void openFile(const std::wstring& file) {
    // 즉시 재생하고, 같은 폴더의 나머지 미디어는 백그라운드에서 목록으로 불러온다
    g_playlist.clear();
    g_playlist.push_back(file);
    g_index = 0;
    playIndex(0);
    startFolderScan(file);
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
    // 위치는 그대로 두고 일시정지/재생만 전환
    g_paused = mpvGetFlag("pause", g_paused ? 1 : 0) != 0;
    showBar();
    refreshBar();
}
static void seekBy(double sec) {
    if (!g_loaded) return;
    std::string s = std::to_string(sec);
    mpvCmd({"seek", s.c_str(), "relative"});
    double pos = mpvGetDouble("time-pos", g_timePos) + sec;
    if (g_duration > 0) pos = clampd(pos, 0, g_duration);
    else if (pos < 0) pos = 0;
    wchar_t b[80];
    swprintf(b, 80, L"%+d초 · %ls / %ls", (int)sec, fmtTime(pos).c_str(), fmtTime(g_duration).c_str());
    showOsd(b);
    showBar();
}
static void setVolume(double v) {
    g_volume = clampd(v, 0, 130);
    wchar_t vb[32];
    swprintf(vb, 32, L"볼륨 %d%%", (int)std::lround(g_volume));
    showOsd(vb);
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
    if (g_title) InvalidateRect(g_title, nullptr, FALSE);
}

// ---------- 창 배치: 전체화면 / 귀퉁이 ----------
static void setFullscreen(bool fs) {
    if (fs == g_fullscreen) return;
    if (fs) {
        if (g_aspectFitted) {
            g_savedRect = g_chromeRect;
            g_aspectFitted = false;
        } else {
            GetWindowRect(g_main, &g_savedRect);
        }
        g_savedStyle = GetWindowLongW(g_main, GWL_STYLE);
        g_savedZoomed = IsZoomed(g_main) != 0;
        g_savedCornerMode = g_cornerMode;
        g_savedCorner = g_corner;
        g_fullscreen = true;
        if (g_savedZoomed) ShowWindow(g_main, SW_RESTORE);
        HMONITOR mon = MonitorFromWindow(g_main, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = {sizeof(mi)};
        GetMonitorInfoW(mon, &mi);
        SetWindowLongW(g_main, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(g_main, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED);
    } else {
        g_fullscreen = false;
        SetWindowLongW(g_main, GWL_STYLE, g_savedStyle ? g_savedStyle : (WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN));
        SetWindowPos(g_main, nullptr, g_savedRect.left, g_savedRect.top,
                     g_savedRect.right - g_savedRect.left,
                     g_savedRect.bottom - g_savedRect.top, SWP_FRAMECHANGED | SWP_NOZORDER);
        if (g_savedZoomed) ShowWindow(g_main, SW_MAXIMIZE);
        g_cornerMode = g_savedCornerMode;
        g_corner = g_savedCorner;
    }
    layoutChildren();
    showBar();
}
// 0 좌상, 1 좌하, 2 우상, 3 우하  (숫자키 1, 2, 3, 4)
static void placeInQuadrant(int q) {
    if (q < 0 || q > 3) return;
    if (g_fullscreen) setFullscreen(false);
    if (g_aspectFitted) {
        SetWindowPos(g_main, nullptr, g_chromeRect.left, g_chromeRect.top,
                     g_chromeRect.right - g_chromeRect.left, g_chromeRect.bottom - g_chromeRect.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        g_aspectFitted = false;
    }
    if (IsZoomed(g_main)) ShowWindow(g_main, SW_RESTORE);
    if (!g_cornerMode) { GetWindowRect(g_main, &g_normalRect); g_cornerMode = true; }
    g_corner = q;
    HMONITOR mon = MonitorFromWindow(g_main, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    RECT wa = mi.rcWork;
    int midX = wa.left + (wa.right - wa.left) / 2;
    int midY = wa.top + (wa.bottom - wa.top) / 2;
    int x = (q == 2 || q == 3) ? midX : wa.left;
    int y = (q == 1 || q == 3) ? midY : wa.top;
    int r = (q == 2 || q == 3) ? wa.right : midX;
    int b = (q == 1 || q == 3) ? wa.bottom : midY;
    ShowWindow(g_main, SW_RESTORE);
    SetWindowPos(g_main, HWND_TOPMOST, x, y, r - x, b - y, SWP_SHOWWINDOW | SWP_FRAMECHANGED);
    SetTimer(g_main, 99, 300, nullptr);
    layoutChildren();
    showBar();
}
static void moveToCorner() {
    // 귀퉁이 버튼: 1 좌상 -> 2 좌하 -> 3 우상 -> 4 우하 순서로 순환
    int next = g_cornerMode ? (g_corner + 1) % 4 : 0;
    placeInQuadrant(next);
}
static void restoreNormalSize() {
    if (g_fullscreen) { setFullscreen(false); return; }
    if (g_aspectFitted) {
        SetWindowPos(g_main, nullptr, g_chromeRect.left, g_chromeRect.top,
                     g_chromeRect.right - g_chromeRect.left, g_chromeRect.bottom - g_chromeRect.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        g_aspectFitted = false;
    }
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

static void applyFadeAlpha(BYTE* bits, int W, int H, BYTE fade) {
    if (!bits) return;
    for (int i = 0; i < W * H; i++) {
        BYTE* px = bits + i * 4;
        px[0] = (BYTE)(px[0] * fade / 255);
        px[1] = (BYTE)(px[1] * fade / 255);
        px[2] = (BYTE)(px[2] * fade / 255);
        px[3] = (BYTE)(px[3] * fade / 255);
    }
}
static void fixTextAlpha(BYTE* bits, int W, int H) {
    if (!bits) return;
    for (int i = 0; i < W * H; i++) {
        BYTE* px = bits + i * 4;
        if (px[3] == 0 && (px[0] || px[1] || px[2])) {
            px[3] = 255;
        }
    }
}
static HBITMAP makeDib(HDC ref, int W, int H, void** bits) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    return CreateDIBSection(ref, &bi, DIB_RGB_COLORS, bits, nullptr, 0);
}
static void pushLayered(HWND hwnd, HDC dc, int W, int H) {
    POINT ptSrc = {0, 0};
    SIZE size = {W, H};
    RECT wr; GetWindowRect(hwnd, &wr);
    POINT ptDst = {wr.left, wr.top};
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd, nullptr, &ptDst, &size, dc, &ptSrc, 0, &bf, ULW_ALPHA);
}
static void presentLayered(HWND hwnd) {
    if (!hwnd) return;
    // RedrawWindow만으로는 레이어드 팝업의 WM_PAINT가 빠지는 경우가 있어
    // 재생 중 시간·탐색 막대가 멈춘 것처럼 보인다. WM_PAINT를 직접 보낸다.
    InvalidateRect(hwnd, nullptr, FALSE);
    SendMessageW(hwnd, WM_PAINT, 0, 0);
}
static void syncChromePopups() {
    // 소유 팝업이 본체 뒤로 가면 바가 사라진다. 보일 때는 항상 본체 위로 올린다.
    if (g_main && IsIconic(g_main)) {
        if (g_bar && IsWindowVisible(g_bar)) ShowWindow(g_bar, SW_HIDE);
        if (g_title && IsWindowVisible(g_title)) ShowWindow(g_title, SW_HIDE);
        return;
    }
    if (g_bar && IsWindowVisible(g_bar)) {
        SetWindowPos(g_bar, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        presentLayered(g_bar);
    }
    if (g_title && IsWindowVisible(g_title)) {
        SetWindowPos(g_title, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        presentLayered(g_title);
    }
}
static bool cursorInsidePlayer() {
    POINT pt; GetCursorPos(&pt);
    HWND h = WindowFromPoint(pt);
    if (!h) return false;
    if (h == g_main || h == g_bar || h == g_title || h == g_panel || h == g_list) return true;
    if (g_main && IsChild(g_main, h)) return true;
    RECT wr; GetWindowRect(g_main, &wr);
    return PtInRect(&wr, pt) != 0;
}

static void setChromePassthrough(HWND hwnd, bool pass) {
    if (!hwnd) return;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    LONG_PTR next = pass ? (ex | WS_EX_TRANSPARENT) : (ex & ~WS_EX_TRANSPARENT);
    if (next != ex) SetWindowLongPtrW(hwnd, GWL_EXSTYLE, next);
}
static void parkChromeHidden() {
    // 팝업을 SW_HIDE 하면 OpenGL 화면이 한 프레임 검게 비는 경우가 있다.
    // 창은 그대로 두고 알파 0 + 클릭 통과로 숨긴다.
    // 최소화 상태에서는 알파 0이어도 Wine/일부 환경에서 바가 남을 수 있어 실제로 숨긴다.
    if (g_main && IsIconic(g_main)) {
        if (g_bar && IsWindowVisible(g_bar)) ShowWindow(g_bar, SW_HIDE);
        if (g_title && IsWindowVisible(g_title)) ShowWindow(g_title, SW_HIDE);
        return;
    }
    if (g_bar) {
        if (!IsWindowVisible(g_bar)) ShowWindow(g_bar, SW_SHOWNA);
        setChromePassthrough(g_bar, true);
        presentLayered(g_bar);
    }
    if (g_title && g_loaded) {
        if (!IsWindowVisible(g_title)) ShowWindow(g_title, SW_SHOWNA);
        setChromePassthrough(g_title, true);
        presentLayered(g_title);
    }
}
static void unparkChrome() {
    setChromePassthrough(g_bar, false);
    setChromePassthrough(g_title, false);
}
static void renderFrame();
static void drawMusicView(HDC target);
static void repaintVideo() {
    // 레이어드 팝업을 숨기거나 메뉴가 닫힌 뒤, 일시정지 중이면 mpv가 다시 그리지 않아
    // 영상 자리가 검게 남을 수 있다. 마지막 프레임을 바로 다시 그린다.
    // 파일을 열기 전 대기 화면은 mpv가 그리지 않으므로 메뉴 자리가 검게 남는다. 직접 다시 칠한다.
    if (!g_main) return;
    if (g_loaded) {
        if (!g_audioMode) renderFrame();
        // 음악 화면은 WM_PAINT에서 mpv 프레임 위에 그린다. renderFrame만 하면 검은 화면이 남는다.
        if (g_audioMode && g_dc) { drawMusicView(g_dc); GdiFlush(); }
        return;
    }
    RECT rc; GetClientRect(g_main, &rc);
    HDC dc = g_dc ? g_dc : GetDC(g_main);
    HBRUSH bg = CreateSolidBrush(RGB(246, 246, 248));
    FillRect(dc, &rc, bg); DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(60, 60, 66));
    SelectObject(dc, g_fontTitle);
    RECT tr = {0, rc.bottom / 2 - S(50), rc.right, rc.bottom / 2};
    DrawTextW(dc, L"동영상이나 음악 파일을 끌어다 놓으세요", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SetTextColor(dc, RGB(130, 130, 138));
    SelectObject(dc, g_fontBar);
    RECT tr2 = {0, rc.bottom / 2, rc.right, rc.bottom / 2 + S(40)};
    DrawTextW(dc, L"Ctrl+O 로 파일 열기  ·  MP4, MKV, MP3, FLAC, WAV 등", -1, &tr2, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (!g_dc) ReleaseDC(g_main, dc);
    GdiFlush();
}
static void stepChromeFade() {
    if (g_chromeAlpha == g_chromeTarget) {
        if (g_main) KillTimer(g_main, 3);
        if (g_chromeAlpha == 0 && g_bar && IsWindowVisible(g_bar) && !g_barVisible) {
            parkChromeHidden();
            repaintVideo();
        }
        return;
    }
    DWORD now = GetTickCount();
    DWORD dt = now - g_fadeTick;
    g_fadeTick = now;
    int step = (int)(dt * 255 / 150);
    if (step < 1) step = 1;
    if (g_chromeTarget > g_chromeAlpha) g_chromeAlpha = (BYTE)std::min<int>(g_chromeTarget, g_chromeAlpha + step);
    else g_chromeAlpha = (BYTE)std::max<int>(g_chromeTarget, g_chromeAlpha - step);
    if (g_bar) presentLayered(g_bar);
    if (g_title && g_loaded) presentLayered(g_title);
    if (g_chromeAlpha == 0 && g_chromeTarget == 0) {
        parkChromeHidden();
        repaintVideo();
    }
}

static void applyBarRegion() {
    if (!g_bar) return;
    RECT rc; GetClientRect(g_bar, &rc);
    HRGN rgn = CreateRoundRectRgn(0, 0, rc.right + 1, rc.bottom + 1, S(40), S(40));
    SetWindowRgn(g_bar, rgn, TRUE);
    if (g_panel) {
        RECT pr; GetClientRect(g_panel, &pr);
        HRGN pr2 = CreateRoundRectRgn(0, 0, pr.right + 1, pr.bottom + 1, S(28), S(28));
        SetWindowRgn(g_panel, pr2, TRUE);
    }
}
static void layoutChildren() {
    if (!g_main) return;
    RECT rc; GetClientRect(g_main, &rc);
    int W = rc.right, H = rc.bottom;
    int top = 0;
    if (g_title) {
        if (!g_loaded) {
            SetWindowRgn(g_title, nullptr, TRUE);
            ShowWindow(g_title, SW_SHOWNA);
            {
                POINT tp = {0, 0}; ClientToScreen(g_main, &tp);
                SetWindowPos(g_title, HWND_TOP, tp.x, tp.y, W, TITLE_H, SWP_NOACTIVATE);
            }
            SetWindowPos(g_title, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        } else if ((g_barVisible || g_chromeAlpha > 0 || g_chromeTarget > 0)) {
            int cw = trafficClusterW();
            int ch = S(36);
            {
                POINT tp = {W - cw - S(8), S(8)}; ClientToScreen(g_main, &tp);
                SetWindowPos(g_title, HWND_TOP, tp.x, tp.y, cw, ch, SWP_NOACTIVATE);
            }
            SetWindowRgn(g_title, nullptr, TRUE);
            ShowWindow(g_title, SW_SHOWNA);
            SetWindowPos(g_title, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            InvalidateRect(g_title, nullptr, FALSE);
        } else if (g_loaded) {
            parkChromeHidden();
        } else {
            ShowWindow(g_title, SW_HIDE);
        }
    }
    (void)top;
    if (g_bar) {
        int m = S(BAR_MARGIN);
        int bw = std::max(S(200), W - 2 * m);
        {
            POINT bp = {(W - bw) / 2, H - BAR_H - m}; ClientToScreen(g_main, &bp);
            SetWindowPos(g_bar, HWND_TOP, bp.x, bp.y, bw, BAR_H, SWP_NOACTIVATE);
        }
    }
    if (g_panel) MoveWindow(g_panel, std::max(8, W - PANEL_W - S(BAR_MARGIN)), H - BAR_H - S(BAR_MARGIN) - PANEL_H - S(10), PANEL_W, PANEL_H, TRUE);
    if (g_list) {
        int lw = std::min(S(380), std::max(S(240), W * 2 / 5));
        MoveWindow(g_list, W - lw, top, lw, std::max(0, H - top), TRUE);
    }
    // 둥근 모양은 레이어드 팝업의 픽셀 알파로 만든다. SetWindowRgn은 쓰지 않는다.
    syncChromePopups();
    if (g_osd && IsWindowVisible(g_osd)) layoutOsd();
    refreshUpdateTooltips();
    InvalidateRect(g_main, nullptr, FALSE);
}

static void drawRoundRect(HDC dc, RECT r, COLORREF fill);
static void drawTextC(HDC dc, const std::wstring& t, RECT r, COLORREF color, HFONT font);
static void drawSlider(HDC dc, RECT r, double frac, COLORREF accent);
// ---------- 상태/컨트롤 바 표시 ----------
static bool videoDisplaySize(int& vw, int& vh) {
    long long dw = mpvGetInt64("video-params/dw", 0);
    long long dh = mpvGetInt64("video-params/dh", 0);
    if (dw <= 0 || dh <= 0) {
        dw = mpvGetInt64("width", 0);
        dh = mpvGetInt64("height", 0);
    }
    if (dw <= 0 || dh <= 0) return false;
    vw = (int)dw; vh = (int)dh;
    return true;
}
static void fitWindowToVideo() {
    if (!g_main || g_fullscreen || g_audioMode || !g_loaded) return;
    if (g_aspectFitted) return;
    int vw = 0, vh = 0;
    if (!videoDisplaySize(vw, vh)) return;
    RECT wr; GetWindowRect(g_main, &wr);
    RECT cr; GetClientRect(g_main, &cr);
    int frameW = (wr.right - wr.left) - cr.right;
    int frameH = (wr.bottom - wr.top) - cr.bottom;
    int cw = cr.right, ch = cr.bottom;
    if (cw < 2 || ch < 2) return;
    double want = (double)vw / (double)vh;
    double have = (double)cw / (double)ch;
    if (std::fabs(want - have) < 0.01) return;
    int nw = cw, nh = ch;
    if (have > want) nw = std::max(2, (int)std::lround(ch * want));
    else nh = std::max(2, (int)std::lround(cw / want));
    g_chromeRect = wr;
    g_aspectFitted = true;
    int newW = nw + frameW, newH = nh + frameH;
    int x = wr.left, y = wr.top;
    if (g_cornerMode && (g_corner == 2 || g_corner == 3)) x = wr.right - newW;
    if (g_cornerMode && (g_corner == 1 || g_corner == 3)) y = wr.bottom - newH;
    if (IsZoomed(g_main)) ShowWindow(g_main, SW_RESTORE);
    SetWindowPos(g_main, nullptr, x, y, newW, newH, SWP_NOZORDER | SWP_NOACTIVATE);
}
static void restoreChromeRect() {
    if (!g_aspectFitted || !g_main) return;
    g_aspectFitted = false;
    SetWindowPos(g_main, nullptr, g_chromeRect.left, g_chromeRect.top,
                 g_chromeRect.right - g_chromeRect.left, g_chromeRect.bottom - g_chromeRect.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}
static void pollMpv();
static void presentLayered(HWND hwnd);
static void syncChromePopups();
static void stepChromeFade();
static bool cursorInsidePlayer();

static void showBar(bool show) {
    if (show) {
        g_lastMouse = GetTickCount();
        if (g_aspectFitted) restoreChromeRect();
        if (!g_barVisible) {
            g_barVisible = true;
            g_chromeTarget = 255;
            if (g_chromeAlpha == 0) g_fadeTick = GetTickCount();
            SetTimer(g_main, 3, 16, nullptr);
            unparkChrome();
            presentLayered(g_bar);
            if (g_title && g_loaded) presentLayered(g_title);
            ShowWindow(g_bar, SW_SHOWNA);
            SetWindowPos(g_bar, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            g_ignoreMouseUntil = GetTickCount() + 150;
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            InvalidateRect(g_bar, nullptr, FALSE);
            if (g_audioMode) InvalidateRect(g_main, nullptr, FALSE);
            layoutChildren();
        } else if (g_bar && !IsWindowVisible(g_bar)) {
            ShowWindow(g_bar, SW_SHOWNA);
        }
    } else if (g_barVisible) {
        g_barVisible = false;
        g_chromeTarget = 0;
        g_fadeTick = GetTickCount();
        SetTimer(g_main, 3, 16, nullptr);
        if (g_bar) ShowWindow(g_bar, SW_SHOWNA);
        if (g_panelVisible) { g_panelVisible = false; ShowWindow(g_panel, SW_HIDE); }
        g_ignoreMouseUntil = GetTickCount() + 150;
        g_barHover = 0;
        SetCursor(nullptr);
        if (g_audioMode) InvalidateRect(g_main, nullptr, FALSE);
        fitWindowToVideo();
        layoutChildren();
    }
}
static bool cursorMoved() {
    POINT pt; GetCursorPos(&pt);
    if (g_lastCursorPos.x == -1 && g_lastCursorPos.y == -1) { g_lastCursorPos = pt; return false; }
    int dx = std::abs(pt.x - g_lastCursorPos.x), dy = std::abs(pt.y - g_lastCursorPos.y);
    if (dx == 0 && dy == 0) return false;
    g_lastCursorPos = pt;
    // 표시/숨김 직후 1px 흔들림만 무시. 실제 이동은 항상 활동으로 본다.
    if (GetTickCount() < g_ignoreMouseUntil && dx + dy < 2) return false;
    return true;
}
static void noteCursorActivity() {
    if (!cursorMoved()) return;
    POINT pt; GetCursorPos(&pt);
    RECT wr; GetWindowRect(g_main, &wr);
    if (PtInRect(&wr, pt) || (g_bar && cursorOverWindow(g_bar))) showBar();
}
static bool cursorOverWindow(HWND h) {
    if (!h || !IsWindowVisible(h)) return false;
    POINT pt; GetCursorPos(&pt);
    RECT r; GetWindowRect(h, &r);
    return PtInRect(&r, pt) != 0;
}
// 일시정지, 바 위에 커서, 목록/패널/메뉴/대화상자/드래그 중에는 바를 유지
static bool shouldKeepBar() {
    if (!g_loaded) return true;
    if (g_paused) return true;
    if (g_listVisible || g_panelVisible || g_menuOpen || g_dialogOpen) return true;
    if (g_dragMode != 0) return true;
    if (cursorOverWindow(g_bar) || cursorOverWindow(g_panel)) return true;
    return false;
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
            } else if (isMediaFile(name)) {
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
        DrawTextW(dc, L"이 폴더에 동영상·음악 파일이 없습니다.", -1, &er,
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
        if (wp == VK_ESCAPE) { closeList(); return 0; }
        if (wp == VK_BACK) { goParentList(); return 0; }
        return SendMessageW(g_main, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------- 컨트롤 바 (macOS / Safari 스타일) ----------
enum { BH_NONE = 0, BH_PREV, BH_PLAY, BH_NEXT, BH_VOLICON, BH_SPEED, BH_ADJUST, BH_CORNER, BH_FULL, BH_SEEK, BH_VOL, BH_CLOSE, BH_MIN, BH_UPDATE };
struct BarLayout {
    RECT seek, prev, play, next, time, volIcon, vol, speed, adjust, corner, full, closeBtn, minBtn, update;
};
static RECT circleRect(int cx, int cy, int d) { return {cx - d / 2, cy - d / 2, cx - d / 2 + d, cy - d / 2 + d}; }
static BarLayout barLayout(int W) {
    BarLayout L;
    int H = BAR_H;
    int seekY = S(19);
    int timeW = S(118);
    L.time = {S(14), seekY - S(10), S(14) + timeW, seekY + S(10)};
    L.seek = {S(14) + timeW + S(10), seekY - S(9), W - S(150), seekY + S(9)};
    int cy = S(60);
    int d = S(34), dp = S(44);
    int x = S(16);
    L.prev = circleRect(x + d / 2, cy, d); x += d + S(8);
    L.play = circleRect(x + dp / 2, cy, dp); x += dp + S(8);
    L.next = circleRect(x + d / 2, cy, d);
    int rx = W - S(16);
    L.full = {0, 0, 0, 0};
    L.update = {0, 0, 0, 0};
    L.speed = L.adjust = L.corner = {0, 0, 0, 0};
    if (W >= S(720)) {
        L.vol = {rx - S(96), cy - S(9), rx, cy + S(9)}; rx -= S(96) + S(4);
        L.volIcon = circleRect(rx - d / 2, cy, d);
    } else {
        L.vol = {0, 0, 0, 0};
        L.volIcon = circleRect(rx - d / 2, cy, d);
    }
    L.closeBtn = {0, 0, 0, 0};
    L.minBtn = {0, 0, 0, 0};
    (void)H;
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

// GDI+ 헬퍼 (안티앨리어싱된 원/둥근 사각형)
static Gdiplus::Color gpColor(COLORREF c, BYTE a = 255) {
    return Gdiplus::Color(a, GetRValue(c), GetGValue(c), GetBValue(c));
}
static void gpRoundPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    r = std::min(r, std::min(w, h) / 2);
    float d = r * 2;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
}
static void gpFillRound(Gdiplus::Graphics& g, RECT r, float radius, COLORREF c, BYTE a = 255) {
    Gdiplus::GraphicsPath p;
    gpRoundPath(p, (float)r.left, (float)r.top, (float)(r.right - r.left), (float)(r.bottom - r.top), radius);
    Gdiplus::SolidBrush b(gpColor(c, a));
    g.FillPath(&b, &p);
}
static void gpStrokeRound(Gdiplus::Graphics& g, RECT r, float radius, COLORREF c, BYTE a, float width) {
    Gdiplus::GraphicsPath p;
    gpRoundPath(p, r.left + width / 2, r.top + width / 2, (float)(r.right - r.left) - width, (float)(r.bottom - r.top) - width, radius);
    Gdiplus::Pen pen(gpColor(c, a), width);
    g.DrawPath(&pen, &p);
}
static void gpFillCircle(Gdiplus::Graphics& g, RECT r, COLORREF c, BYTE a = 255) {
    Gdiplus::SolidBrush b(gpColor(c, a));
    g.FillEllipse(&b, (float)r.left, (float)r.top, (float)(r.right - r.left), (float)(r.bottom - r.top));
}
static void gpTextLayer(Gdiplus::Graphics& g, const std::wstring& t, RECT r, HFONT font, COLORREF c, BYTE a, int align) {
    HDC dc = g.GetHDC();
    Gdiplus::Font f(dc, font);
    g.ReleaseHDC(dc);
    Gdiplus::SolidBrush b(gpColor(c, a));
    Gdiplus::StringFormat fmt;
    fmt.SetAlignment(align == 0 ? Gdiplus::StringAlignmentNear : align == 2 ? Gdiplus::StringAlignmentFar : Gdiplus::StringAlignmentCenter);
    fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    Gdiplus::RectF rf((float)r.left, (float)r.top, (float)(r.right - r.left), (float)(r.bottom - r.top));
    g.DrawString(t.c_str(), -1, &f, rf, &fmt, &b);
}
static void gpText(Gdiplus::Graphics& g, const std::wstring& t, RECT r, HFONT font, COLORREF c, int align = 1) {
    HDC dc = g.GetHDC();
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    HGDIOBJ of = SelectObject(dc, font);
    UINT fmt = DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | (align == 0 ? DT_LEFT : align == 2 ? DT_RIGHT : DT_CENTER);
    DrawTextW(dc, t.c_str(), -1, &r, fmt);
    SelectObject(dc, of);
    g.ReleaseHDC(dc);
}
static COLORREF buttonFill(int id, COLORREF base) {
    if (g_barPress == id) return RGB(206, 206, 212);
    if (g_barHover == id) return RGB(224, 224, 230);
    return base;
}
static void drawPlayGlyph(Gdiplus::Graphics& g, RECT r, bool paused, COLORREF c) {
    float cx = (r.left + r.right) / 2.0f, cy = (r.top + r.bottom) / 2.0f;
    float s = (r.right - r.left) * 0.30f;
    Gdiplus::SolidBrush b(gpColor(c));
    if (paused) {
        Gdiplus::PointF pts[3] = {{cx - s * 0.75f, cy - s}, {cx + s * 0.95f, cy}, {cx - s * 0.75f, cy + s}};
        g.FillPolygon(&b, pts, 3);
    } else {
        float w = s * 0.55f, gap = s * 0.42f;
        gpFillRound(g, {(LONG)(cx - gap - w), (LONG)(cy - s), (LONG)(cx - gap), (LONG)(cy + s)}, w * 0.35f, c);
        gpFillRound(g, {(LONG)(cx + gap), (LONG)(cy - s), (LONG)(cx + gap + w), (LONG)(cy + s)}, w * 0.35f, c);
    }
}
static void drawSkipGlyph(Gdiplus::Graphics& g, RECT r, bool next, COLORREF c) {
    float cx = (r.left + r.right) / 2.0f, cy = (r.top + r.bottom) / 2.0f;
    float s = (r.right - r.left) * 0.22f;
    Gdiplus::SolidBrush b(gpColor(c));
    float dir = next ? 1.0f : -1.0f;
    for (int i = 0; i < 2; i++) {
        float ox = cx + dir * (i == 0 ? -s * 0.9f : s * 0.9f);
        Gdiplus::PointF pts[3] = {{ox - dir * s * 0.8f, cy - s}, {ox + dir * s * 0.8f, cy}, {ox - dir * s * 0.8f, cy + s}};
        g.FillPolygon(&b, pts, 3);
    }
}
static void drawSpeakerGlyph(Gdiplus::Graphics& g, RECT r, bool muted, COLORREF c) {
    float cx = (r.left + r.right) / 2.0f, cy = (r.top + r.bottom) / 2.0f;
    float s = (r.right - r.left) * 0.20f;
    Gdiplus::SolidBrush b(gpColor(c));
    Gdiplus::PointF pts[6] = {{cx - s * 1.3f, cy - s * 0.5f}, {cx - s * 0.6f, cy - s * 0.5f}, {cx + s * 0.2f, cy - s * 1.3f},
                             {cx + s * 0.2f, cy + s * 1.3f}, {cx - s * 0.6f, cy + s * 0.5f}, {cx - s * 1.3f, cy + s * 0.5f}};
    g.FillPolygon(&b, pts, 6);
    Gdiplus::Pen pen(gpColor(c), std::max(1.2f, s * 0.22f));
    if (muted) {
        g.DrawLine(&pen, cx + s * 0.7f, cy - s * 0.6f, cx + s * 1.7f, cy + s * 0.6f);
        g.DrawLine(&pen, cx + s * 1.7f, cy - s * 0.6f, cx + s * 0.7f, cy + s * 0.6f);
    } else {
        g.DrawArc(&pen, cx - s * 0.4f, cy - s * 1.0f, s * 1.8f, s * 2.0f, -55.0f, 110.0f);
        g.DrawArc(&pen, cx - s * 0.6f, cy - s * 1.6f, s * 2.8f, s * 3.2f, -55.0f, 110.0f);
    }
}
static void drawFullGlyph(Gdiplus::Graphics& g, RECT r, bool fs, COLORREF c) {
    float cx = (r.left + r.right) / 2.0f, cy = (r.top + r.bottom) / 2.0f;
    float s = (r.right - r.left) * 0.22f;
    Gdiplus::Pen pen(gpColor(c), std::max(1.4f, s * 0.24f));
    pen.SetStartCap(Gdiplus::LineCapRound); pen.SetEndCap(Gdiplus::LineCapRound);
    float k = s * 0.55f;
    float o = fs ? -1.0f : 1.0f; // 전체화면 해제 시 안쪽 방향
    float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (auto& q : corners) {
        float px = cx + q[0] * s, py = cy + q[1] * s;
        if (fs) { px = cx + q[0] * s * 0.35f; py = cy + q[1] * s * 0.35f; }
        g.DrawLine(&pen, px, py, px - q[0] * k * o * (fs ? -1 : 1), py);
        g.DrawLine(&pen, px, py, px, py - q[1] * k * o * (fs ? -1 : 1));
    }
}
static void drawSlider(HDC dc, RECT r, double frac, COLORREF accent) {
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    float cy = (r.top + r.bottom) / 2.0f;
    float th = (float)S(4);
    RECT track = {r.left, (LONG)(cy - th / 2), r.right, (LONG)(cy + th / 2 + 0.5f)};
    gpFillRound(g, track, th / 2, RGB(214, 214, 220));
    int fx = r.left + (int)((r.right - r.left) * clampd(frac, 0, 1));
    if (fx > r.left) {
        RECT f = {r.left, track.top, std::max<LONG>(fx, r.left + (LONG)th), track.bottom};
        gpFillRound(g, f, th / 2, accent);
    }
    float kr = (float)S(7);
    Gdiplus::SolidBrush shadow(Gdiplus::Color(40, 0, 0, 0));
    g.FillEllipse(&shadow, fx - kr, cy - kr + S(1), kr * 2, kr * 2);
    Gdiplus::SolidBrush kb(gpColor(RGB(255, 255, 255)));
    g.FillEllipse(&kb, fx - kr, cy - kr, kr * 2, kr * 2);
    Gdiplus::Pen kp(gpColor(RGB(200, 200, 206)), 1.0f);
    g.DrawEllipse(&kp, fx - kr, cy - kr, kr * 2, kr * 2);
}

static void startUpdateCheck(bool manual);
// 업데이트 확인 버튼: 아래로 향하는 화살표 + 받침 (다운로드 모양)
static void drawUpdateGlyph(Gdiplus::Graphics& g, RECT r, COLORREF c) {
    float cx = (r.left + r.right) / 2.0f, cy = (r.top + r.bottom) / 2.0f;
    float s = (r.right - r.left) * 0.22f;
    Gdiplus::Pen pen(gpColor(c), std::max(1.5f, s * 0.26f));
    pen.SetStartCap(Gdiplus::LineCapRound); pen.SetEndCap(Gdiplus::LineCapRound); pen.SetLineJoin(Gdiplus::LineJoinRound);
    g.DrawLine(&pen, cx, cy - s * 1.25f, cx, cy + s * 0.45f);
    g.DrawLine(&pen, cx - s * 0.75f, cy - s * 0.25f, cx, cy + s * 0.5f);
    g.DrawLine(&pen, cx + s * 0.75f, cy - s * 0.25f, cx, cy + s * 0.5f);
    Gdiplus::PointF tray[4] = {{cx - s * 1.15f, cy + s * 0.55f}, {cx - s * 1.15f, cy + s * 1.25f}, {cx + s * 1.15f, cy + s * 1.25f}, {cx + s * 1.15f, cy + s * 0.55f}};
    g.DrawLines(&pen, tray, 4);
}
static void drawUpdateDot(Gdiplus::Graphics& g, RECT r) {
    float d = (float)S(9);
    float x = r.right - d * 0.9f, y = (float)r.top - d * 0.1f;
    Gdiplus::SolidBrush ring(gpColor(RGB(246, 246, 248)));
    g.FillEllipse(&ring, x - 1.5f, y - 1.5f, d + 3, d + 3);
    Gdiplus::SolidBrush dot(gpColor(RGB(255, 59, 48)));
    g.FillEllipse(&dot, x, y, d, d);
}
static void paintBar(HWND hwnd) {
    PAINTSTRUCT ps;
    BeginPaint(hwnd, &ps);
    RECT rc; GetClientRect(hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    void* bits = nullptr;
    HBITMAP bmp = makeDib(screen, W, H, &bits);
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    if (bits) memset(bits, 0, (size_t)W * H * 4);
    bool glass = g_loaded && !g_audioMode;
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));
        RECT all = {0, 0, W, H};
        if (glass) {
            gpFillRound(g, all, (float)S(20), RGB(18, 18, 22), 105);
            gpStrokeRound(g, all, (float)S(20), RGB(255, 255, 255), 70, 1.0f);
        } else {
            gpFillRound(g, all, (float)S(20), RGB(246, 246, 248));
            gpStrokeRound(g, all, (float)S(20), RGB(214, 214, 220), 255, 1.0f);
        }

        BarLayout L = barLayout(W);
        const COLORREF accent = RGB(0, 122, 255);
        const COLORREF ink = glass ? RGB(255, 255, 255) : RGB(40, 40, 46);
        const COLORREF sub = glass ? RGB(245, 245, 248) : RGB(110, 110, 118);
        double frac = (g_duration > 0) ? g_timePos / g_duration : 0;
        drawSlider(dc, L.seek, frac, accent);
        auto shadowText = [&](const std::wstring& t, RECT r, COLORREF c, int align) {
            if (glass) {
                RECT sh = {r.left + 1, r.top + 1, r.right + 1, r.bottom + 1};
                gpTextLayer(g, t, sh, g_fontBarSmall, RGB(0, 0, 0), 160, align);
            }
            gpTextLayer(g, t, r, g_fontBarSmall, c, 255, align);
        };
        shadowText(fmtTime(g_timePos) + L" / " + fmtTime(g_duration), L.time, sub, 0);
        RECT rt = {W - S(146), L.time.top, W - S(14), L.time.bottom};
        std::wstring fname;
        if (g_index >= 0 && g_index < (int)g_playlist.size()) fname = nameOf(g_playlist[g_index]);
        shadowText(fname, rt, sub, 2);

        COLORREF base = glass ? RGB(255, 255, 255) : RGB(234, 234, 238);
        BYTE btnA = glass ? 55 : 255;
        auto circle = [&](RECT r, int id) {
            COLORREF c = base;
            BYTE a = btnA;
            if (g_barPress == id) { c = glass ? RGB(255, 255, 255) : RGB(206, 206, 212); a = glass ? 110 : 255; }
            else if (g_barHover == id) { c = glass ? RGB(255, 255, 255) : RGB(224, 224, 230); a = glass ? 90 : 255; }
            gpFillCircle(g, r, c, a);
        };
        circle(L.prev, BH_PREV);
        drawSkipGlyph(g, L.prev, false, ink);
        circle(L.next, BH_NEXT);
        drawSkipGlyph(g, L.next, true, ink);
        COLORREF playC = g_barPress == BH_PLAY ? RGB(0, 96, 214) : g_barHover == BH_PLAY ? RGB(20, 134, 255) : accent;
        gpFillCircle(g, L.play, playC, glass ? 210 : 255);
        drawPlayGlyph(g, L.play, g_paused, RGB(255, 255, 255));

        circle(L.volIcon, BH_VOLICON);
        drawSpeakerGlyph(g, L.volIcon, g_muted || g_volume <= 0, ink);
        if (L.vol.right > L.vol.left) drawSlider(dc, L.vol, g_muted ? 0 : g_volume / 130.0, glass ? RGB(235, 235, 240) : RGB(120, 120, 128));

        // 0.2.4: 조작 막대 오른쪽의 업데이트·전체화면 원형 버튼은 없앤다.
        // 업데이트 확인은 시작 시 자동 확인과 오른쪽 클릭 메뉴에 남고, 전체화면은 Enter·더블클릭·F.
    }
    fixTextAlpha((BYTE*)bits, W, H);
    BYTE fade = g_chromeAlpha;
    if (!g_loaded) fade = 255;
    applyFadeAlpha((BYTE*)bits, W, H, fade);
    pushLayered(hwnd, dc, W, H);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp); DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    EndPaint(hwnd, &ps);
}
static bool inRect(const RECT& r, int x, int y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
static bool inCircle(const RECT& r, int x, int y) {
    if (r.right <= r.left) return false;
    double cx = (r.left + r.right) / 2.0, cy = (r.top + r.bottom) / 2.0, rad = (r.right - r.left) / 2.0 + S(2);
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= rad * rad;
}
static int barHitTest(int x, int y, int W) {
    BarLayout L = barLayout(W);
    RECT seekHit = {L.seek.left - S(6), L.seek.top - S(8), L.seek.right + S(6), L.seek.bottom + S(8)};
    RECT volHit = {L.vol.left - S(6), L.vol.top - S(8), L.vol.right + S(6), L.vol.bottom + S(8)};
    if (inRect(seekHit, x, y)) return BH_SEEK;
    if (L.vol.right > L.vol.left && inRect(volHit, x, y)) return BH_VOL;
    if (inCircle(L.play, x, y)) return BH_PLAY;
    if (inCircle(L.prev, x, y)) return BH_PREV;
    if (inCircle(L.next, x, y)) return BH_NEXT;
    if (inCircle(L.volIcon, x, y)) return BH_VOLICON;
    (void)L;
    return BH_NONE;
}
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
static void showSpeedMenu(HWND hwnd);
static LRESULT CALLBACK BarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    RECT rc; GetClientRect(hwnd, &rc);
    int W = rc.right;
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paintBar(hwnd); return 0;
    case WM_MOUSEMOVE: {
        if (cursorMoved()) showBar();
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (g_dragMode == 1) { barSeekTo(x, W); InvalidateRect(hwnd, nullptr, FALSE); }
        else if (g_dragMode == 2) { barVolTo(x, W); InvalidateRect(hwnd, nullptr, FALSE); }
        else {
            int h = barHitTest(x, y, W);
            if (h != g_barHover) { g_barHover = h; InvalidateRect(hwnd, nullptr, FALSE); }
            else hideUpdateTip();
        }
        TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        g_barHover = 0;
        hideUpdateTip();
        InvalidateRect(hwnd, nullptr, FALSE);
        if (g_loaded && !shouldKeepBar() && !cursorInsidePlayer()) showBar(false);
        return 0;
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        SetFocus(g_main);
        SetCapture(hwnd);
        int hit = barHitTest(x, y, W);
        g_barPress = hit;
        if (hit == BH_SEEK) { g_dragMode = 1; barSeekTo(x, W); }
        else if (hit == BH_VOL) { g_dragMode = 2; barVolTo(x, W); }
        showBar();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        int pressed = g_barPress;
        int hit = barHitTest(x, y, W);
        g_barPress = 0;
        bool wasDrag = g_dragMode != 0;
        g_dragMode = 0;
        ReleaseCapture();
        if (!wasDrag && pressed == hit) {
            switch (hit) {
            case BH_PLAY: togglePause(); break;
            case BH_PREV: playNext(-1); break;
            case BH_NEXT: playNext(1); break;
            case BH_VOLICON: g_muted = !g_muted; mpvSetFlag("mute", g_muted ? 1 : 0); showOsd(g_muted ? L"음소거" : L"소리 켜짐"); break;
            }
        }
        g_lastMouse = GetTickCount();
        SetFocus(g_main);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_RBUTTONDOWN: toggleList(); return 0;
    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYDOWN:
        return SendMessageW(g_main, msg, wp, lp);
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (GetKeyState(VK_CONTROL) & 0x8000) stepSpeed(delta > 0 ? 1 : -1);
        else setVolume(g_volume + (delta > 0 ? 5 : -5));
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------- 화면 오버레이 (속도/볼륨/탐색/캡처 알림) ----------
static std::wstring g_osdAction;      // 클릭 시 동작 (캡처 폴더 열기)
static std::wstring g_osdFolder;
static RECT g_osdRect = {};
static void layoutOsd();
static void showOsd(const std::wstring& text, const std::wstring& action, const std::wstring& folder) {
    g_osdText = text;
    g_osdAction = action;
    g_osdFolder = folder;
    g_osdUntil = GetTickCount() + (action.empty() ? 1100 : 3500);
    g_osdAlpha = 235;
    if (g_osd) {
        layoutOsd();
        SetLayeredWindowAttributes(g_osd, 0, g_osdAlpha, LWA_ALPHA);
        ShowWindow(g_osd, SW_SHOWNA);
        InvalidateRect(g_osd, nullptr, FALSE);
    }
}
static void layoutOsd() {
    if (!g_osd || !g_main) return;
    RECT rc; GetClientRect(g_main, &rc);
    HDC dc = GetDC(g_osd);
    HFONT of = (HFONT)SelectObject(dc, g_fontBig);
    SIZE sz = {};
    std::wstring measure = g_osdText + (g_osdAction.empty() ? L"" : L"   " + g_osdAction);
    GetTextExtentPoint32W(dc, measure.c_str(), (int)measure.size(), &sz);
    SelectObject(dc, of);
    ReleaseDC(g_osd, dc);
    int w = std::min((int)rc.right - S(32), (int)sz.cx + S(48));
    int h = S(52);
    int x = (rc.right - w) / 2;
    int y = (g_fullscreen ? S(28) : TITLE_H + S(18));
    g_osdRect = {0, 0, w, h};
    MoveWindow(g_osd, x, y, w, h, TRUE);
    HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, h, h);
    SetWindowRgn(g_osd, rgn, TRUE);
}
static void paintOsd(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC dc0 = BeginPaint(hwnd, &ps);
    RECT rc; GetClientRect(hwnd, &rc);
    HDC dc = CreateCompatibleDC(dc0);
    HBITMAP bmp = CreateCompatibleBitmap(dc0, rc.right, rc.bottom);
    HGDIOBJ ob = SelectObject(dc, bmp);
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.Clear(gpColor(RGB(40, 40, 44)));
        gpFillRound(g, rc, (float)rc.bottom / 2, RGB(44, 44, 48));
        if (g_osdAction.empty()) {
            gpText(g, g_osdText, rc, g_fontBig, RGB(255, 255, 255));
        } else {
            RECT a = rc, b = rc;
            a.left += S(20); a.right = rc.right / 2 + S(30);
            b.left = a.right; b.right -= S(18);
            gpText(g, g_osdText, a, g_fontBar, RGB(255, 255, 255), 0);
            gpText(g, g_osdAction, b, g_fontBarSmall, RGB(120, 180, 255), 2);
        }
    }
    BitBlt(dc0, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp); DeleteDC(dc);
    EndPaint(hwnd, &ps);
}
static LRESULT CALLBACK OsdProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paintOsd(hwnd); return 0;
    case WM_LBUTTONDOWN:
        if (!g_osdAction.empty() && !g_osdFolder.empty()) {
            ShellExecuteW(nullptr, L"open", g_osdFolder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            ShowWindow(hwnd, SW_HIDE);
        }
        SetFocus(g_main);
        return 0;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
static void tickOsd() {
    if (!g_osd || !IsWindowVisible(g_osd)) return;
    DWORD now = GetTickCount();
    if (now < g_osdUntil) return;
    DWORD over = now - g_osdUntil;
    if (over >= 350) {
        ShowWindow(g_osd, SW_HIDE);
        if (g_audioMode) repaintVideo();
        else if (g_main) InvalidateRect(g_main, nullptr, FALSE);
        return;
    }
    BYTE a = (BYTE)(235 - 235 * over / 350);
    SetLayeredWindowAttributes(g_osd, 0, a, LWA_ALPHA);
}

// ---------- 재생 속도 (PotPlayer 방식: C 빠르게, X 느리게, Z 1x) ----------
static const double kSpeeds[] = {0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 1.75, 2.0, 2.5, 3.0};
static const int kSpeedCount = (int)(sizeof(kSpeeds) / sizeof(kSpeeds[0]));
static std::wstring speedText(double v) {
    wchar_t b[16];
    swprintf(b, 16, L"%.2fx", v);
    std::wstring s = b;
    // 1.00x -> 1x, 1.50x -> 1.5x
    if (s.size() > 3 && s[s.size() - 2] == L'0') s.erase(s.size() - 2, 1);
    if (s.size() > 2 && s[s.size() - 2] == L'.') s.erase(s.size() - 2, 1);
    return s;
}
static void setSpeed(double v) {
    g_speed = clampd(v, 0.25, 3.0);
    mpvSetDouble("speed", g_speed);
    showOsd(L"속도 " + speedText(g_speed));
    showBar(); refreshBar();
}
static void stepSpeed(int dir) {
    int best = 0;
    double bd = 1e9;
    for (int i = 0; i < kSpeedCount; i++) {
        double d = std::fabs(kSpeeds[i] - g_speed);
        if (d < bd) { bd = d; best = i; }
    }
    if (bd < 0.001) best += dir;
    else if (dir > 0 && kSpeeds[best] < g_speed) best++;
    else if (dir < 0 && kSpeeds[best] > g_speed) best--;
    best = std::max(0, std::min(kSpeedCount - 1, best));
    setSpeed(kSpeeds[best]);
}
static void showSpeedMenu(HWND hwnd) {
    HMENU m = CreatePopupMenu();
    for (int i = 0; i < kSpeedCount; i++) {
        UINT flags = MF_STRING | (std::fabs(kSpeeds[i] - g_speed) < 0.001 ? MF_CHECKED : 0);
        AppendMenuW(m, flags, 100 + i, speedText(kSpeeds[i]).c_str());
    }
    RECT rc; GetClientRect(hwnd, &rc);
    BarLayout L = barLayout(rc.right);
    POINT pt = {L.speed.left, L.speed.top};
    ClientToScreen(hwnd, &pt);
    g_menuOpen = true;
    showBar();
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
    g_menuOpen = false;
    DestroyMenu(m);
    if (cmd >= 100 && cmd < 100 + kSpeedCount) setSpeed(kSpeeds[cmd - 100]);
    g_lastMouse = GetTickCount();
    SetFocus(g_main);
}

// ---------- 음악 파일: 태그 / 앨범 아트 ----------
static std::wstring mpvGetString(const char* name) {
    char* v = nullptr;
    if (!g_mpv || p_mpv_get_property(g_mpv, name, 1 /*MPV_FORMAT_STRING*/, &v) < 0 || !v) return L"";
    std::wstring w = fromUtf8(v);
    p_mpv_free(v);
    return w;
}
// 파일에 내장된 앨범 아트(ID3v2 APIC, FLAC PICTURE, MP4 covr)를 직접 읽는다.
static bool readWholeFile(const std::wstring& path, std::vector<uint8_t>& out, size_t limit) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0) { CloseHandle(h); return false; }
    size_t n = (size_t)std::min<LONGLONG>(sz.QuadPart, (LONGLONG)limit);
    out.resize(n);
    DWORD got = 0;
    BOOL ok = ReadFile(h, out.data(), (DWORD)n, &got, nullptr);
    CloseHandle(h);
    out.resize(got);
    return ok && got > 0;
}
static uint32_t be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }
static uint32_t syncsafe(const uint8_t* p) { return (uint32_t(p[0] & 0x7f) << 21) | (uint32_t(p[1] & 0x7f) << 14) | (uint32_t(p[2] & 0x7f) << 7) | (p[3] & 0x7f); }
static bool looksLikeImage(const uint8_t* p, size_t n) {
    if (n < 8) return false;
    if (p[0] == 0xFF && p[1] == 0xD8) return true;
    if (p[0] == 0x89 && p[1] == 'P' && p[2] == 'N' && p[3] == 'G') return true;
    if (p[0] == 'B' && p[1] == 'M') return true;
    if (p[0] == 'G' && p[1] == 'I' && p[2] == 'F') return true;
    return false;
}
static bool extractId3(const std::vector<uint8_t>& f, std::vector<uint8_t>& img) {
    if (f.size() < 10 || memcmp(f.data(), "ID3", 3) != 0) return false;
    int ver = f[3];
    uint8_t flags = f[5];
    size_t tagSize = syncsafe(&f[6]);
    size_t pos = 10;
    size_t end = std::min(f.size(), 10 + tagSize);
    if (flags & 0x40) { // extended header
        if (pos + 4 > end) return false;
        size_t ext = ver == 4 ? syncsafe(&f[pos]) : be32(&f[pos]) + 4;
        pos += ext;
    }
    while (pos + 10 <= end) {
        const uint8_t* fr = &f[pos];
        if (fr[0] == 0) break;
        std::string id((const char*)fr, ver == 2 ? 3 : 4);
        size_t fsz = ver == 2 ? ((fr[3] << 16) | (fr[4] << 8) | fr[5]) : (ver == 4 ? syncsafe(&fr[4]) : be32(&fr[4]));
        size_t hdr = ver == 2 ? 6 : 10;
        if (fsz == 0 || pos + hdr + fsz > end) break;
        if (id == "APIC" || id == "PIC") {
            size_t p = pos + hdr, e = p + fsz;
            if (p >= e) break;
            uint8_t enc = f[p++];
            if (id == "PIC") p += 3; else { while (p < e && f[p] != 0) p++; p++; }
            if (p < e) p++; // picture type
            if (enc == 1 || enc == 2) { while (p + 1 < e && !(f[p] == 0 && f[p + 1] == 0)) p += 2; p += 2; }
            else { while (p < e && f[p] != 0) p++; p++; }
            if (p < e && looksLikeImage(&f[p], e - p)) { img.assign(f.begin() + p, f.begin() + e); return true; }
        }
        pos += hdr + fsz;
    }
    return false;
}
static bool extractFlac(const std::vector<uint8_t>& f, std::vector<uint8_t>& img) {
    if (f.size() < 8 || memcmp(f.data(), "fLaC", 4) != 0) return false;
    size_t pos = 4;
    while (pos + 4 <= f.size()) {
        uint8_t type = f[pos] & 0x7f;
        bool last = f[pos] & 0x80;
        size_t len = (f[pos + 1] << 16) | (f[pos + 2] << 8) | f[pos + 3];
        pos += 4;
        if (pos + len > f.size()) break;
        if (type == 6 && len > 32) {
            size_t p = pos;
            p += 4; // picture type
            uint32_t mimeLen = be32(&f[p]); p += 4 + mimeLen;
            if (p + 4 > pos + len) break;
            uint32_t descLen = be32(&f[p]); p += 4 + descLen;
            p += 16; // width, height, depth, colors
            if (p + 4 > pos + len) break;
            uint32_t dataLen = be32(&f[p]); p += 4;
            if (p + dataLen <= pos + len && looksLikeImage(&f[p], dataLen)) { img.assign(f.begin() + p, f.begin() + p + dataLen); return true; }
        }
        pos += len;
        if (last) break;
    }
    return false;
}
static bool extractMp4(const std::vector<uint8_t>& f, std::vector<uint8_t>& img) {
    // 'covr' 박스 안의 data 박스를 찾는다
    for (size_t i = 4; i + 16 < f.size(); i++) {
        if (memcmp(&f[i], "covr", 4) == 0) {
            size_t p = i + 4;
            if (p + 16 > f.size()) return false;
            if (memcmp(&f[p + 4], "data", 4) != 0) continue;
            uint32_t sz = be32(&f[p]);
            size_t start = p + 16;
            if (sz < 16 || p + sz > f.size()) continue;
            if (start < p + sz) {
                img.assign(f.begin() + start, f.begin() + p + sz);
                return !img.empty();
            }
        }
    }
    return false;
}
static HBITMAP bitmapFromBytes(const std::vector<uint8_t>& img) {
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, img.size());
    if (!mem) return nullptr;
    void* dst = GlobalLock(mem);
    memcpy(dst, img.data(), img.size());
    GlobalUnlock(mem);
    IStream* stream = nullptr;
    HBITMAP result = nullptr;
    if (SUCCEEDED(CreateStreamOnHGlobal(mem, TRUE, &stream)) && stream) {
        Gdiplus::Bitmap* bmp = Gdiplus::Bitmap::FromStream(stream);
        if (bmp && bmp->GetLastStatus() == Gdiplus::Ok) {
            bmp->GetHBITMAP(Gdiplus::Color(255, 255, 255), &result);
        }
        delete bmp;
        stream->Release();
    } else {
        GlobalFree(mem);
    }
    return result;
}
static void loadAlbumArt(const std::wstring& path) {
    if (g_art) { DeleteObject(g_art); g_art = nullptr; }
    {
        std::vector<uint8_t> file, img;
        if (readWholeFile(path, file, 64 * 1024 * 1024)) {
            if (extractId3(file, img) || extractFlac(file, img) || extractMp4(file, img)) {
                g_art = bitmapFromBytes(img);
                if (g_art) return;
            }
        }
    }
    IShellItemImageFactory* factory = nullptr;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_IShellItemImageFactory, (void**)&factory)) && factory) {
        SIZE sz = {S(520), S(520)};
        factory->GetImage(sz, SIIGBF_RESIZETOFIT | SIIGBF_BIGGERSIZEOK, &g_art);
        factory->Release();
    }
    if (SUCCEEDED(hrInit)) CoUninitialize();
}
static void refreshNowPlaying() {
    if (g_index < 0 || g_index >= (int)g_playlist.size()) return;
    const std::wstring& path = g_playlist[g_index];
    g_audioMode = isAudioFile(path);
    if (!g_audioMode) {
        // 확장자가 동영상이 아니어도 영상 트랙이 없으면 음악으로 취급
        std::wstring vf = mpvGetString("video-format");
        if (vf.empty() && !isVideoFile(path)) g_audioMode = true;
    }
    if (g_audioMode) {
        g_mediaTitle = mpvGetString("metadata/by-key/Title");
        if (g_mediaTitle.empty()) g_mediaTitle = mpvGetString("metadata/by-key/title");
        g_mediaArtist = mpvGetString("metadata/by-key/Artist");
        if (g_mediaArtist.empty()) g_mediaArtist = mpvGetString("metadata/by-key/artist");
        g_mediaAlbum = mpvGetString("metadata/by-key/Album");
        if (g_mediaAlbum.empty()) g_mediaAlbum = mpvGetString("metadata/by-key/album");
        if (g_mediaTitle.empty()) {
            g_mediaTitle = nameOf(path);
            size_t dot = g_mediaTitle.find_last_of(L'.');
            if (dot != std::wstring::npos) g_mediaTitle = g_mediaTitle.substr(0, dot);
        }
        loadAlbumArt(path);
    } else {
        if (g_art) { DeleteObject(g_art); g_art = nullptr; }
    }
    if (g_title) InvalidateRect(g_title, nullptr, FALSE);
    InvalidateRect(g_main, nullptr, FALSE);
}

static void drawMusicViewDirect(HDC target);
static void drawMusicView(HDC target) {
    // WM_PAINT의 갱신 영역 클립이 GDI+ 그리기에도 남으면, mpv가 검게 스왑한 뒤
    // 음악 화면이 OSD 자리처럼 일부만 칠해진다. 메모리 비트맵에 그린 뒤 클립을 풀고 복사한다.
    RECT rc; GetClientRect(g_main, &rc);
    int W = std::max(1, (int)rc.right), H = std::max(1, (int)rc.bottom);
    HDC mem = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, W, H);
    HGDIOBJ old = SelectObject(mem, bmp);
    drawMusicViewDirect(mem);
    int saved = SaveDC(target);
    SelectClipRgn(target, nullptr);
    BitBlt(target, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    RestoreDC(target, saved);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}
static void drawMusicViewDirect(HDC target) {
    RECT rc; GetClientRect(g_main, &rc);
    int W = rc.right, H = rc.bottom;
    Gdiplus::Graphics g(target);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    Gdiplus::LinearGradientBrush bg(Gdiplus::Point(0, 0), Gdiplus::Point(0, H),
        gpColor(RGB(250, 250, 252)), gpColor(RGB(232, 234, 240)));
    g.FillRectangle(&bg, 0, 0, W, H);
    int top = g_fullscreen ? S(20) : TITLE_H;
    int bottom = H - (g_barVisible ? BAR_H + S(BAR_MARGIN) + S(12) : S(24));
    int availH = std::max(S(80), bottom - top);
    int art = std::min({W * 46 / 100, availH * 58 / 100, S(340)});
    art = std::max(art, S(64));
    int textH = S(84);
    int totalH = art + S(26) + textH;
    int y = top + std::max(0, (availH - totalH) / 2);
    int x = (W - art) / 2;
    RECT ar = {x, y, x + art, y + art};
    // 그림자
    for (int i = 6; i >= 1; i--) {
        RECT sh = {ar.left - i, ar.top + S(4) - i / 2, ar.right + i, ar.bottom + S(8) + i};
        gpFillRound(g, sh, (float)S(18) + i, RGB(120, 124, 140), (BYTE)(10));
    }
    if (g_art) {
        Gdiplus::Bitmap* bmp = Gdiplus::Bitmap::FromHBITMAP(g_art, nullptr);
        if (bmp && bmp->GetLastStatus() == Gdiplus::Ok) {
            Gdiplus::GraphicsPath clip;
            gpRoundPath(clip, (float)ar.left, (float)ar.top, (float)art, (float)art, (float)S(18));
            g.SetClip(&clip);
            // 비율 유지하며 채우기 (가운데 기준)
            float bw = (float)bmp->GetWidth(), bh = (float)bmp->GetHeight();
            float scale = std::max(art / bw, art / bh);
            float dw = bw * scale, dh = bh * scale;
            g.DrawImage(bmp, ar.left + (art - dw) / 2, ar.top + (art - dh) / 2, dw, dh);
            g.ResetClip();
        }
        delete bmp;
    } else {
        Gdiplus::LinearGradientBrush ph(Gdiplus::Point(ar.left, ar.top), Gdiplus::Point(ar.right, ar.bottom),
            gpColor(RGB(255, 122, 150)), gpColor(RGB(150, 92, 255)));
        Gdiplus::GraphicsPath clip;
        gpRoundPath(clip, (float)ar.left, (float)ar.top, (float)art, (float)art, (float)S(18));
        g.FillPath(&ph, &clip);
        // 음표
        float cx = (ar.left + ar.right) / 2.0f, cy = (ar.top + ar.bottom) / 2.0f;
        float s = art * 0.16f;
        Gdiplus::SolidBrush white(Gdiplus::Color(235, 255, 255, 255));
        g.FillEllipse(&white, cx - s * 1.25f, cy + s * 0.55f, s * 1.15f, s * 0.85f);
        g.FillEllipse(&white, cx + s * 0.35f, cy + s * 0.2f, s * 1.15f, s * 0.85f);
        Gdiplus::Pen stem(Gdiplus::Color(235, 255, 255, 255), s * 0.22f);
        g.DrawLine(&stem, cx - s * 0.18f, cy + s * 0.95f, cx - s * 0.18f, cy - s * 1.25f);
        g.DrawLine(&stem, cx + s * 1.42f, cy + s * 0.6f, cx + s * 1.42f, cy - s * 1.6f);
        Gdiplus::PointF beam[4] = {{cx - s * 0.18f, cy - s * 1.25f}, {cx + s * 1.42f, cy - s * 1.6f},
                                   {cx + s * 1.42f, cy - s * 1.05f}, {cx - s * 0.18f, cy - s * 0.7f}};
        g.FillPolygon(&white, beam, 4);
    }
    RECT t1 = {S(24), ar.bottom + S(22), W - S(24), ar.bottom + S(22) + S(36)};
    gpText(g, g_mediaTitle, t1, g_fontTitle, RGB(28, 28, 32));
    std::wstring sub = g_mediaArtist;
    if (!g_mediaAlbum.empty()) sub += (sub.empty() ? L"" : L" — ") + g_mediaAlbum;
    if (sub.empty()) sub = L"알 수 없는 아티스트";
    RECT t2 = {S(24), t1.bottom, W - S(24), t1.bottom + S(28)};
    gpText(g, sub, t2, g_fontBar, RGB(120, 120, 128));
}

// ---------- 캡처 (P): 디코딩된 원본 프레임만 PNG로 저장 ----------
static std::wstring g_lastCapture;
static void captureFrame() {
    if (!g_loaded || g_index < 0 || g_index >= (int)g_playlist.size()) {
        showOsd(L"재생 중인 파일이 없어요");
        return;
    }
    if (g_audioMode) {
        showOsd(L"동영상에서만 캡처할 수 있어요");
        return;
    }
    PWSTR pics = nullptr;
    std::wstring base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pics)) && pics) {
        base = pics;
        CoTaskMemFree(pics);
    } else {
        wchar_t prof[MAX_PATH];
        GetEnvironmentVariableW(L"USERPROFILE", prof, MAX_PATH);
        base = std::wstring(prof) + L"\\Pictures";
    }
    std::wstring dir = base + L"\\간단재생기 캡처";
    CreateDirectoryW(base.c_str(), nullptr);
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring stem = nameOf(g_playlist[g_index]);
    size_t dot = stem.find_last_of(L'.');
    if (dot != std::wstring::npos) stem = stem.substr(0, dot);
    double pos = mpvGetDouble("time-pos", g_timePos);
    int ms = (int)std::llround(pos * 1000.0);
    wchar_t tbuf[40];
    swprintf(tbuf, 40, L"_%02d-%02d-%02d.%03d", ms / 3600000, (ms / 60000) % 60, (ms / 1000) % 60, ms % 1000);
    std::wstring file = dir + L"\\" + stem + tbuf + L".png";
    for (int n = 2; GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES; n++)
        file = dir + L"\\" + stem + tbuf + L" (" + std::to_wstring(n) + L").png";
    std::string u8 = toUtf8(file);
    // "video": 원본 해상도의 디코딩 프레임, 자막/OSD/레터박스 없음
    const char* args[] = {"screenshot-to-file", u8.c_str(), "video", nullptr};
    int r = p_mpv_command(g_mpv, args);
    if (r < 0) {
        showOsd(L"캡처에 실패했어요");
        return;
    }
    g_lastCapture = file;
    showOsd(L"캡처 저장됨", L"폴더 열기", dir);
}

// ---------- macOS 스타일 타이틀 바 (신호등 버튼) ----------
static bool playbackChrome() { return g_loaded; }
static int trafficClusterW() { return S(14) + 3 * S(12) + 2 * S(8) + S(14); }
static RECT trafficRect(int i) {
    // 오른쪽 위: 0 최소화(노랑), 1 최대화(초록), 2 닫기(빨강)
    int d = S(12), gap = S(8);
    RECT rc = {};
    if (g_title) GetClientRect(g_title, &rc);
    int cy = playbackChrome() ? (rc.bottom / 2) : TITLE_H / 2;
    int right = rc.right - S(14);
    int x = right - (3 - i) * d - (2 - i) * gap;
    return {x, cy - d / 2, x + d, cy - d / 2 + d};
}
static int trafficHit(int x, int y) {
    for (int i = 0; i < 3; i++) {
        RECT r = trafficRect(i);
        RECT hit = {r.left - S(3), r.top - S(4), r.right + S(3), r.bottom + S(4)};
        if (inRect(hit, x, y)) return i + 1;
    }
    return 0;
}
static RECT titleUpdateRect() {
    RECT rc = {};
    if (g_title) GetClientRect(g_title, &rc);
    int d = S(26);
    int clusterLeft = rc.right - trafficClusterW();
    int right = clusterLeft - S(6);
    int cy = TITLE_H / 2;
    return {right - d, cy - d / 2, right, cy + d / 2};
}


static HWND g_tipWnd = nullptr;
static void hideUpdateTip() {
    if (g_tipWnd && IsWindowVisible(g_tipWnd)) ShowWindow(g_tipWnd, SW_HIDE);
}
static LRESULT CALLBACK TipProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc0 = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        HDC dc = CreateCompatibleDC(dc0);
        HBITMAP bmp = CreateCompatibleBitmap(dc0, rc.right, rc.bottom);
        HGDIOBJ ob = SelectObject(dc, bmp);
        {
            Gdiplus::Graphics g(dc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.Clear(gpColor(RGB(40, 40, 46)));
            RECT tr = {0, 0, rc.right, rc.bottom};
            gpText(g, L"업데이트 확인", tr, g_fontBarSmall, RGB(255, 255, 255));
        }
        BitBlt(dc0, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, ob); DeleteObject(bmp); DeleteDC(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    return DefWindowProcW(hwnd, msg, wp, lp);
}
static void showUpdateTip(HWND owner, RECT local) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = TipProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"VideoPlayerTip";
        RegisterClassW(&wc);
        reg = true;
    }
    if (!g_tipWnd) {
        g_tipWnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST, L"VideoPlayerTip", L"",
            WS_POPUP, 0, 0, 10, 10, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    }
    POINT pt = {local.left, local.bottom + S(4)};
    ClientToScreen(owner, &pt);
    int w = S(92), h = S(26);
    int x = pt.x + (local.right - local.left) / 2 - w / 2;
    int y = pt.y;
    RECT wr; GetWindowRect(g_main, &wr);
    if (y + h > wr.bottom - S(4)) {
        POINT above = {local.left, local.top - S(4)};
        ClientToScreen(owner, &above);
        y = above.y - h;
    }
    if (x + w > wr.right - S(4)) x = wr.right - S(4) - w;
    if (x < wr.left + S(4)) x = wr.left + S(4);
    SetWindowPos(g_tipWnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_tipWnd, nullptr, FALSE);
}
static void refreshUpdateTooltips() {}

static void paintTitle(HWND hwnd) {
    PAINTSTRUCT ps;
    BeginPaint(hwnd, &ps);
    RECT rc; GetClientRect(hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    void* bits = nullptr;
    HBITMAP bmp = makeDib(screen, W, H, &bits);
    HGDIOBJ ob = SelectObject(dc, bmp);
    if (bits) memset(bits, 0, (size_t)W * H * 4);
    bool overlay = playbackChrome();
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        bool active = GetForegroundWindow() == g_main;
        if (!overlay) {
            g.Clear(gpColor(RGB(246, 246, 248)));
            Gdiplus::Pen line(gpColor(RGB(222, 222, 228)), 1.0f);
            g.DrawLine(&line, 0, H - 1, W, H - 1);
        } else {
            g.Clear(Gdiplus::Color(0, 0, 0, 0));
        }
        COLORREF dimTop[3] = {RGB(176, 136, 58), RGB(46, 132, 62), RGB(176, 78, 72)};
        COLORREF dimBot[3] = {RGB(112, 80, 24), RGB(16, 78, 30), RGB(112, 40, 38)};
        COLORREF vividTop[3] = {RGB(255, 220, 120), RGB(110, 232, 126), RGB(255, 150, 142)};
        COLORREF vividBot[3] = {RGB(254, 188, 46), RGB(40, 200, 64), RGB(255, 95, 87)};
        COLORREF rimDim[3] = {RGB(96, 68, 18), RGB(12, 64, 24), RGB(96, 32, 30)};
        COLORREF rimLit[3] = {RGB(196, 138, 20), RGB(22, 140, 42), RGB(196, 62, 56)};
        for (int i = 0; i < 3; i++) {
            RECT r = trafficRect(i);
            bool lit = (g_titleHotIndex == i + 1);
            float x = (float)r.left, y = (float)r.top;
            float d = (float)(r.right - r.left);
            if (lit) {
                Gdiplus::SolidBrush glow(Gdiplus::Color(78, GetRValue(vividBot[i]), GetGValue(vividBot[i]), GetBValue(vividBot[i])));
                g.FillEllipse(&glow, x - (float)S(3), y - (float)S(3), d + (float)S(6), d + (float)S(6));
            }
            COLORREF top = lit ? vividTop[i] : (active ? dimTop[i] : RGB(188, 188, 194));
            COLORREF bot = lit ? vividBot[i] : (active ? dimBot[i] : RGB(150, 150, 156));
            BYTE ca = lit ? 255 : (overlay ? 190 : 255);
            Gdiplus::LinearGradientBrush grad(
                Gdiplus::PointF(x, y - 0.5f), Gdiplus::PointF(x, y + d + 0.5f),
                Gdiplus::Color(ca, GetRValue(top), GetGValue(top), GetBValue(top)),
                Gdiplus::Color(ca, GetRValue(bot), GetGValue(bot), GetBValue(bot)));
            g.FillEllipse(&grad, x, y, d, d);
            // 위쪽 가장자리의 부드러운 하이라이트
            Gdiplus::GraphicsPath hp;
            hp.AddEllipse(x + d * 0.16f, y + d * 0.08f, d * 0.68f, d * 0.46f);
            Gdiplus::PathGradientBrush hb(&hp);
            hb.SetCenterColor(Gdiplus::Color(lit ? 150 : 90, 255, 255, 255));
            Gdiplus::Color edge(0, 255, 255, 255);
            INT one = 1;
            hb.SetSurroundColors(&edge, &one);
            g.FillPath(&hb, &hp);
            // 작은 반사광
            Gdiplus::SolidBrush spec(Gdiplus::Color(lit ? 210 : 130, 255, 255, 255));
            g.FillEllipse(&spec, x + d * 0.28f, y + d * 0.16f, d * 0.22f, d * 0.14f);
            COLORREF rim = lit ? rimLit[i] : (active ? rimDim[i] : RGB(140, 140, 146));
            Gdiplus::Pen ep(Gdiplus::Color(lit ? 230 : 200, GetRValue(rim), GetGValue(rim), GetBValue(rim)), std::max(1.0f, d * 0.08f));
            g.DrawEllipse(&ep, x + 0.4f, y + 0.4f, d - 0.8f, d - 0.8f);
            if (g_titleHot && active) {
                float cx = (r.left + r.right) / 2.0f, cy = (r.top + r.bottom) / 2.0f;
                float s2 = (r.right - r.left) * 0.24f;
                Gdiplus::Pen gp(Gdiplus::Color(190, 60, 20, 10), std::max(1.0f, (float)S(1.3)));
                if (i == 2) {
                    g.DrawLine(&gp, cx - s2, cy - s2, cx + s2, cy + s2);
                    g.DrawLine(&gp, cx + s2, cy - s2, cx - s2, cy + s2);
                } else if (i == 0) {
                    g.DrawLine(&gp, cx - s2 * 1.2f, cy, cx + s2 * 1.2f, cy);
                } else {
                    Gdiplus::SolidBrush gb(Gdiplus::Color(200, 0, 70, 10));
                    if (!g_fullscreen) {
                        Gdiplus::PointF a[3] = {{cx - s2 * 1.3f, cy - s2 * 1.3f}, {cx + s2 * 0.9f, cy - s2 * 1.3f}, {cx - s2 * 1.3f, cy + s2 * 0.9f}};
                        Gdiplus::PointF b[3] = {{cx + s2 * 1.3f, cy + s2 * 1.3f}, {cx - s2 * 0.9f, cy + s2 * 1.3f}, {cx + s2 * 1.3f, cy - s2 * 0.9f}};
                        g.FillPolygon(&gb, a, 3);
                        g.FillPolygon(&gb, b, 3);
                    } else {
                        Gdiplus::PointF a[3] = {{cx - s2 * 0.2f, cy - s2 * 0.2f}, {cx - s2 * 1.5f, cy - s2 * 0.2f}, {cx - s2 * 0.2f, cy - s2 * 1.5f}};
                        Gdiplus::PointF b[3] = {{cx + s2 * 0.2f, cy + s2 * 0.2f}, {cx + s2 * 1.5f, cy + s2 * 0.2f}, {cx + s2 * 0.2f, cy + s2 * 1.5f}};
                        g.FillPolygon(&gb, a, 3);
                        g.FillPolygon(&gb, b, 3);
                    }
                }
            }

        }
        if (!overlay) {
            RECT tr = {S(90), 0, W - S(90), H};
            gpTextLayer(g, L"간단재생기", tr, g_fontBarSmall, active ? RGB(60, 60, 66) : RGB(150, 150, 156), 255, 1);
            // 0.2.4: 파일 없는 화면의 업데이트 버튼도 없앤다.
        }
    }
    BYTE fade = (!g_loaded) ? 255 : g_chromeAlpha;
    applyFadeAlpha((BYTE*)bits, W, H, fade);
    pushLayered(hwnd, dc, W, H);
    SelectObject(dc, ob);
    DeleteObject(bmp); DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    EndPaint(hwnd, &ps);
}
static LRESULT CALLBACK TitleProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_NCHITTEST: {
        if (playbackChrome()) {
            POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &pt);
            if (!trafficHit(pt.x, pt.y)) return HTTRANSPARENT;
        }
        return HTCLIENT;
    }
    case WM_PAINT: paintTitle(hwnd); return 0;
    case WM_MOUSEMOVE: {
        if (cursorMoved()) showBar();
        int xh = GET_X_LPARAM(lp), yh = GET_Y_LPARAM(lp);
        int idx = trafficHit(xh, yh);
        bool hot = idx != 0 || !playbackChrome();
        if (hot != g_titleHot || idx != g_titleHotIndex) {
            g_titleHot = hot;
            g_titleHotIndex = idx;
            presentLayered(hwnd);
        }
        {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            bool uh = !playbackChrome() && inRect(titleUpdateRect(), x, y);
            if (uh != g_titleUpdateHot) { g_titleUpdateHot = uh; InvalidateRect(hwnd, nullptr, FALSE); }
            if (uh) showUpdateTip(hwnd, titleUpdateRect()); else hideUpdateTip();
        }
        TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        g_titleHot = false;
        g_titleHotIndex = 0;
        g_titleUpdateHot = false;
        hideUpdateTip();
        presentLayered(hwnd);
        if (g_loaded && !shouldKeepBar() && !cursorInsidePlayer()) showBar(false);
        return 0;
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        int hit = trafficHit(x, y);
        if (hit == 1) { ShowWindow(g_main, SW_MINIMIZE); return 0; }
        if (hit == 2) {
            if (g_fullscreen) setFullscreen(false);
            else ShowWindow(g_main, IsZoomed(g_main) ? SW_RESTORE : SW_MAXIMIZE);
            return 0;
        }
        if (hit == 3) { PostMessageW(g_main, WM_CLOSE, 0, 0); return 0; }
        // 위쪽 가장자리: 크기 조절
        if (y < S(5) && !IsZoomed(g_main)) {
            ReleaseCapture();
            SendMessageW(g_main, WM_NCLBUTTONDOWN, HTTOP, lp);
            return 0;
        }
        ReleaseCapture();
        POINT pt = {x, y};
        ClientToScreen(hwnd, &pt);
        SendMessageW(g_main, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(pt.x, pt.y));
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (trafficHit(x, y)) return 0;
        ShowWindow(g_main, IsZoomed(g_main) ? SW_RESTORE : SW_MAXIMIZE);
        return 0;
    }
    case WM_RBUTTONDOWN: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ClientToScreen(hwnd, &pt);
        SendMessageW(g_main, WM_NCRBUTTONDOWN, HTCAPTION, MAKELPARAM(pt.x, pt.y));
        return 0;
    }
    case WM_KEYDOWN:
    case WM_KEYUP:
        return SendMessageW(g_main, msg, wp, lp);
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
    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYDOWN:
        return SendMessageW(g_main, msg, wp, lp);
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
    ofn.lpstrFilter = L"미디어 파일\0*.mp4;*.mkv;*.avi;*.mov;*.webm;*.wmv;*.flv;*.m4v;*.mpg;*.mpeg;*.ts;*.m2ts;*.mts;*.m2t;*.tp;*.trp;*.3gp;*.ogv;*.vob;*.mxf;*.mp3;*.m4a;*.aac;*.flac;*.wav;*.ogg;*.oga;*.opus;*.wma;*.aiff;*.aif;*.ape;*.mka;*.m4b\0"
                      L"동영상 파일\0*.mp4;*.mkv;*.avi;*.mov;*.webm;*.wmv;*.flv;*.m4v;*.mpg;*.mpeg;*.ts;*.m2ts;*.mts;*.m2t;*.tp;*.trp;*.3gp;*.ogv;*.vob;*.mxf\0"
                      L"음악 파일\0*.mp3;*.m4a;*.aac;*.flac;*.wav;*.ogg;*.oga;*.opus;*.wma;*.aiff;*.aif;*.ape;*.mka;*.m4b\0"
                      L"모든 파일\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle = L"동영상·음악 열기";
    if (ensureDefaultDir()) ofn.lpstrInitialDir = DEFAULT_DIR;
    g_dialogOpen = true;
    BOOL ok = GetOpenFileNameW(&ofn);
    g_dialogOpen = false;
    if (ok) openFile(file);
    SetFocus(g_main);
    showBar();
}
static void drawSubtitleGL(int w, int h);
static std::wstring subtitleDisplayText();
static void ensureSubtitleSelected();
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
    drawSubtitleGL(w, h);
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
            refreshNowPlaying();
            if (g_audioMode) {
                InvalidateRect(g_main, nullptr, FALSE);
                SetTimer(g_main, 5, 120, nullptr);
            }
            g_lastMouse = GetTickCount();
            layoutChildren();
            loadExternalSubtitles();
            ensureSubtitleSelected();
        }
    }
    // keep-open=yes 이면 EOF에서 END_FILE이 오지 않고 eof-reached가 켜진다. 기존처럼 다음 파일로 넘어간다.
    if (g_loaded && mpvGetFlag("eof-reached", 0)) {
        if (!g_eofHandled) {
            g_eofHandled = true;
            if (g_index + 1 < (int)g_playlist.size()) playNext(1);
            else { g_paused = true; mpvSetFlag("pause", 1); }
        }
    } else {
        g_eofHandled = false;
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

// ---------- 자막 ----------
struct SubTrack { long long id; std::wstring label; bool selected; bool external; std::wstring file; };
static bool isSubtitleFile(const std::wstring& p) {
    std::wstring e = lowerExt(p);
    return e == L"srt" || e == L"smi" || e == L"sami" || e == L"ass" || e == L"ssa" || e == L"vtt" || e == L"sub";
}
static std::wstring stemOf(const std::wstring& name) {
    size_t dot = name.find_last_of(L'.');
    return dot == std::wstring::npos ? name : name.substr(0, dot);
}
static std::wstring lowerW(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}
static std::vector<SubTrack> subtitleTracks() {
    std::vector<SubTrack> out;
    long long n = mpvGetInt64("track-list/count", 0);
    for (long long i = 0; i < n; i++) {
        std::string base = "track-list/" + std::to_string(i);
        if (mpvGetString((base + "/type").c_str()) != L"sub") continue;
        SubTrack t;
        t.id = mpvGetInt64((base + "/id").c_str(), 0);
        t.selected = mpvGetFlag((base + "/selected").c_str(), 0) != 0;
        t.external = mpvGetFlag((base + "/external").c_str(), 0) != 0;
        t.file = mpvGetString((base + "/external-filename").c_str());
        std::wstring lang = mpvGetString((base + "/lang").c_str());
        std::wstring title = mpvGetString((base + "/title").c_str());
        std::wstring label;
        if (t.external && !t.file.empty()) label = nameOf(t.file);
        else {
            label = L"내장 자막 " + std::to_wstring(t.id);
            if (!lang.empty()) label += L" (" + lang + L")";
            if (!title.empty()) label += L" " + title;
        }
        t.label = label;
        out.push_back(t);
    }
    return out;
}
// 같은 폴더의 같은 이름 자막(name.srt, name.ko.srt 등)을 불러온다. mpv가 이미 불러온 것은 건너뛴다.
static void loadExternalSubtitles() {
    if (!g_loaded || g_index < 0 || g_index >= (int)g_playlist.size() || g_audioMode) return;
    const std::wstring media = g_playlist[g_index];
    std::wstring dir = dirOf(media);
    std::wstring stem = lowerW(stemOf(nameOf(media)));
    if (stem.empty()) return;
    auto existing = subtitleTracks();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(joinPath(dir, L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    std::vector<std::wstring> found;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring name = fd.cFileName;
        if (!isSubtitleFile(name)) continue;
        std::wstring low = lowerW(name);
        if (low.rfind(stem, 0) != 0) continue;
        wchar_t next = low.size() > stem.size() ? low[stem.size()] : 0;
        if (next != L'.') continue; // "name2.srt" 같은 다른 파일은 제외
        bool dup = false;
        for (auto& t : existing) if (t.external && lowerW(nameOf(t.file)) == low) dup = true;
        if (!dup) found.push_back(joinPath(dir, name));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(found.begin(), found.end(), [](const std::wstring& a, const std::wstring& b) { return StrCmpLogicalW(a.c_str(), b.c_str()) < 0; });
    bool first = existing.empty();
    for (auto& f : found) {
        std::string u = toUtf8(f);
        const char* flag = first ? "select" : "auto";
        const char* args[] = {"sub-add", u.c_str(), flag, nullptr};
        int rc = p_mpv_command(g_mpv, args);
        first = false;
    }
}
static bool subtitlesVisible() { return g_subUserVisible; }
static void toggleSubtitles() {
    auto tracks = subtitleTracks();
    if (tracks.empty()) { showOsd(L"자막 없음"); return; }
    bool on = subtitlesVisible();
    g_subUserVisible = !on;
    showOsd(on ? L"자막 끔" : L"자막 켬");
}
// S: 다음 자막 트랙으로, 마지막 다음에는 자막 끔, 그다음 첫 트랙
static void cycleSubtitles() {
    auto tracks = subtitleTracks();
    if (tracks.empty()) { showOsd(L"자막 없음"); return; }
    if (!subtitlesVisible()) {
        g_subUserVisible = true;
        std::string id = std::to_string(tracks[0].id);
        const char* args[] = {"set", "sid", id.c_str(), nullptr};
        p_mpv_command(g_mpv, args);
        showOsd(L"자막: " + tracks[0].label);
        return;
    }
    int cur = -1;
    for (int i = 0; i < (int)tracks.size(); i++) if (tracks[i].selected) cur = i;
    if (cur + 1 < (int)tracks.size()) {
        std::string id = std::to_string(tracks[cur + 1].id);
        const char* args[] = {"set", "sid", id.c_str(), nullptr};
        p_mpv_command(g_mpv, args);
        showOsd(L"자막: " + tracks[cur + 1].label);
    } else {
        g_subUserVisible = false;
        showOsd(L"자막 끔");
    }
}
static void selectSubtitle(long long id) {
    g_subUserVisible = true;
    std::string s = std::to_string(id);
    const char* args[] = {"set", "sid", s.c_str(), nullptr};
    p_mpv_command(g_mpv, args);
}
static void ensureSubtitleSelected() {
    if (!g_loaded || g_audioMode) return;
    auto tracks = subtitleTracks();
    if (tracks.empty()) return;
    for (auto& t : tracks) if (t.selected) return;
    selectSubtitle(tracks[0].id);
}
static bool loadDroppedSubtitle(const std::wstring& path) {
    if (!g_loaded) { showOsd(L"먼저 영상을 열어 주세요"); return false; }
    std::string u = toUtf8(path);
    const char* args[] = {"sub-add", u.c_str(), "select", nullptr};
    if (p_mpv_command(g_mpv, args) < 0) { showOsd(L"자막을 불러오지 못했어요"); return false; }
    g_subUserVisible = true;
    showOsd(L"자막 불러옴: " + nameOf(path));
    return true;
}



static GLuint g_subTex = 0;
static int g_subTexW = 0, g_subTexH = 0;
static std::wstring g_subTexText;
static void rebuildSubtitleTexture(const std::wstring& text, int W, int H) {
    if (g_subTex && text == g_subTexText && W == g_subTexW && H == g_subTexH) return;
    g_subTexText = text; g_subTexW = W; g_subTexH = H;
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ ob = SelectObject(dc, bmp);
    if (bits) memset(bits, 0, (size_t)W * H * 4);
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
        Gdiplus::FontFamily ff(L"Malgun Gothic");
        Gdiplus::FontFamily fallback(L"NanumGothic");
        const Gdiplus::FontFamily* fam = ff.IsAvailable() ? &ff : (fallback.IsAvailable() ? &fallback : Gdiplus::FontFamily::GenericSansSerif());
        float px = (float)std::max(S(18), (int)(H * 0.62f));
        Gdiplus::StringFormat fmt;
        fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
        fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        Gdiplus::GraphicsPath path;
        Gdiplus::RectF layout(0, 0, (float)W, (float)H);
        path.AddString(text.c_str(), -1, fam, Gdiplus::FontStyleBold, px, layout, &fmt);
        Gdiplus::Pen outline(Gdiplus::Color(235, 0, 0, 0), std::max(2.0f, px * 0.11f));
        outline.SetLineJoin(Gdiplus::LineJoinRound);
        g.DrawPath(&outline, &path);
        Gdiplus::SolidBrush fill(Gdiplus::Color(255, 255, 255, 255));
        g.FillPath(&fill, &path);
    }
    if (!g_subTex) glGenTextures(1, &g_subTex);
    glBindTexture(GL_TEXTURE_2D, g_subTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, 0x80E1 /*GL_BGRA*/, GL_UNSIGNED_BYTE, bits);
    SelectObject(dc, ob); DeleteObject(bmp); DeleteDC(dc); ReleaseDC(nullptr, screen);
}
static void drawSubtitleGL(int w, int h) {
    std::wstring text = subtitleDisplayText();
    if (text.empty() || w < 8 || h < 8) return;
    int lines = 1 + (int)std::count(text.begin(), text.end(), L'\n');
    int lineH = std::max(S(26), h / 13);
    int th = lineH * lines + S(8);
    int tw = std::max(8, w - S(40));
    int marginBottom = (g_barVisible && !g_fullscreen) ? BAR_H + S(BAR_MARGIN) + S(14) : std::max(S(18), h / 18);
    if (g_fullscreen) marginBottom = std::max(S(30), h / 14);
    rebuildSubtitleTexture(text, tw, th);
    if (!g_subTex) return;
    float x0 = (float)S(20);
    float y0 = (float)marginBottom; // bottom-left origin
    float x1 = x0 + tw;
    float y1 = y0 + th;
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_TEXTURE_BIT | GL_CURRENT_BIT);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, w, 0, h, -1, 1);
    glMatrixMode(GL_MODELVIEW); glPushMatrix(); glLoadIdentity();
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindTexture(GL_TEXTURE_2D, g_subTex);
    glColor4f(1, 1, 1, 1);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 1); glVertex2f(x0, y0);
    glTexCoord2f(1, 1); glVertex2f(x1, y0);
    glTexCoord2f(1, 0); glVertex2f(x1, y1);
    glTexCoord2f(0, 0); glVertex2f(x0, y1);
    glEnd();
    glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopAttrib();
}

// ---------- 자막 표시 (libmpv 렌더 API가 OSD/자막을 그리지 않는 환경을 위해 직접 그림) ----------
static HWND g_subWnd = nullptr;
static std::wstring g_subShown;
static HFONT g_subFont = nullptr;
static const COLORREF SUB_KEY = RGB(1, 1, 1);
static std::wstring subtitleDisplayText() {
    if (!g_loaded || g_audioMode) return L"";
    if (!g_subUserVisible) return L"";
    std::wstring s = mpvGetString("sub-text");
    while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r' || s.back() == L' ')) s.pop_back();
    return s;
}
static void renderSubtitleLayer(HWND hwnd) {
    RECT rc; GetClientRect(hwnd, &rc);
    int W = std::max(1, (int)rc.right), H = std::max(1, (int)rc.bottom);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ ob = SelectObject(dc, bmp);
    if (bits) memset(bits, 0, (size_t)W * H * 4);
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
        Gdiplus::FontFamily ff(L"Malgun Gothic");
        Gdiplus::FontFamily fallback(L"NanumGothic");
        const Gdiplus::FontFamily* fam = ff.IsAvailable() ? &ff : (fallback.IsAvailable() ? &fallback : Gdiplus::FontFamily::GenericSansSerif());
        float px = (float)std::max(S(18), (int)(H * 0.62f));
        Gdiplus::StringFormat fmt;
        fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
        fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        Gdiplus::GraphicsPath path;
        Gdiplus::RectF layout(0, 0, (float)W, (float)H);
        path.AddString(g_subShown.c_str(), -1, fam, Gdiplus::FontStyleBold, px, layout, &fmt);
        Gdiplus::Pen outline(Gdiplus::Color(235, 0, 0, 0), std::max(2.0f, px * 0.11f));
        outline.SetLineJoin(Gdiplus::LineJoinRound);
        g.DrawPath(&outline, &path);
        Gdiplus::SolidBrush fill(Gdiplus::Color(255, 255, 255, 255));
        g.FillPath(&fill, &path);
    }
    // GDI+는 알파를 미리 곱하지 않으므로 UpdateLayeredWindow용으로 프리멀티플라이
    if (bits) {
        BYTE* p = (BYTE*)bits;
        for (int i = 0; i < W * H; i++, p += 4) {
            BYTE a = p[3];
            p[0] = (BYTE)(p[0] * a / 255);
            p[1] = (BYTE)(p[1] * a / 255);
            p[2] = (BYTE)(p[2] * a / 255);
        }
    }
    POINT src = {0, 0};
    SIZE sz = {W, H};
    RECT wr; GetWindowRect(hwnd, &wr);
    POINT dst = {wr.left, wr.top};
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd, screen, &dst, &sz, dc, &src, 0, &bf, ULW_ALPHA);
    SelectObject(dc, ob); DeleteObject(bmp); DeleteDC(dc);
    ReleaseDC(nullptr, screen);
}
static LRESULT CALLBACK SubProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(hwnd, &ps); EndPaint(hwnd, &ps); renderSubtitleLayer(hwnd); return 0; }
    case WM_NCHITTEST: return HTTRANSPARENT;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
static void updateSubtitleOverlay() {
    if (!g_main) return;
    if (!g_subWnd) {
        static bool reg = false;
        if (!reg) {
            WNDCLASSW wc = {};
            wc.lpfnWndProc = SubProc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = L"VideoPlayerSubtitle";
            RegisterClassW(&wc);
            reg = true;
        }
        g_subWnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
            L"VideoPlayerSubtitle", L"", WS_POPUP, 0, 0, 10, 10, g_main, nullptr, GetModuleHandleW(nullptr), nullptr);
        }
    std::wstring text = subtitleDisplayText();
    bool visibleMain = IsWindowVisible(g_main) && !IsIconic(g_main);
    if (text.empty() || !visibleMain) {
        if (IsWindowVisible(g_subWnd)) ShowWindow(g_subWnd, SW_HIDE);
        g_subShown = text;
        return;
    }
    RECT wr; GetWindowRect(g_main, &wr);
    int W = wr.right - wr.left, H = wr.bottom - wr.top;
    int lines = 1 + (int)std::count(text.begin(), text.end(), L'\n');
    int lineH = std::max(S(26), H / 13);
    int h = lineH * lines + S(8);
    int marginBottom = (g_barVisible && !g_fullscreen) ? BAR_H + S(BAR_MARGIN) + S(14) : std::max(S(18), H / 18);
    if (g_fullscreen) marginBottom = std::max(S(30), H / 14);
    int x = wr.left + S(20), y = wr.bottom - marginBottom - h;
    bool changed = text != g_subShown;
    g_subShown = text;
    if (g_subWnd && IsWindowVisible(g_subWnd)) ShowWindow(g_subWnd, SW_HIDE);
    (void)x; (void)y; (void)h;
    if (changed) InvalidateRect(g_main, nullptr, FALSE);
}

#include "update.inc"


static const UINT IDM_CTX_LIST = 0x1F20;
static const UINT IDM_CTX_GUIDE = 0x1F21;
static const UINT IDM_CTX_UPDATE = 0x1F22;
static const UINT IDM_CTX_VERSION = 0x1F23;
static const UINT IDM_CTX_ADJUST = 0x1F24;
static const UINT IDM_CTX_SUB_TOGGLE = 0x1F25;
static const UINT IDM_CTX_SPEED_BASE = 0x1F40;   // + speed index
static const UINT IDM_CTX_QUAD_BASE = 0x1F60;    // + 0..3
static const UINT IDM_CTX_SUB_BASE = 0x1F70;     // + track index
static void showSpeedMenu(HWND hwnd);
static void openFeatureGuide() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir = exe;
    size_t s = dir.find_last_of(L"\\/");
    if (s != std::wstring::npos) dir = dir.substr(0, s);
    std::wstring guide = dir + L"\\기능안내.png";
    if (GetFileAttributesW(guide.c_str()) != INVALID_FILE_ATTRIBUTES) {
        ShellExecuteW(nullptr, L"open", guide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else {
        MessageBoxW(g_main,
            L"간단재생기 기능 안내\n\n"
            L"Space  재생 / 일시정지\n"
            L"← / →  5초 이동 (Ctrl: 30초)\n"
            L"↑ / ↓  볼륨\n"
            L"PgUp / PgDn  이전 / 다음 파일\n"
            L"1 / 2 / 3 / 4  화면 4분할 위치\n"
            L"Enter  전체화면 전환 / 이전 상태로 복귀\n"
            L"Esc  바탕화면 보기\n"
            L"C / X / Z  속도 빠르게 / 느리게 / 1배\n"
            L"P  화면 캡처\n"
            L"오른쪽 클릭  메뉴 (파일 목록, 업데이트 확인)",
            L"기능 안내", MB_OK | MB_ICONINFORMATION);
    }
}
static void showContextMenu(HWND hwnd) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_CTX_LIST, g_listVisible ? L"파일 목록 닫기" : L"파일 목록");

    HMENU sp = CreatePopupMenu();
    for (int i = 0; i < kSpeedCount; i++) {
        UINT flags = MF_STRING | (std::fabs(kSpeeds[i] - g_speed) < 0.001 ? MF_CHECKED : 0);
        AppendMenuW(sp, flags, IDM_CTX_SPEED_BASE + i, speedText(kSpeeds[i]).c_str());
    }
    AppendMenuW(m, MF_POPUP, (UINT_PTR)sp, L"재생 속도 (C / X / Z)");
    AppendMenuW(m, MF_STRING | (g_panelVisible ? MF_CHECKED : 0), IDM_CTX_ADJUST, L"명암 조절");
    HMENU qd = CreatePopupMenu();
    const wchar_t* qn[4] = {L"1  왼쪽 위", L"2  오른쪽 위", L"3  왼쪽 아래", L"4  오른쪽 아래"};
    const int qmap[4] = {0, 2, 1, 3};
    for (int i = 0; i < 4; i++) {
        UINT flags = MF_STRING | ((g_cornerMode && g_corner == qmap[i]) ? MF_CHECKED : 0);
        AppendMenuW(qd, flags, IDM_CTX_QUAD_BASE + i, qn[i]);
    }
    AppendMenuW(m, MF_POPUP, (UINT_PTR)qd, L"화면 4분할 (1 / 2 / 3 / 4)");

    auto tracks = subtitleTracks();
    HMENU sb = CreatePopupMenu();
    bool vis = subtitlesVisible();
    AppendMenuW(sb, MF_STRING | (vis ? MF_CHECKED : 0), IDM_CTX_SUB_TOGGLE, L"자막 표시 (Ctrl+S)");
    if (tracks.empty()) {
        AppendMenuW(sb, MF_STRING | MF_GRAYED, 0, L"자막 없음");
    } else {
        AppendMenuW(sb, MF_SEPARATOR, 0, nullptr);
        for (int i = 0; i < (int)tracks.size() && i < 32; i++) {
            UINT flags = MF_STRING | ((vis && tracks[i].selected) ? MF_CHECKED : 0);
            AppendMenuW(sb, flags, IDM_CTX_SUB_BASE + i, tracks[i].label.c_str());
        }
    }
    AppendMenuW(m, MF_POPUP, (UINT_PTR)sb, L"자막 (S)");

    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_CTX_GUIDE, L"기능 안내");
    AppendMenuW(m, MF_STRING, IDM_CTX_UPDATE, g_updateAvailable ? L"업데이트 확인  ● 새 버전 있음" : L"업데이트 확인");
    AppendMenuW(m, MF_STRING, IDM_CTX_VERSION, L"버전 정보 (v0.2.4)");
    POINT pt; GetCursorPos(&pt);
    g_menuOpen = true;
    showBar();
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    g_menuOpen = false;
    DestroyMenu(m);
    repaintVideo();
    SetTimer(g_main, 4, 80, nullptr);
    if (cmd == (int)IDM_CTX_LIST) toggleList();
    else if (cmd == (int)IDM_CTX_GUIDE) openFeatureGuide();
    else if (cmd == (int)IDM_CTX_UPDATE) startUpdateCheck(true);
    else if (cmd == (int)IDM_CTX_VERSION) {
        MessageBoxW(g_main, L"간단재생기 v0.2.4\n상명고 장인균 제작", L"버전 정보", MB_OK | MB_ICONINFORMATION);
    }
    else if (cmd == (int)IDM_CTX_ADJUST) togglePanel();
    else if (cmd == (int)IDM_CTX_SUB_TOGGLE) toggleSubtitles();
    else if (cmd >= (int)IDM_CTX_SPEED_BASE && cmd < (int)IDM_CTX_SPEED_BASE + kSpeedCount) setSpeed(kSpeeds[cmd - IDM_CTX_SPEED_BASE]);
    else if (cmd >= (int)IDM_CTX_QUAD_BASE && cmd < (int)IDM_CTX_QUAD_BASE + 4) {
        const int qmap[4] = {0, 2, 1, 3};
        placeInQuadrant(qmap[cmd - IDM_CTX_QUAD_BASE]);
    }
    else if (cmd >= (int)IDM_CTX_SUB_BASE && cmd < (int)IDM_CTX_SUB_BASE + (int)tracks.size()) selectSubtitle(tracks[cmd - IDM_CTX_SUB_BASE].id);
    SetFocus(g_main);
}

static HANDLE g_instanceMutex = nullptr;
static const ULONG_PTR kCopyFiles = 0x56303234;

static void openLaunchFiles(const std::vector<std::wstring>& files) {
    std::wstring media;
    std::vector<std::wstring> subs;
    for (auto& f : files) {
        if (f.empty()) continue;
        if (isSubtitleFile(f)) subs.push_back(f);
        else if (media.empty()) media = f;
    }
    if (!media.empty()) openFile(media);
    for (auto& sub : subs) loadDroppedSubtitle(sub);
}

static void focusExistingPlayer(HWND hwnd) {
    if (!hwnd) return;
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    AllowSetForegroundWindow(pid);
    SetForegroundWindow(hwnd);
    BringWindowToTop(hwnd);
}

static BOOL CALLBACK findPlayerProc(HWND hwnd, LPARAM lp) {
    wchar_t cls[128] = {};
    GetClassNameW(hwnd, cls, 128);
    wchar_t dbg[300];
    wsprintfW(dbg, L"enum hwnd=%p cls=%s\r\n", hwnd, cls);
    HANDLE hf = CreateFileW(L"C:\\qa\\si.log", FILE_APPEND_DATA, FILE_SHARE_READ|FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) { DWORD wr=0; WriteFile(hf, dbg, lstrlenW(dbg)*2, &wr, nullptr); CloseHandle(hf); }
    if (wcscmp(cls, L"VideoPlayerMain") == 0) {
        *(HWND*)lp = hwnd;
        return FALSE;
    }
    return TRUE;
}
static HWND findExistingPlayer() {
    HWND found = FindWindowW(L"VideoPlayerMain", nullptr);
    if (!found) EnumWindows(findPlayerProc, (LPARAM)&found);
    return found;
}


static std::wstring handoffPath() {
    wchar_t dir[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, dir);
    return std::wstring(dir) + L"VideoPlayerHandoff.txt";
}
static bool writeHandoffFile(const std::vector<std::wstring>& files) {
    std::wstring payload;
    for (size_t i = 0; i < files.size(); i++) {
        if (i) payload.push_back(L'\n');
        payload += files[i];
    }
    HANDLE hf = CreateFileW(handoffPath().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    if (!payload.empty()) WriteFile(hf, payload.data(), (DWORD)(payload.size() * sizeof(wchar_t)), &wr, nullptr);
    CloseHandle(hf);
    return true;
}
static void pollHandoffFile(HWND hwnd) {
    std::wstring path = handoffPath();
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return;
    DWORD size = GetFileSize(hf, nullptr);
    std::wstring payload;
    if (size && size != INVALID_FILE_SIZE) {
        payload.resize(size / sizeof(wchar_t));
        DWORD rd = 0;
        ReadFile(hf, payload.data(), size, &rd, nullptr);
    }
    CloseHandle(hf);
    DeleteFileW(path.c_str());
    std::vector<std::wstring> files;
    std::wstring cur;
    for (wchar_t ch : payload) {
        if (ch == L'\n') { if (!cur.empty()) files.push_back(cur); cur.clear(); }
        else if (ch != L'\0' && ch != L'\r') cur.push_back(ch);
    }
    if (!cur.empty()) files.push_back(cur);
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    if (!files.empty()) openLaunchFiles(files);
    focusExistingPlayer(hwnd);
    SetFocus(hwnd);
}

static bool handOffToExisting(const std::vector<std::wstring>& files) {
    HWND existing = nullptr;
    for (int i = 0; i < 40 && !existing; i++) {
        existing = FindWindowW(L"VideoPlayerMain", nullptr);
        if (!existing) Sleep(50);
    }
    if (!existing) return false;
    std::wstring payload;
    for (size_t i = 0; i < files.size(); i++) {
        if (i) payload.push_back(L'\n');
        payload += files[i];
    }
    COPYDATASTRUCT cds = {};
    cds.dwData = kCopyFiles;
    cds.cbData = (DWORD)((payload.size() + 1) * sizeof(wchar_t));
    cds.lpData = (void*)payload.c_str();
    DWORD_PTR result = 0;
    SendMessageTimeoutW(existing, WM_COPYDATA, 0, (LPARAM)&cds, SMTO_ABORTIFHUNG, 4000, &result);
    focusExistingPlayer(existing);
    return true;
}

static LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_MPV_UPDATE: {
        static DWORD lastPoll = 0;
        DWORD now = GetTickCount();
        if (now - lastPoll >= 200) {
            lastPoll = now;
            pollMpv();
            noteCursorActivity();
            if (shouldKeepBar()) {
                if (!g_barVisible) showBar(true);
            } else if (g_barVisible && g_loaded && !cursorInsidePlayer()) {
                showBar(false);
            }
            stepChromeFade();
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps; BeginPaint(hwnd, &ps);
        if (!(g_loaded && g_audioMode)) renderFrame();
        if (!g_loaded) {
            RECT rc; GetClientRect(hwnd, &rc);
            HDC dc = g_dc;
            HBRUSH bg = CreateSolidBrush(RGB(246, 246, 248));
            FillRect(dc, &rc, bg); DeleteObject(bg);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(60, 60, 66));
            SelectObject(dc, g_fontTitle);
            RECT tr = {0, rc.bottom / 2 - S(50), rc.right, rc.bottom / 2};
            DrawTextW(dc, L"동영상이나 음악 파일을 끌어다 놓으세요", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SetTextColor(dc, RGB(130, 130, 138));
            SelectObject(dc, g_fontBar);
            RECT tr2 = {0, rc.bottom / 2, rc.right, rc.bottom / 2 + S(40)};
            DrawTextW(dc, L"Ctrl+O 로 파일 열기  ·  MP4, MKV, MP3, FLAC, WAV 등", -1, &tr2, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (g_audioMode) {
            // BeginPaint는 갱신 영역으로 클립한다. mpv 스왑은 창 전체를 검게 하므로
            // 음악 화면은 클립을 풀고 전체를 다시 그린다. (OSD가 닫힐 때 일부만 남던 문제)
            SelectClipRgn(g_dc, nullptr);
            drawMusicView(g_dc);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_PLAYLIST_READY:
        applyScanResult((ScanResult*)lp);
        return 0;
    case WM_UPDATE_RESULT:
        onUpdateResult((UpdateInfo*)lp);
        return 0;
    case WM_UPDATE_PROGRESS:
        onUpdateProgress(wp, lp);
        return 0;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == IDM_CHECK_UPDATE) { startUpdateCheck(true); return 0; }
        if ((wp & 0xFFF0) == IDM_CTX_UPDATE) { startUpdateCheck(true); return 0; }
        break;
    case WM_NCCALCSIZE: {
        // 테두리 없는 영상 창: 클라이언트 영역이 창 전체를 차지한다
        if (!wp) break;
        if (IsZoomed(hwnd)) {
            NCCALCSIZE_PARAMS* np = (NCCALCSIZE_PARAMS*)lp;
            HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi = {sizeof(mi)};
            GetMonitorInfoW(mon, &mi);
            np->rgrc[0] = mi.rcWork;
        }
        return 0;
    }
    case WM_NCHITTEST: {
        if (g_fullscreen) return HTCLIENT;
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RECT wr; GetWindowRect(hwnd, &wr);
        int b = S(6);
        if (!IsZoomed(hwnd)) {
            bool left = pt.x < wr.left + b, right = pt.x >= wr.right - b;
            bool top = pt.y < wr.top + b, bottom = pt.y >= wr.bottom - b;
            if (top && left) return HTTOPLEFT;
            if (top && right) return HTTOPRIGHT;
            if (bottom && left) return HTBOTTOMLEFT;
            if (bottom && right) return HTBOTTOMRIGHT;
            if (left) return HTLEFT;
            if (right) return HTRIGHT;
            if (top) return HTTOP;
            if (bottom) return HTBOTTOM;
        }
        return HTCLIENT;
    }
    case WM_ACTIVATE:
        if (g_title) InvalidateRect(g_title, nullptr, FALSE);
        break;
    case WM_DPICHANGED: {
        g_dpi = HIWORD(wp);
        RECT* pr = (RECT*)lp;
        SetWindowPos(hwnd, nullptr, pr->left, pr->top, pr->right - pr->left, pr->bottom - pr->top, SWP_NOZORDER | SWP_NOACTIVATE);
        recreateFonts();
        layoutChildren();
        return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(560);
        mm->ptMinTrackSize.y = S(340);
        break;
    }
    case WM_MOVE:
        layoutChildren();
        updateSubtitleOverlay();
        break;
    case WM_SIZE:
        layoutChildren();
        updateSubtitleOverlay();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
        showBar(true);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_loaded && !shouldKeepBar() && !cursorInsidePlayer()) showBar(false);
        return 0;
    case WM_SETCURSOR:
        if (!g_barVisible && LOWORD(lp) == HTCLIENT) { SetCursor(nullptr); return TRUE; }
        break;
    case WM_LBUTTONDOWN:
        SetFocus(hwnd);
        if (g_listVisible) closeList();
        showBar();
        if (!g_fullscreen) {
            ReleaseCapture();
            POINT sp; GetCursorPos(&sp);
            SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(sp.x, sp.y));
        }
        return 0;
    case WM_RBUTTONDOWN:
        SetFocus(hwnd);
        showContextMenu(hwnd);
        return 0;
    case WM_LBUTTONDBLCLK:
        setFullscreen(!g_fullscreen);
        return 0;
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (GetKeyState(VK_CONTROL) & 0x8000) stepSpeed(delta > 0 ? 1 : -1);
        else setVolume(g_volume + (delta > 0 ? 5 : -5));
        return 0;
    }
    case WM_COPYDATA: {
        COPYDATASTRUCT* cds = (COPYDATASTRUCT*)lp;
        if (!cds || cds->dwData != kCopyFiles) break;
        std::wstring payload;
        if (cds->lpData && cds->cbData >= sizeof(wchar_t)) {
            payload.assign((const wchar_t*)cds->lpData, cds->cbData / sizeof(wchar_t));
            if (!payload.empty() && payload.back() == L'\0') payload.pop_back();
        }
        std::vector<std::wstring> files;
        std::wstring cur;
        for (wchar_t ch : payload) {
            if (ch == L'\n') { if (!cur.empty()) files.push_back(cur); cur.clear(); }
            else cur.push_back(ch);
        }
        if (!cur.empty()) files.push_back(cur);
        if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
        openLaunchFiles(files);
        focusExistingPlayer(hwnd);
        SetFocus(hwnd);
        return TRUE;
    }
    case WM_DROPFILES: {
        HDROP drop = (HDROP)wp;
        UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        std::wstring media;
        std::vector<std::wstring> subsDropped;
        for (UINT i = 0; i < n; i++) {
            wchar_t path[MAX_PATH];
            if (!DragQueryFileW(drop, i, path, MAX_PATH)) continue;
            if (isSubtitleFile(path)) subsDropped.push_back(path);
            else if (media.empty()) media = path;
        }
        if (!media.empty()) openFile(media);
        for (auto& s : subsDropped) loadDroppedSubtitle(s);
        DragFinish(drop);
        return 0;
    }
    case WM_TIMER:
        if (wp == 1) {
            pollHandoffFile(hwnd);
            pollMpv();
            noteCursorActivity();
            tickOsd();
            updateSubtitleOverlay();
            stepChromeFade();
            if (shouldKeepBar()) {
                if (!g_barVisible) showBar(true);
            } else if (g_barVisible && g_loaded && !cursorInsidePlayer()) {
                showBar(false);
            }
            syncChromePopups();
        } else if (wp == 2) {
            KillTimer(hwnd, 2);
            startUpdateCheck(false);
        } else if (wp == 3) {
            stepChromeFade();
        } else if (wp == 4) {
            KillTimer(hwnd, 4);
            repaintVideo();
        } else if (wp == 5) {
            KillTimer(hwnd, 5);
            if (g_audioMode) repaintVideo();
        } else if (wp == 99) {
            KillTimer(hwnd, 99);
            SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        }
        return 0;
    case WM_KEYDOWN: {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (wp != VK_ESCAPE) { g_lastMouse = GetTickCount(); showBar(); }
        switch (wp) {
        case VK_SPACE:
            if (lp & (1 << 30)) break; // 키 반복은 무시 (연속 토글 방지)
            togglePause();
            showBar();
            break;
        case VK_LEFT: seekBy(ctrl ? -30 : -5); break;
        case VK_RIGHT: seekBy(ctrl ? 30 : 5); break;
        case VK_UP: setVolume(g_volume + 5); break;
        case VK_DOWN: setVolume(g_volume - 5); break;
        case 'M': g_muted = !g_muted; mpvSetFlag("mute", g_muted ? 1 : 0); showOsd(g_muted ? L"음소거" : L"소리 켜짐"); showBar(); break;
        case 'F': setFullscreen(!g_fullscreen); break;
        case 'C': stepSpeed(1); break;
        case 'X': stepSpeed(-1); break;
        case 'Z': setSpeed(1.0); break;
        case 'P': captureFrame(); break;
        case 'S': if (ctrl) toggleSubtitles(); else cycleSubtitles(); break;
        case 'O': if (ctrl) openDialog(); break;
        case 'L': toggleList(); break;
        case VK_BACK: if (g_listVisible) goParentList(); break;
        case VK_OEM_4: stepSpeed(-1); break; // [
        case VK_OEM_6: stepSpeed(1); break;  // ]
        case VK_NEXT: playNext(1); break;
        case VK_PRIOR: playNext(-1); break;
        case '1': case VK_NUMPAD1: placeInQuadrant(0); break;
        case '2': case VK_NUMPAD2: placeInQuadrant(2); break;
        case '3': case VK_NUMPAD3: placeInQuadrant(1); break;
        case '4': case VK_NUMPAD4: placeInQuadrant(3); break;
        case VK_RETURN:
            if (lp & (1 << 30)) break;
            setFullscreen(!g_fullscreen);
            break;
        case VK_ESCAPE: {
            // 바로 바탕화면: 전체화면이면 이전 창 상태로 돌린 뒤 최소화
            if (g_listVisible) closeList();
            if (g_panelVisible) togglePanel();
            if (g_fullscreen) setFullscreen(false);
            g_lastEsc = 0;
            ShowWindow(hwnd, SW_MINIMIZE);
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

static const wchar_t* uiFontFace() {
    // Segoe UI Variable (Windows 11) -> Segoe UI -> Malgun Gothic
    const wchar_t* faces[] = {L"Segoe UI Variable Text", L"Segoe UI", L"Malgun Gothic"};
    for (auto f : faces) {
        LOGFONTW lf = {};
        lf.lfCharSet = DEFAULT_CHARSET;
        wcsncpy(lf.lfFaceName, f, LF_FACESIZE - 1);
        bool found = false;
        HDC dc = GetDC(nullptr);
        struct Ctx { const wchar_t* want; bool* found; } ctx = {f, &found};
        EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM lp) -> int {
            auto* c = (Ctx*)lp; *c->found = true; return 0;
        }, (LPARAM)&ctx, 0);
        ReleaseDC(nullptr, dc);
        if (found) return f;
    }
    return L"Malgun Gothic";
}
static void recreateFonts() {
    HFONT* all[] = {&g_font, &g_fontSmall, &g_fontBig, &g_fontBar, &g_fontBarSmall, &g_fontTitle};
    for (auto f : all) if (*f) { DeleteObject(*f); *f = nullptr; }
    const wchar_t* face = uiFontFace();
    auto mk = [&](int px, int weight) {
        return CreateFontW(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face);
    };
    g_font = mk(15, FW_NORMAL);
    g_fontSmall = mk(14, FW_NORMAL);
    g_fontBig = mk(22, FW_SEMIBOLD);
    g_fontBar = mk(15, FW_SEMIBOLD);
    g_fontBarSmall = mk(13, FW_SEMIBOLD);
    g_fontTitle = mk(24, FW_SEMIBOLD);
    BAR_H = S(92);
    PANEL_W = S(300);
    PANEL_H = S(218);
    TITLE_H = S(40);
}
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR cmdLine, int showCmd) {
    g_instanceMutex = CreateMutexW(nullptr, FALSE, L"Local\VideoPlayerSingleInstance");
    DWORD mutexErr = GetLastError();
    bool already = (g_instanceMutex && mutexErr == ERROR_ALREADY_EXISTS);

    if (already) {
        int argc0 = 0;
        LPWSTR* argv0 = CommandLineToArgvW(GetCommandLineW(), &argc0);
        std::vector<std::wstring> files;
        if (argv0) {
            for (int i = 1; i < argc0; i++) if (argv0[i][0]) files.push_back(argv0[i]);
            LocalFree(argv0);
        }
        if (handOffToExisting(files) || writeHandoffFile(files)) {
            CloseHandle(g_instanceMutex);
            return 0;
        }
        // 기존 창이 아직 없으면 잠시 기다린 뒤에도 없으면 직접 연다.
    }
    {
        typedef BOOL (WINAPI *SetCtxFn)(DPI_AWARENESS_CONTEXT);
        auto setCtx = (SetCtxFn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext");
        if (!setCtx || !setCtx(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) SetProcessDPIAware();
    }
    {
        typedef UINT (WINAPI *GetDpiFn)();
        auto getDpi = (GetDpiFn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForSystem");
        if (getDpi) g_dpi = (int)getDpi();
    }
    Gdiplus::GdiplusStartupInput gdipIn;
    Gdiplus::GdiplusStartup(&g_gdiplusToken, &gdipIn, nullptr);
    if (!loadMpv()) {
        MessageBoxW(nullptr, L"libmpv-2.dll을 찾을 수 없습니다.\n프로그램 폴더에 DLL이 있는지 확인하세요.",
                    L"Video Player", MB_OK | MB_ICONERROR);
        return 1;
    }
    recreateFonts();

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
    WNDCLASSW tc = {};
    tc.style = CS_DBLCLKS;
    tc.lpfnWndProc = TitleProc;
    tc.hInstance = inst;
    tc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    tc.lpszClassName = L"VideoPlayerTitle";
    RegisterClassW(&tc);
    WNDCLASSW oc = {};
    oc.lpfnWndProc = OsdProc;
    oc.hInstance = inst;
    oc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    oc.lpszClassName = L"VideoPlayerOsd";
    RegisterClassW(&oc);

    g_main = CreateWindowExW(WS_EX_ACCEPTFILES, L"VideoPlayerMain", L"Video Player",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 960, 600,
        nullptr, nullptr, inst, nullptr);
    if (!g_main) return 1;
    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_main, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));

    // 레이어드 자식 창은 실제 Windows의 OpenGL/DWM 조합에서 그려지지 않을 수 있다.
    // 둥근 모서리는 SetWindowRgn으로 처리하므로 일반 자식 창으로 만든다.
    g_bar = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"VideoPlayerBar", L"", WS_POPUP,
        0, 0, 960, BAR_H, g_main, nullptr, inst, nullptr);
    g_panel = CreateWindowExW(0, L"VideoPlayerPanel", L"", WS_CHILD | WS_CLIPSIBLINGS,
        0, 0, PANEL_W, PANEL_H, g_main, nullptr, inst, nullptr);
    g_list = CreateWindowExW(0, L"VideoPlayerList", L"", WS_CHILD | WS_CLIPSIBLINGS,
        0, 0, 340, 400, g_main, nullptr, inst, nullptr);
    g_title = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"VideoPlayerTitle", L"", WS_POPUP,
        0, 0, 960, TITLE_H, g_main, nullptr, inst, nullptr);
    g_osd = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE, L"VideoPlayerOsd", L"", WS_CHILD | WS_CLIPSIBLINGS,
        0, 0, 200, 52, g_main, nullptr, inst, nullptr);
    { INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_WIN95_CLASSES}; InitCommonControlsEx(&icc); refreshUpdateTooltips(); }
    SetLayeredWindowAttributes(g_osd, 0, 235, LWA_ALPHA);
    {
        DWORD pref = 2; // DWMWCP_ROUND
        DwmSetWindowAttribute(g_main, 33, &pref, sizeof(pref));
        MARGINS m = {0, 0, 1, 0};
        DwmExtendFrameIntoClientArea(g_main, &m);
        SetWindowPos(g_main, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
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
    p_mpv_set_option_string(g_mpv, "keep-open", "yes"); // EOF에서 파일을 내리지 않아 마지막 화면을 유지하고, 뒤로 탐색하면 다시 보인다
    p_mpv_set_option_string(g_mpv, "volume", "80");
    p_mpv_set_option_string(g_mpv, "audio-pitch-correction", "yes");
    p_mpv_set_option_string(g_mpv, "screenshot-format", "png");
    p_mpv_set_option_string(g_mpv, "audio-display", "no");
    // 자막: 같은 이름 외부 자막 자동 로드, 한글(CP949/EUC-KR) 자동 판별, 맑은 고딕 + 외곽선
    p_mpv_set_option_string(g_mpv, "sub-auto", "fuzzy");
    p_mpv_set_option_string(g_mpv, "sub-codepage", "auto");
    p_mpv_set_option_string(g_mpv, "sub-font", "Malgun Gothic");
    p_mpv_set_option_string(g_mpv, "sub-bold", "yes");
    p_mpv_set_option_string(g_mpv, "sub-border-style", "outline-and-shadow");
    p_mpv_set_option_string(g_mpv, "sub-border-size", "2.4");
    p_mpv_set_option_string(g_mpv, "sub-shadow-offset", "0");
    p_mpv_set_option_string(g_mpv, "sub-color", "#FFFFFFFF");
    p_mpv_set_option_string(g_mpv, "sub-border-color", "#E0000000");
    p_mpv_set_option_string(g_mpv, "sub-visibility", "no");
    p_mpv_set_option_string(g_mpv, "sub-ass-override", "force");
    p_mpv_set_option_string(g_mpv, "sub-opacity", "0");
    if (p_mpv_initialize(g_mpv) < 0) {
        MessageBoxW(nullptr, L"mpv 초기화에 실패했습니다.", L"Video Player", MB_OK | MB_ICONERROR);
        return 1;
    }
    mpv_opengl_init_params glParams = {glGetProc, nullptr};
    int advanced = 0; // Wine에서 advanced control=1이면 영상 디코딩이 멈춤. 0에서도 렌더링 정상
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
    // 파일을 넘겨 실행하면 창을 보이기 전에 연다. 그래야 첫 화면부터 반투명 조작 막대가 나온다.
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> launchFiles;
    if (argv) {
        for (int i = 1; i < argc; i++) if (argv[i][0]) launchFiles.push_back(argv[i]);
        LocalFree(argv);
    }
    openLaunchFiles(launchFiles);
    layoutChildren();
    presentLayered(g_bar);
    presentLayered(g_title);
    ShowWindow(g_main, showCmd);
    UpdateWindow(g_main);
    layoutChildren();
    presentLayered(g_bar);
    presentLayered(g_title);
    SetFocus(g_main);
    SetTimer(g_main, 1, 200, nullptr);
    SetTimer(g_main, 2, 2500, nullptr);
    installUpdateMenu();
    g_lastMouse = GetTickCount();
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
