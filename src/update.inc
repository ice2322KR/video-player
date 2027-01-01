
// ---------- 온라인 자동 업데이트 (sm-teacher 매니페스트) ----------
static const wchar_t* APP_VERSION = L"0.2.4";
static const wchar_t* UPDATE_MANIFEST = L"https://sm-teacher.vercel.app/files/VideoPlayer-latest.json";
static const UINT WM_UPDATE_RESULT = WM_APP + 3;
static const UINT WM_UPDATE_PROGRESS = WM_APP + 4;
static const UINT IDM_CHECK_UPDATE = 0x1F10;

struct UpdateInfo {
    std::wstring version;
    std::wstring url;
    std::wstring sha256;
    std::wstring notes;
    long long size = 0;
    bool manual = false;
    bool ok = false;
    bool newer = false;
    std::wstring error;
};
struct UpdateProgress { int percent; std::wstring text; bool done; bool failed; std::wstring path; };

static HWND g_updateWnd = nullptr;
static UpdateInfo g_update;
static int g_updatePercent = 0;
static std::wstring g_updateStatus;
static bool g_updateBusy = false;
static int g_updateHot = 0; // 1 now, 2 later
static RECT g_updNow{}, g_updLater{};

static std::wstring updateManifestUrl() {
    wchar_t buf[1024];
    DWORD n = GetEnvironmentVariableW(L"VIDEOPLAYER_UPDATE_URL", buf, 1024);
    if (n > 0 && n < 1024) return buf;
    return UPDATE_MANIFEST;
}

static bool urlAllowed(const std::wstring& url) {
    if (url.rfind(L"https://", 0) == 0) return true;
    // 테스트용: 로컬 매니페스트만 HTTP 허용
    if (url.rfind(L"http://127.0.0.1", 0) == 0 || url.rfind(L"http://localhost", 0) == 0) return true;
    return false;
}

static int cmpVersion(const std::wstring& a, const std::wstring& b) {
    auto part = [](const std::wstring& s, size_t& i) {
        int v = 0;
        while (i < s.size() && (s[i] < L'0' || s[i] > L'9')) i++;
        while (i < s.size() && s[i] >= L'0' && s[i] <= L'9') { v = v * 10 + (s[i] - L'0'); i++; }
        if (i < s.size() && s[i] == L'.') i++;
        return v;
    };
    size_t ia = 0, ib = 0;
    for (int k = 0; k < 4; k++) {
        int va = part(a, ia), vb = part(b, ib);
        if (va != vb) return va < vb ? -1 : 1;
    }
    return 0;
}

static std::string jsonString(const std::string& json, const char* key) {
    std::string pat = std::string("\"") + key + "\"";
    size_t p = json.find(pat);
    if (p == std::string::npos) return {};
    p = json.find(':', p + pat.size());
    if (p == std::string::npos) return {};
    p++;
    while (p < json.size() && (json[p] == ' ' || json[p] == '\n' || json[p] == '\r' || json[p] == '\t')) p++;
    if (p >= json.size() || json[p] != '"') return {};
    p++;
    std::string out;
    while (p < json.size() && json[p] != '"') {
        if (json[p] == '\\' && p + 1 < json.size()) {
            char c = json[++p];
            if (c == 'n') out.push_back('\n');
            else if (c == 't') out.push_back('\t');
            else out.push_back(c);
        } else out.push_back(json[p]);
        p++;
    }
    return out;
}
static long long jsonNumber(const std::string& json, const char* key) {
    std::string pat = std::string("\"") + key + "\"";
    size_t p = json.find(pat);
    if (p == std::string::npos) return 0;
    p = json.find(':', p + pat.size());
    if (p == std::string::npos) return 0;
    p++;
    while (p < json.size() && (json[p] == ' ' || json[p] == '"')) p++;
    return _strtoi64(json.c_str() + p, nullptr, 10);
}

static bool httpGet(const std::wstring& url, std::vector<uint8_t>& out, HWND progressWnd, long long expectSize) {
    if (!urlAllowed(url)) return false;
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{}, path[2048]{};
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return false;
    HINTERNET ses = WinHttpOpen(L"VideoPlayer/0.2.4", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return false;
    WinHttpSetTimeouts(ses, 8000, 8000, 15000, 30000);
    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags) : nullptr;
    bool ok = false;
    if (req && WinHttpSendRequest(req, L"Cache-Control: no-cache\r\n", (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
        DWORD status = 0, slen = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
            long long total = expectSize;
            wchar_t cl[64]{}; DWORD clen = sizeof(cl);
            if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, cl, &clen, WINHTTP_NO_HEADER_INDEX))
                total = _wtoi64(cl);
            if (total <= 0) total = expectSize;
            ok = true;
            // 작은 단위로 읽어야 받는 동안 진행 막대가 조금씩 찬다.
            // QueryDataAvailable이 남은 전체를 한 번에 돌려주면 막대가 끝날 때까지 비어 보일 수 있다.
            const DWORD chunk = 32 * 1024;
            for (;;) {
                size_t old = out.size();
                out.resize(old + chunk);
                DWORD got = 0;
                if (!WinHttpReadData(req, out.data() + old, chunk, &got)) { ok = false; break; }
                out.resize(old + got);
                if (!got) break;
                if (progressWnd && total > 0) {
                    int pct = (int)std::min<long long>(100, (long long)out.size() * 100 / total);
                    HWND target = g_main ? g_main : progressWnd;
                    PostMessageW(target, WM_UPDATE_PROGRESS, (WPARAM)pct, 0);
                }
                if (out.size() > 200ull * 1024 * 1024) { ok = false; break; }
            }
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok;
}

static std::string sha256Hex(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::string hex;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
        uint8_t buf[64 * 1024];
        DWORD got = 0;
        bool ok = true;
        while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got) {
            if (BCryptHashData(hash, buf, got, 0) != 0) { ok = false; break; }
        }
        uint8_t digest[32];
        if (ok && BCryptFinishHash(hash, digest, 32, 0) == 0) {
            static const char* d = "0123456789abcdef";
            for (uint8_t b : digest) { hex.push_back(d[b >> 4]); hex.push_back(d[b & 15]); }
        }
    }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(h);
    return hex;
}

static bool checkedRecently() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\VideoPlayer", 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    ULONGLONG last = 0; DWORD sz = sizeof(last), type = 0;
    LONG r = RegQueryValueExW(k, L"LastUpdateCheck", nullptr, &type, (BYTE*)&last, &sz);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS) return false;
    FILETIME ft; GetSystemTimeAsFileTime(&ft);
    ULONGLONG now = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    const ULONGLONG day = 24ULL * 60 * 60 * 10000000ULL;
    return now >= last && now - last < day;
}
static void markChecked() {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\VideoPlayer", 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    FILETIME ft; GetSystemTimeAsFileTime(&ft);
    ULONGLONG now = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    RegSetValueExW(k, L"LastUpdateCheck", 0, REG_QWORD, (BYTE*)&now, sizeof(now));
    RegCloseKey(k);
}

static void startUpdateCheck(bool manual) {
    if (g_updateBusy) return;
    if (!manual && checkedRecently()) return;
    g_updateBusy = true;
    std::wstring url = updateManifestUrl();
    std::thread([manual, url]() {
        auto* info = new UpdateInfo();
        info->manual = manual;
        std::vector<uint8_t> body;
        if (!httpGet(url, body, nullptr, 0) || body.empty()) {
            info->ok = false;
            info->error = L"인터넷 연결을 확인해 주세요";
        } else {
            std::string json(body.begin(), body.end());
            info->version = fromUtf8(jsonString(json, "version").c_str());
            info->url = fromUtf8(jsonString(json, "url").c_str());
            info->sha256 = fromUtf8(jsonString(json, "sha256").c_str());
            info->notes = fromUtf8(jsonString(json, "notes").c_str());
            info->size = jsonNumber(json, "size");
            info->ok = !info->version.empty() && !info->url.empty() && info->sha256.size() == 64;
            if (!info->ok) info->error = L"업데이트 정보를 읽을 수 없어요";
            else info->newer = cmpVersion(info->version, APP_VERSION) > 0;
        }
        if (info->ok) markChecked();
        if (!g_main || !PostMessageW(g_main, WM_UPDATE_RESULT, 0, (LPARAM)info)) delete info;
    }).detach();
}

static void layoutUpdateButtons(HWND hwnd) {
    RECT rc; GetClientRect(hwnd, &rc);
    int y = rc.bottom - S(52);
    g_updLater = {S(18), y, S(150), y + S(34)};
    g_updNow = {rc.right - S(168), y, rc.right - S(18), y + S(34)};
}
static BYTE* g_updBack = nullptr;
static int g_updBackW = 0, g_updBackH = 0;
static void captureUpdateBackdrop(int x, int y, int w, int h) {
    if (g_updBack) { delete[] g_updBack; g_updBack = nullptr; }
    g_updBackW = w; g_updBackH = h;
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bmp);
    BitBlt(mem, 0, 0, w, h, screen, x, y, SRCCOPY);
    if (bits) {
        g_updBack = new BYTE[(size_t)w * h * 4];
        memcpy(g_updBack, bits, (size_t)w * h * 4);
    }
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
}

static void paintUpdate(HWND hwnd) {
    PAINTSTRUCT ps; HDC dc0 = BeginPaint(hwnd, &ps);
    RECT rc; GetClientRect(hwnd, &rc);
    HDC dc = CreateCompatibleDC(dc0);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = rc.right;
    bi.bmiHeader.biHeight = -rc.bottom;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc0, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(dc, bmp);
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.Clear(gpColor(RGB(255, 255, 255)));
        std::wstring title = g_updateStatus.empty()
            ? (L"새 버전 v" + g_update.version + L" 있음")
            : g_updateStatus;
        RECT tr = {S(18), S(16), rc.right - S(18), S(48)};
        gpText(g, title, tr, g_fontBar, RGB(28, 28, 32));
        std::wstring sub = g_update.notes.empty() ? L"지금 업데이트하거나 나중에 할 수 있어요." : g_update.notes;
        if (!g_updateStatus.empty()) sub = L"";
        RECT sr = {S(18), S(50), rc.right - S(18), S(92)};
        gpText(g, sub, sr, g_fontSmall, RGB(110, 110, 118));
        if (g_updatePercent > 0 || g_updateStatus.find(L"받는") != std::wstring::npos) {
            RECT bar = {S(18), S(100), rc.right - S(18), S(110)};
            Gdiplus::SolidBrush bg(gpColor(RGB(224, 224, 230)));
            Gdiplus::GraphicsPath pb; 
            // simple rects
            g.FillRectangle(&bg, (INT)bar.left, (INT)bar.top, (INT)(bar.right - bar.left), (INT)(bar.bottom - bar.top));
            int w = (bar.right - bar.left) * g_updatePercent / 100;
            Gdiplus::SolidBrush fg(gpColor(RGB(0, 122, 255)));
            g.FillRectangle(&fg, (INT)bar.left, (INT)bar.top, w, (INT)(bar.bottom - bar.top));
            wchar_t pctText[16];
            wsprintfW(pctText, L"%d%%", g_updatePercent);
            RECT prc = {S(18), S(112), rc.right - S(18), S(132)};
            gpText(g, pctText, prc, g_fontSmall, RGB(90, 90, 98));
        }
    }
    layoutUpdateButtons(hwnd);
    auto button = [&](RECT r, const wchar_t* label, bool primary, bool hot) {
        HBRUSH br = CreateSolidBrush(primary ? (hot ? RGB(0, 100, 220) : RGB(0, 122, 255)) : (hot ? RGB(226, 226, 232) : RGB(236, 236, 240)));
        HPEN pen = CreatePen(PS_SOLID, 1, primary ? RGB(0, 122, 255) : RGB(220, 220, 226));
        HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
        RoundRect(dc, r.left, r.top, r.right, r.bottom, S(18), S(18));
        SelectObject(dc, ob); SelectObject(dc, op);
        DeleteObject(br); DeleteObject(pen);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, primary ? RGB(255, 255, 255) : RGB(40, 40, 46));
        SelectObject(dc, g_fontBar);
        DrawTextW(dc, label, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    };
    bool terminal = g_updateStatus.find(L"실패") != std::wstring::npos || g_updateStatus.find(L"최신") != std::wstring::npos || g_updateStatus.find(L"없어요") != std::wstring::npos || g_updateStatus.find(L"인터넷") != std::wstring::npos;
    if (terminal) {
        button(g_updNow, L"닫기", true, g_updateHot == 1);
    } else if (!g_updateBusy) {
        button(g_updLater, L"나중에", false, g_updateHot == 2);
        button(g_updNow, L"지금 업데이트", true, g_updateHot == 1);
    }
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::Pen border(gpColor(RGB(210, 210, 216)), 1.0f);
        float rad = (float)S(18);
        float w = (float)rc.right - 1.0f, h = (float)rc.bottom - 1.0f;
        Gdiplus::GraphicsPath path;
        path.AddArc(0.5f, 0.5f, rad * 2, rad * 2, 180, 90);
        path.AddArc(w - rad * 2, 0.5f, rad * 2, rad * 2, 270, 90);
        path.AddArc(w - rad * 2, h - rad * 2, rad * 2, rad * 2, 0, 90);
        path.AddArc(0.5f, h - rad * 2, rad * 2, rad * 2, 90, 90);
        path.CloseFigure();
        g.DrawPath(&border, &path);
    }
    // 둥근 모서리 바깥에는 뒤에 있던 화면을 그대로 채워 검은 모서리가 보이지 않게 한다.
    if (bits) {
        int W = rc.right, H = rc.bottom;
        float rad = (float)S(18);
        BYTE* px = (BYTE*)bits;
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++, px += 4) {
                float cx = x + 0.5f, cy = y + 0.5f;
                float dx = 0, dy = 0;
                if (cx < rad) dx = rad - cx; else if (cx > W - rad) dx = cx - (W - rad);
                if (cy < rad) dy = rad - cy; else if (cy > H - rad) dy = cy - (H - rad);
                float d = sqrtf(dx * dx + dy * dy);
                float a = 1.0f;
                if (dx > 0 && dy > 0) a = std::max(0.0f, std::min(1.0f, rad - d + 0.5f));
                BYTE br = 255, bgc = 255, bb = 255;
                if (g_updBack && g_updBackW == W && g_updBackH == H) {
                    BYTE* bp = g_updBack + ((size_t)y * W + x) * 4;
                    bb = bp[0]; bgc = bp[1]; br = bp[2];
                }
                px[0] = (BYTE)(px[0] * a + bb * (1.0f - a));
                px[1] = (BYTE)(px[1] * a + bgc * (1.0f - a));
                px[2] = (BYTE)(px[2] * a + br * (1.0f - a));
                px[3] = 255;
            }
        }
    }
    BitBlt(dc0, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(bmp); DeleteDC(dc);
    EndPaint(hwnd, &ps);
}

static void closeUpdatePrompt() {
    if (g_updateWnd) { DestroyWindow(g_updateWnd); g_updateWnd = nullptr; }
    g_menuOpen = false;
    if (g_main) {
        RedrawWindow(g_main, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    }
}

static void launchInstallerAndExit(const std::wstring& setup) {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    std::wstring script = std::wstring(temp) + L"VideoPlayer-apply-update.cmd";
    std::wstring media;
    if (g_index >= 0 && g_index < (int)g_playlist.size()) media = g_playlist[g_index];
    // 플레이어가 끝난 뒤 설치하고 다시 실행
    std::wstring cmd = L"@echo off\r\n";
    cmd += L":wait\r\n";
    cmd += L"tasklist /FI \"PID eq " + std::to_wstring(GetCurrentProcessId()) + L"\" | find \"" + std::to_wstring(GetCurrentProcessId()) + L"\" >nul\r\n";
    cmd += L"if not errorlevel 1 (ping -n 2 127.0.0.1 >nul & goto wait)\r\n";
    cmd += L"start /wait \"\" \"" + setup + L"\" /S\r\n";
    cmd += L"if exist \"%ProgramFiles%\\VideoPlayer\\VideoPlayer.exe\" (start \"\" \"%ProgramFiles%\\VideoPlayer\\VideoPlayer.exe\"";
    if (!media.empty()) cmd += L" \"" + media + L"\"";
    cmd += L") else (start \"\" \"" + std::wstring(exe) + L"\"";
    if (!media.empty()) cmd += L" \"" + media + L"\"";
    cmd += L")\r\n";
    HANDLE f = CreateFileW(script.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    std::string bytes = toUtf8(cmd);
    // cmd.exe는 ANSI. UTF-8 BOM 없이 시스템 코드페이지로 저장
    int n = WideCharToMultiByte(CP_ACP, 0, cmd.c_str(), (int)cmd.size(), nullptr, 0, nullptr, nullptr);
    std::string acp(n, 0);
    WideCharToMultiByte(CP_ACP, 0, cmd.c_str(), (int)cmd.size(), acp.data(), n, nullptr, nullptr);
    DWORD wr = 0;
    WriteFile(f, acp.data(), (DWORD)acp.size(), &wr, nullptr);
    CloseHandle(f);
    (void)bytes;
    ShellExecuteW(nullptr, L"open", L"cmd.exe", (L"/c \"" + script + L"\"").c_str(), nullptr, SW_HIDE);
    PostMessageW(g_main, WM_CLOSE, 0, 0);
}

static void startUpdateDownload() {
    if (g_update.url.empty()) return;
    g_updateBusy = true;
    g_updatePercent = 0;
    g_updateStatus = L"업데이트를 받는 중…";
    if (g_updateWnd) InvalidateRect(g_updateWnd, nullptr, FALSE);
    std::wstring url = g_update.url;
    std::wstring expect = g_update.sha256;
    long long size = g_update.size;
    HWND wnd = g_updateWnd;
    std::thread([url, expect, size, wnd]() {
        auto* pr = new UpdateProgress{0, L"", false, false, L""};
        std::vector<uint8_t> body;
        if (!httpGet(url, body, wnd, size) || body.empty()) {
            pr->failed = true;
            pr->text = L"다운로드에 실패했어요";
        } else {
            wchar_t temp[MAX_PATH];
            GetTempPathW(MAX_PATH, temp);
            std::wstring path = std::wstring(temp) + L"VideoPlayer-Setup-update.exe";
            HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            bool wrote = false;
            if (f != INVALID_HANDLE_VALUE) {
                DWORD wr = 0;
                wrote = WriteFile(f, body.data(), (DWORD)body.size(), &wr, nullptr) && wr == body.size();
                CloseHandle(f);
            }
            std::string got = wrote ? sha256Hex(path) : "";
            std::string want = toUtf8(expect);
            for (auto& c : want) c = (char)tolower((unsigned char)c);
            if (!wrote) { pr->failed = true; pr->text = L"업데이트 파일을 저장하지 못했어요"; }
            else if (got != want) { pr->failed = true; pr->text = L"파일 확인에 실패했어요"; DeleteFileW(path.c_str()); }
            else if (size > 0 && (long long)body.size() != size) { pr->failed = true; pr->text = L"파일 크기가 맞지 않아요"; DeleteFileW(path.c_str()); }
            else { pr->done = true; pr->path = path; pr->percent = 100; }
        }
        if (!g_main || !PostMessageW(g_main, WM_UPDATE_PROGRESS, 1000, (LPARAM)pr)) delete pr;
    }).detach();
}

static LRESULT CALLBACK UpdateProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paintUpdate(hwnd); return 0;
    case WM_MOUSEMOVE: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int hot = inRect(g_updNow, pt.x, pt.y) ? 1 : inRect(g_updLater, pt.x, pt.y) ? 2 : 0;
        if (hot != g_updateHot) { g_updateHot = hot; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (inRect(g_updNow, pt.x, pt.y)) {
            if (g_updateStatus.find(L"실패") != std::wstring::npos || g_updateStatus.find(L"최신") != std::wstring::npos || g_updateStatus.find(L"없어요") != std::wstring::npos || g_updateStatus.find(L"인터넷") != std::wstring::npos)
                closeUpdatePrompt();
            else if (g_updateStatus.empty()) startUpdateDownload();
        } else if (inRect(g_updLater, pt.x, pt.y) && g_updateStatus.empty()) {
            closeUpdatePrompt();
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) closeUpdatePrompt();
        return 0;
    case WM_CLOSE: closeUpdatePrompt(); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void showUpdatePrompt(const std::wstring& status) {
    g_updateStatus = status;
    g_updatePercent = 0;
    if (!g_updateWnd) {
        static bool reg = false;
        if (!reg) {
            WNDCLASSW wc{};
            wc.lpfnWndProc = UpdateProc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.hbrBackground = CreateSolidBrush(RGB(246, 246, 248));
            wc.lpszClassName = L"VideoPlayerUpdate";
            RegisterClassW(&wc);
            reg = true;
        }
        RECT mr; GetWindowRect(g_main, &mr);
        int w = S(380), h = S(168);
        int x = mr.left + ((mr.right - mr.left) - w) / 2;
        int y = mr.top + ((mr.bottom - mr.top) - h) / 2;
        captureUpdateBackdrop(x, y, w, h);
        g_updateWnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"VideoPlayerUpdate", L"업데이트",
            WS_POPUP | WS_VISIBLE, x, y, w, h, g_main, nullptr, GetModuleHandleW(nullptr), nullptr);
        InvalidateRect(g_updateWnd, nullptr, FALSE);
        UpdateWindow(g_updateWnd);
    } else {
        ShowWindow(g_updateWnd, SW_SHOW);
        InvalidateRect(g_updateWnd, nullptr, FALSE);
    }
    g_menuOpen = true;
}

static void onUpdateResult(UpdateInfo* info) {
    g_updateBusy = false;
    if (!info) return;
    g_update = *info;
    delete info;
    if (!g_update.ok) {
        if (g_update.manual) showOsd(L"인터넷 연결을 확인해 주세요");
        return;
    }
    if (g_update.newer) {
        g_updateAvailable = true;
        if (g_bar) InvalidateRect(g_bar, nullptr, FALSE);
        showUpdatePrompt(L"");
    }
    else if (g_update.manual) showOsd(std::wstring(L"최신 버전이에요 (v") + APP_VERSION + L")");
}

static void onUpdateProgress(WPARAM wp, LPARAM lp) {
    if (wp != 1000) {
        g_updatePercent = (int)wp;
        if (g_updateWnd) {
            InvalidateRect(g_updateWnd, nullptr, FALSE);
            UpdateWindow(g_updateWnd);
        }
        return;
    }
    auto* pr = (UpdateProgress*)lp;
    if (!pr) return;
    g_updateBusy = false;
    if (pr->failed) {
        g_updateStatus = pr->text;
        if (g_updateWnd) InvalidateRect(g_updateWnd, nullptr, FALSE);
    } else if (pr->done) {
        std::wstring path = pr->path;
        delete pr;
        launchInstallerAndExit(path);
        return;
    }
    delete pr;
}

static void installUpdateMenu() {
    HMENU sys = GetSystemMenu(g_main, FALSE);
    if (sys) {
        AppendMenuW(sys, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(sys, MF_STRING, IDM_CHECK_UPDATE, L"업데이트 확인");
    }
}
