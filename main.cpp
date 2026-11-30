#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objidl.h>
#include <winhttp.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <mutex>
#include <algorithm>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")

static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

static std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}

static bool HasRtl(const std::wstring& s) {
    for (wchar_t c : s) {
        if ((c >= 0x0590 && c <= 0x05FF) ||
            (c >= 0x0600 && c <= 0x06FF) ||
            (c >= 0x0750 && c <= 0x077F) ||
            (c >= 0x08A0 && c <= 0x08FF) ||
            (c >= 0xFB50 && c <= 0xFDFF) ||
            (c >= 0xFE70 && c <= 0xFEFF))
            return true;
    }
    return false;
}

static void AutoScrollToBottom();
static void SendToAI(const std::string& imageB64 = "");
static int  g_width   = 460;
static int  g_height  = 620;
static int  g_opacity = 255;
static int  RunSelfTest(HWND hw);
static void ToggleOverlay();
static void ShowOverlay();
static void InstallKeyHook();
static void RemoveKeyHook();
static void CheckCornerPanic();
static void DoScan();
static bool PasteFromHistory();
static void RememberClipboard(HWND hw);

#define TIH_HOTKEY_ID   0xA1F0
#define TIH_KILL_ID     0xA1F1
#define TIH_NUKE_ID     0xA1F2
#define TIH_SCAN_ID     0xA1F3
#define TIH_WM_AI_DONE  (WM_APP + 50)
#define TIH_WM_AI_ERR   (WM_APP + 51)
#define TIH_WM_AI_CHUNK (WM_APP + 52)
#define TIH_WM_SEND     (WM_APP + 60)

struct KeyBind {
    int         id;
    const char* label;
    UINT        mod;
    UINT        vk;
};

static KeyBind g_binds[] = {
    { TIH_HOTKEY_ID, "Toggle Window",  0, VK_F9  },
    { TIH_SCAN_ID,   "Scan Screen",    0, VK_F10 },
    { TIH_KILL_ID,   "Exit",           0, VK_F11 },
    { TIH_NUKE_ID,   "Self-Destruct",  0, VK_F12 },
};
static const int BIND_COUNT = 4;
static bool g_showBinds  = false;
static int  g_listenIdx  = -1;

static std::string VKName(UINT vk) {
    if (vk >= 'A' && vk <= 'Z') { char b[2] = { (char)vk, 0 }; return b; }
    if (vk >= '0' && vk <= '9') { char b[2] = { (char)vk, 0 }; return b; }
    if (vk >= VK_F1 && vk <= VK_F12) { char b[4]; wsprintfA(b, "F%d", vk - VK_F1 + 1); return b; }
    switch (vk) {
        case VK_OEM_3:   return "`";
        case VK_OEM_1:   return ";";
        case VK_OEM_2:   return "/";
        case VK_OEM_4:   return "[";
        case VK_OEM_5:   return "\\";
        case VK_OEM_6:   return "]";
        case VK_OEM_7:   return "'";
        case VK_OEM_PLUS:  return "=";
        case VK_OEM_MINUS: return "-";
        case VK_OEM_COMMA: return ",";
        case VK_OEM_PERIOD:return ".";
        case VK_END:     return "End";
        case VK_HOME:    return "Home";
        case VK_DELETE:  return "Del";
        case VK_INSERT:  return "Ins";
        case VK_ESCAPE:  return "Esc";
        case VK_RETURN:  return "Enter";
        case VK_SPACE:   return "Space";
        case VK_TAB:     return "Tab";
        case VK_BACK:    return "Backspace";
        case VK_PRIOR:   return "PgUp";
        case VK_NEXT:    return "PgDn";
        case VK_UP:      return "Up";
        case VK_DOWN:    return "Down";
        case VK_LEFT:    return "Left";
        case VK_RIGHT:   return "Right";
        default: { char b[8]; wsprintfA(b, "0x%02X", vk); return b; }
    }
}

static std::string BindStr(UINT mod, UINT vk) {
    std::string s;
    if (mod & MOD_CONTROL) s += "Ctrl+";
    if (mod & MOD_SHIFT)   s += "Shift+";
    if (mod & MOD_ALT)     s += "Alt+";
    s += VKName(vk);
    return s;
}

static UINT ParseVK(const std::string& s) {
    if (s.size() == 1) {
        char c = s[0];
        if (c >= 'A' && c <= 'Z') return (UINT)c;
        if (c >= 'a' && c <= 'z') return (UINT)(c - 32);
        if (c >= '0' && c <= '9') return (UINT)c;
        if (c == '`')  return VK_OEM_3;
        if (c == ';')  return VK_OEM_1;
        if (c == '/')  return VK_OEM_2;
        if (c == '[')  return VK_OEM_4;
        if (c == '\\') return VK_OEM_5;
        if (c == ']')  return VK_OEM_6;
        if (c == '\'') return VK_OEM_7;
        if (c == '=')  return VK_OEM_PLUS;
        if (c == '-')  return VK_OEM_MINUS;
        if (c == ',')  return VK_OEM_COMMA;
        if (c == '.')  return VK_OEM_PERIOD;
    }
    if (s == "End")    return VK_END;
    if (s == "Home")   return VK_HOME;
    if (s == "Del")    return VK_DELETE;
    if (s == "Ins")    return VK_INSERT;
    if (s == "Esc")    return VK_ESCAPE;
    if (s == "Enter")  return VK_RETURN;
    if (s == "Space")  return VK_SPACE;
    if (s == "Tab")    return VK_TAB;
    if (s == "Backspace") return VK_BACK;
    if (s == "PgUp")   return VK_PRIOR;
    if (s == "PgDn")   return VK_NEXT;
    if (s == "Up")     return VK_UP;
    if (s == "Down")   return VK_DOWN;
    if (s == "Left")   return VK_LEFT;
    if (s == "Right")  return VK_RIGHT;
    if (s[0] == 'F' && s.size() <= 3) {
        int n = atoi(s.c_str() + 1);
        if (n >= 1 && n <= 12) return VK_F1 + n - 1;
    }
    return 0;
}

static void ParseBindStr(const std::string& s, UINT& mod, UINT& vk) {
    mod = 0; vk = 0;
    std::string tok;
    std::string last;
    for (size_t i = 0; i <= s.size(); i++) {
        if (i == s.size() || s[i] == '+') {
            if (!tok.empty()) {
                if (tok == "Ctrl")       mod |= MOD_CONTROL;
                else if (tok == "Shift") mod |= MOD_SHIFT;
                else if (tok == "Alt")   mod |= MOD_ALT;
                else last = tok;
            }
            tok.clear();
        } else tok += s[i];
    }
    if (!last.empty()) vk = ParseVK(last);
}

static std::string g_iniPath;

static void SaveKeybinds() {
    if (g_iniPath.empty()) return;
    for (int i = 0; i < BIND_COUNT; i++) {
        std::string val = BindStr(g_binds[i].mod, g_binds[i].vk);
        WritePrivateProfileStringA("keybinds", g_binds[i].label,
            val.c_str(), g_iniPath.c_str());
    }
}

static void SaveWindowSettings() {
    if (g_iniPath.empty()) return;
    char buf[32];
    wsprintfA(buf, "%d", g_width);
    WritePrivateProfileStringA("window", "width", buf, g_iniPath.c_str());
    wsprintfA(buf, "%d", g_height);
    WritePrivateProfileStringA("window", "height", buf, g_iniPath.c_str());
    wsprintfA(buf, "%d", g_opacity);
    WritePrivateProfileStringA("window", "opacity", buf, g_iniPath.c_str());
}

static const COLORREF C_BG_MAIN     = RGB(33, 33, 33);
static const COLORREF C_BG_SIDEBAR  = RGB(23, 23, 23);
static const COLORREF C_BG_INPUT    = RGB(47, 47, 47);
static const COLORREF C_BG_INPUT_BD = RGB(86, 86, 86);
static const COLORREF C_BG_USER     = RGB(47, 47, 47);
static const COLORREF C_BG_AI       = RGB(33, 33, 33);
static const COLORREF C_TEXT_MAIN   = RGB(236, 236, 236);
static const COLORREF C_TEXT_DIM    = RGB(142, 142, 160);
static const COLORREF C_TEXT_USER   = RGB(236, 236, 236);
static const COLORREF C_TEXT_AI     = RGB(209, 213, 219);
static const COLORREF C_ACCENT      = RGB(25, 195, 125);
static const COLORREF C_BORDER      = RGB(65, 65, 65);
static const COLORREF C_SCROLL_THUMB= RGB(86, 86, 86);
static const COLORREF C_SCROLL_TRACK= RGB(33, 33, 33);
static const COLORREF C_BTN_SEND    = RGB(103, 103, 115);
static const COLORREF C_BTN_SEND_ACT= RGB(25, 195, 125);
static const COLORREF C_BTN_SCAN    = RGB(55, 114, 175);
static const COLORREF C_MAC_CLOSE   = RGB(255, 95, 87);
static const COLORREF C_MAC_MIN     = RGB(255, 189, 46);
static const COLORREF C_MAC_MAX     = RGB(39, 201, 63);
static const COLORREF C_MAC_IDLE    = RGB(75, 75, 75);
static const COLORREF C_SCAN_GLOW   = RGB(16, 163, 127);
static const COLORREF C_SCAN_BG     = RGB(25, 195, 125);
static const COLORREF C_SCAN_BORDER = RGB(20, 160, 105);

static DWORD GetSeed() {
    DWORD s = 0;
    char root[4] = { 'C', ':', (char)92, 0 };
    DWORD vol = 0;
    GetVolumeInformationA(root, NULL, 0, &vol, NULL, NULL, NULL, 0);
    s ^= vol * 2654435761u;
    HKEY k;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        char guid[64] = {};
        DWORD cb = sizeof(guid);
        if (RegQueryValueExA(k, "MachineGuid", NULL, NULL, (LPBYTE)guid, &cb) == ERROR_SUCCESS)
            for (char* p = guid; *p; p++) s = s * 33 + (BYTE)*p;
        RegCloseKey(k);
    }
    s = s * 33 + GetCurrentProcessId();
    s = s * 33 + (DWORD)__DATE__[4];
    s = s * 33 + (DWORD)__TIME__[7];
    return s;
}

static std::string MakeClassName() {
    DWORD h = GetSeed();
    for (const char* p = "TIHost"; *p; p++) h = h * 31 + *p;
    char b[48];
    sprintf_s(b, "Chrome_WidgetWin_%X", (h & 0xFFFFF) | 0x100000);
    return b;
}

enum Role { R_USER, R_AI, R_SYS };

struct Msg {
    Role         role;
    std::wstring text;
    int          measuredH;
};

static HWND              g_hWnd       = NULL;
static HFONT             g_fBody      = NULL;
static HFONT             g_fBold      = NULL;
static HFONT             g_fSmall     = NULL;
static HFONT             g_fLabel     = NULL;
static HBRUSH            g_brBg       = NULL;
static HBRUSH            g_brInput    = NULL;
static bool              g_vis        = false;
static int               g_scrollY    = 0;
static int               g_contentH   = 0;
static std::string       g_apiKey;
static std::string       g_model      = "gpt-4o";
static std::wstring      g_pendReply;
static bool              g_thinking   = false;
static std::vector<Msg>  g_msgs;
static std::mutex        g_mtx;
static std::wstring      g_inputBuf;
static int               g_inputPos   = 0;
static bool              g_cursorOn   = true;
static HHOOK             g_hookKb     = NULL;

static bool g_opacityDrag = false;
static bool g_streamActive = false;
static bool g_resizing = false;
static int g_resizeEdge = 0;
static POINT g_resizeStart = {};
static int g_resizeStartW = 0;
static int g_resizeStartH = 0;
static const int MIN_OPACITY = 38;
static const int MAX_OPACITY = 255;
static const int MIN_WIDTH = 300;
static const int MIN_HEIGHT = 400;
static const int TITLE_H = 44;
static const int INPUT_H = 44;
static const int PAD = 14;
static const int MSG_PAD = 10;
static const int BUBBLE_RAD = 12;
static const int SCROLLBAR_W = 6;

static void RegisterAllHotkeys() {
    for (int i = 0; i < BIND_COUNT; i++)
        RegisterHotKey(g_hWnd, g_binds[i].id, g_binds[i].mod, g_binds[i].vk);
}

static void UnregisterAllHotkeys() {
    for (int i = 0; i < BIND_COUNT; i++)
        UnregisterHotKey(g_hWnd, g_binds[i].id);
}

static void MakeVisible() {
    SetLayeredWindowAttributes(g_hWnd, 0, (BYTE)g_opacity, LWA_ALPHA);
    SetWindowPos(g_hWnd, HWND_TOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    g_vis = true;
}

static void MakeInvisible() {
    SetLayeredWindowAttributes(g_hWnd, 0, 0, LWA_ALPHA);
    SetWindowPos(g_hWnd, HWND_NOTOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    g_vis = false;
}

static void ToggleOverlay() {
    if (g_vis) MakeInvisible();
    else       MakeVisible();
}

static void ShowOverlay() { MakeVisible(); }

typedef BOOL(WINAPI* pfnSWDA)(HWND, DWORD);
typedef BOOL(WINAPI* pfnGWDA)(HWND, DWORD*);
static pfnSWDA pSetWDA = nullptr;
static pfnGWDA pGetWDA = nullptr;

static void ResolveAffinityAPI() {
    if (pSetWDA) return;
    HMODULE u = GetModuleHandleA("user32.dll");
    if (!u) return;
    pSetWDA = (pfnSWDA)GetProcAddress(u, "SetWindowDisplayAffinity");
    pGetWDA = (pfnGWDA)GetProcAddress(u, "GetWindowDisplayAffinity");
}

static void ApplyAffinity(HWND hw) {
    ResolveAffinityAPI();
    if (!pSetWDA) return;
    // TIH_SHOWCAPTURE=1 keeps the window in captures; useful when working on
    // the UI, since the whole point of the default is that it is invisible.
    if (GetEnvironmentVariableA("TIH_SHOWCAPTURE", NULL, 0)) {
        pSetWDA(hw, 0);
        return;
    }
    if (pSetWDA(hw, 0x00000011)) {
        if (pGetWDA) {
            DWORD cur = 0;
            pGetWDA(hw, &cur);
            if (cur == 0x00000011) return;
        } else return;
    }
    pSetWDA(hw, 0x00000001);
}

// WDA_EXCLUDEFROMCAPTURE means the compositor already leaves the overlay out of
// every capture, so CaptureScreen does not have to fade first. WDA_MONITOR
// (the pre-2004 fallback) still paints the window black on capture, so there we
// fade. Re-assert affinity here: a DWM reset silently drops it.
static bool ExcludeIsPassthrough() {
    ApplyAffinity(g_hWnd);
    if (!pGetWDA) return false;
    DWORD cur = 0;
    return pGetWDA(g_hWnd, &cur) && cur == 0x00000011;
}

static DWORD       g_watchPid  = 0;
static std::string g_watchPath;
static const char  Q = 34;

static std::string OwnExePath() {
    char b[MAX_PATH] = {};
    GetModuleFileNameA(NULL, b, MAX_PATH);
    return b;
}

static std::string Quoted(const std::string& s) {
    return std::string(1, Q) + s + std::string(1, Q);
}

// Marker the watcher honours so a deliberate exit is not undone.
static std::string ExitMarker(DWORD pid) {
    char tmp[MAX_PATH] = {};
    char out[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tmp);
    wsprintfA(out, "%stih%lu.ok", tmp, pid);
    return out;
}

static void SpawnShort(std::string cmd, const char* app) {
    STARTUPINFOA si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    if (CreateProcessA(app, (LPSTR)cmd.c_str(), NULL, NULL, FALSE,
            CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

// Survivability: a taskkill on this image, or anything that kills by name,
// drops the overlay mid-exam. Keep a copy of the binary in %TEMP% under a random
// name whose only job is to wait on our process handle and relaunch us. The
// copy is not TextInputHost.exe, so a name-based kill or a process-name filter
// misses it, and the relaunched command line carries no arguments.
// Copies and markers are named th<pid>_... / tih<pid>.ok so a fresh instance can
// tell which ones belong to a live overlay. Sweep the dead ones: killing both
// processes by hand otherwise leaves the copy behind forever.
static void SweepStale(DWORD keepA, DWORD keepB) {
    char tmp[MAX_PATH] = {};
    if (!GetTempPathA(MAX_PATH, tmp)) return;
    WIN32_FIND_DATAA fd = {};
    HANDLE f = FindFirstFileA((std::string(tmp) + "th*.exe").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        DWORD pid = (DWORD)strtoul(fd.cFileName + 2, NULL, 16);
        if (pid == keepA || pid == keepB) continue;
        HANDLE probe = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (probe) { CloseHandle(probe); continue; }
        DeleteFileA((std::string(tmp) + fd.cFileName).c_str());
        DeleteFileA((std::string(tmp) + "tih" + std::to_string(pid) + ".ok").c_str());
    } while (FindNextFileA(f, &fd));
    FindClose(f);
}

static void SpawnWatcher() {
    SweepStale(GetCurrentProcessId(), g_watchPid);
    char tmp[MAX_PATH] = {};
    if (!GetTempPathA(MAX_PATH, tmp)) return;
    char copy[MAX_PATH] = {};
    wsprintfA(copy, "%sth%lX_%X.exe", tmp, GetCurrentProcessId(), GetSeed());
    if (!CopyFileA(OwnExePath().c_str(), copy, FALSE)) return;
    g_watchPath = copy;
    std::string cmd = Quoted(g_watchPath) + " --watch " +
        std::to_string(GetCurrentProcessId()) + " " + Quoted(OwnExePath());
    STARTUPINFOA si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    if (CreateProcessA(copy, (LPSTR)cmd.c_str(), NULL, NULL, FALSE,
            CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        g_watchPid = pi.dwProcessId;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else {
        DeleteFileA(copy);
        g_watchPath.clear();
    }
    DeleteFileA(ExitMarker(GetCurrentProcessId()).c_str());
}

// Graceful exit: mark the pid so a watcher that wins the race does not relaunch,
// then kill it and drop the temp copy.
static void StopWatcher() {
    if (!g_watchPid) return;
    std::string marker = ExitMarker(GetCurrentProcessId());
    FILE* m = NULL;
    if (fopen_s(&m, marker.c_str(), "w") == 0) fclose(m);
    HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, g_watchPid);
    if (h) {
        TerminateProcess(h, 0);
        WaitForSingleObject(h, 1000);
        CloseHandle(h);
    }
    g_watchPid = 0;
    DeleteFileA(marker.c_str());
    for (int i = 0; i < 20 && !g_watchPath.empty(); i++) {
        if (DeleteFileA(g_watchPath.c_str())) g_watchPath.clear();
        else Sleep(50);
    }
}
// --watch <pid> <path>
static int RunWatcherMode() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 0;
    if (argc < 4) { LocalFree(argv); return 0; }
    DWORD parent = (DWORD)wcstoul(argv[2], NULL, 10);
    std::string target = WideToUtf8(argv[3]);
    LocalFree(argv);

    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, parent);
    if (!h) return 0;
    WaitForSingleObject(h, INFINITE);
    CloseHandle(h);

    std::string marker = ExitMarker(parent);
    bool graceful = GetFileAttributesA(marker.c_str()) != INVALID_FILE_ATTRIBUTES;
    DeleteFileA(marker.c_str());

    if (!graceful && !target.empty()) SpawnShort(Quoted(target), target.c_str());

    SpawnShort("cmd /c ping -n 3 127.0.0.1 >nul & del /f /q " +
        Quoted(OwnExePath()), NULL);
    return 0;
}
static void LoadCfg() {
    char ep[MAX_PATH];
    GetModuleFileNameA(NULL, ep, MAX_PATH);
    std::string ini(ep);
    auto sl = ini.find_last_of("\\/");
    if (sl != std::string::npos) ini = ini.substr(0, sl + 1);
    ini += "config.ini";
    g_iniPath = ini;

    char v[512];
    GetPrivateProfileStringA("api", "key", "", v, sizeof(v), ini.c_str());
    if (v[0]) g_apiKey = v;

    GetPrivateProfileStringA("api", "model", "gpt-4o", v, sizeof(v), ini.c_str());
    if (v[0]) g_model = v;

    if (g_apiKey.empty()) {
        char* env = nullptr;
        size_t len = 0;
        if (_dupenv_s(&env, &len, "OPENAI_API_KEY") == 0 && env) {
            g_apiKey = env;
            free(env);
        }
    }

    for (int i = 0; i < BIND_COUNT; i++) {
        GetPrivateProfileStringA("keybinds", g_binds[i].label, "",
            v, sizeof(v), ini.c_str());
        if (v[0]) {
            UINT mod = 0, vk = 0;
            ParseBindStr(v, mod, vk);
            if (vk) { g_binds[i].mod = mod; g_binds[i].vk = vk; }
        }
    }

    int ww = GetPrivateProfileIntA("window", "width", 460, ini.c_str());
    int wh = GetPrivateProfileIntA("window", "height", 620, ini.c_str());
    int wo = GetPrivateProfileIntA("window", "opacity", 255, ini.c_str());
    if (ww >= MIN_WIDTH && ww <= 2000) g_width = ww;
    if (wh >= MIN_HEIGHT && wh <= 2000) g_height = wh;
    if (wo >= MIN_OPACITY && wo <= MAX_OPACITY) g_opacity = wo;
}

static std::string JEsc(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 16);
    for (char c : s) {
        switch (c) {
        case '"':  o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n";  break;
        case '\r': o += "\\r";  break;
        case '\t': o += "\\t";  break;
        default:
            if ((unsigned char)c < 0x20) {
                char h[8]; wsprintfA(h, "\\u%04x", (unsigned char)c);
                o += h;
            } else o += c;
        }
    }
    return o;
}

static std::string JExtract(const std::string& j, const char* k) {
    std::string needle = std::string("\"") + k + "\"";
    size_t kp = j.find(needle);
    if (kp == std::string::npos) return "";
    size_t col = j.find(':', kp + needle.size());
    if (col == std::string::npos) return "";
    size_t qs = j.find('"', col + 1);
    if (qs == std::string::npos) return "";
    qs++;
    std::string r;
    for (size_t i = qs; i < j.size(); i++) {
        if (j[i] == '\\' && i + 1 < j.size()) {
            i++;
            switch (j[i]) {
            case '"':  r += '"';  break;
            case '\\': r += '\\'; break;
            case 'n':  r += '\n'; break;
            case 'r':  r += '\r'; break;
            case 't':  r += '\t'; break;
            case 'u': {
                if (i + 4 < j.size()) {
                    unsigned int cp = 0;
                    for (int m = 1; m <= 4; m++) {
                        char ch = j[i + m];
                        cp <<= 4;
                        if (ch >= '0' && ch <= '9') cp |= ch - '0';
                        else if (ch >= 'a' && ch <= 'f') cp |= ch - 'a' + 10;
                        else if (ch >= 'A' && ch <= 'F') cp |= ch - 'A' + 10;
                    }
                    i += 4;
                    if (cp >= 0xD800 && cp <= 0xDBFF && (i + 6) < j.size()
                        && j[i + 1] == '\\' && j[i + 2] == 'u') {
                        unsigned int lo = 0;
                        for (int m = 3; m <= 6; m++) {
                            char ch = j[i + m];
                            lo <<= 4;
                            if (ch >= '0' && ch <= '9') lo |= ch - '0';
                            else if (ch >= 'a' && ch <= 'f') lo |= ch - 'a' + 10;
                            else if (ch >= 'A' && ch <= 'F') lo |= ch - 'A' + 10;
                        }
                        if (lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            i += 6;
                        }
                    }
                    if (cp < 0x80) {
                        r += (char)cp;
                    } else if (cp < 0x800) {
                        r += (char)(0xC0 | (cp >> 6));
                        r += (char)(0x80 | (cp & 0x3F));
                    } else if (cp < 0x10000) {
                        r += (char)(0xE0 | (cp >> 12));
                        r += (char)(0x80 | ((cp >> 6) & 0x3F));
                        r += (char)(0x80 | (cp & 0x3F));
                    } else {
                        r += (char)(0xF0 | (cp >> 18));
                        r += (char)(0x80 | ((cp >> 12) & 0x3F));
                        r += (char)(0x80 | ((cp >> 6) & 0x3F));
                        r += (char)(0x80 | (cp & 0x3F));
                    }
                }
                break;
            }
            default:   r += j[i]; break;
            }
        } else if (j[i] == '"') break;
        else r += j[i];
    }
    return r;
}

static const char B64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static std::string B64Enc(const BYTE* d, size_t len) {
    std::string o;
    o.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t n = (uint32_t)d[i] << 16;
        if (i + 1 < len) n |= (uint32_t)d[i + 1] << 8;
        if (i + 2 < len) n |= (uint32_t)d[i + 2];
        o += B64[(n >> 18) & 0x3F];
        o += B64[(n >> 12) & 0x3F];
        o += (i + 1 < len) ? B64[(n >> 6) & 0x3F] : '=';
        o += (i + 2 < len) ? B64[n & 0x3F] : '=';
    }
    return o;
}

static bool GetJpegClsid(CLSID* pClsid) {
    UINT num = 0, sz = 0;
    Gdiplus::GetImageEncodersSize(&num, &sz);
    if (!sz) return false;
    auto* pi = (Gdiplus::ImageCodecInfo*)malloc(sz);
    if (!pi) return false;
    Gdiplus::GetImageEncoders(num, sz, pi);
    for (UINT i = 0; i < num; i++) {
        if (wcscmp(pi[i].MimeType, L"image/jpeg") == 0) {
            *pClsid = pi[i].Clsid;
            free(pi);
            return true;
        }
    }
    free(pi);
    return false;
}

static std::string CaptureScreen() {
    // DwmFlush after each alpha change: Sleep(60) is not a synchronisation
    // primitive and intermittently captured a half-faded overlay.
    bool fade = g_vis && !ExcludeIsPassthrough();
    if (fade) { SetLayeredWindowAttributes(g_hWnd, 0, 0, LWA_ALPHA); DwmFlush(); }

    // Whole virtual desktop, not just the primary monitor.
    int x = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int w = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    HDC hScr = GetDC(NULL);
    HDC hMem = CreateCompatibleDC(hScr);
    HBITMAP hBmp = CreateCompatibleBitmap(hScr, w, h);
    SelectObject(hMem, hBmp);
    BitBlt(hMem, 0, 0, w, h, hScr, x, y, SRCCOPY);

    if (fade) { SetLayeredWindowAttributes(g_hWnd, 0, (BYTE)g_opacity, LWA_ALPHA); DwmFlush(); }

    // Downscale big desktops before encoding.
    const int MAX_DIM = 1920;
    Gdiplus::Bitmap src(hBmp, NULL);
    Gdiplus::Bitmap* scaled = NULL;
    Gdiplus::Bitmap* enc = &src;
    if (w > MAX_DIM || h > MAX_DIM) {
        double f = (double)MAX_DIM / (double)((std::max)(w, h));
        scaled = new Gdiplus::Bitmap((int)(w * f), (int)(h * f), PixelFormat32bppRGB);
        Gdiplus::Graphics g(scaled);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.DrawImage(&src, 0, 0, scaled->GetWidth(), scaled->GetHeight());
        enc = scaled;
    }
    Gdiplus::Bitmap& bmp = *enc;
    CLSID jClsid;
    std::string result;

    if (GetJpegClsid(&jClsid)) {
        Gdiplus::EncoderParameters ep;
        ep.Count = 1;
        ep.Parameter[0].Guid = Gdiplus::EncoderQuality;
        ep.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
        ep.Parameter[0].NumberOfValues = 1;
        ULONG q = 45;
        ep.Parameter[0].Value = &q;

        IStream* ps = NULL;
        CreateStreamOnHGlobal(NULL, TRUE, &ps);
        if (ps) {
            bmp.Save(ps, &jClsid, &ep);
            HGLOBAL hg = NULL;
            GetHGlobalFromStream(ps, &hg);
            if (hg) {
                SIZE_T sz = GlobalSize(hg);
                void* ptr = GlobalLock(hg);
                if (ptr && sz) result = B64Enc((const BYTE*)ptr, sz);
                GlobalUnlock(hg);
            }
            ps->Release();
        }
    }

    DeleteObject(hBmp);
    delete scaled;
    DeleteDC(hMem);
    ReleaseDC(NULL, hScr);
    return result;
}

static std::string BuildPayload(const std::string& img) {
    std::string p = "{\"model\":\"" + g_model + "\",\"messages\":[";
    p += "{\"role\":\"system\",\"content\":\"You are a concise, helpful assistant. "
         "Give direct answers. Use short paragraphs. If shown a screenshot of an exam or quiz, "
         "answer the visible questions accurately and concisely.\"},";

    std::lock_guard<std::mutex> lk(g_mtx);
    int start = 0;
    if ((int)g_msgs.size() > 20) start = (int)g_msgs.size() - 20;

    for (int i = start; i < (int)g_msgs.size(); i++) {
        auto& m = g_msgs[i];
        if (m.role == R_SYS) continue;
        const char* r = (m.role == R_USER) ? "user" : "assistant";
        std::string utf8text = WideToUtf8(m.text);

        if (m.role == R_USER && !img.empty() && i == (int)g_msgs.size() - 1) {
            p += "{\"role\":\"user\",\"content\":[";
            p += "{\"type\":\"text\",\"text\":\"" + JEsc(utf8text) + "\"},";
            p += "{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/jpeg;base64,";
            p += img;
            p += "\"}}]}";
        } else {
            p += "{\"role\":\"" + std::string(r) + "\",";
            p += "\"content\":\"" + JEsc(utf8text) + "\"}";
        }
        if (i < (int)g_msgs.size() - 1) p += ",";
    }
    p += "],\"max_completion_tokens\":2048,\"stream\":true}";
    return p;
}

struct WorkItem { HWND hw; std::string payload; };

static DWORD WINAPI AIThread(LPVOID p) {
    WorkItem* w = (WorkItem*)p;
    HWND hw = w->hw;
    std::string& payload = w->payload;

    HINTERNET hS = WinHttpOpen(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hS) {
        { std::lock_guard<std::mutex> lk(g_mtx); g_pendReply = L"[Connection error]"; }
        PostMessage(hw, TIH_WM_AI_DONE, 0, 0);
        delete w; return 0;
    }

    HINTERNET hC = WinHttpConnect(hS, L"api.openai.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hC) {
        WinHttpCloseHandle(hS);
        { std::lock_guard<std::mutex> lk(g_mtx); g_pendReply = L"[Connection error]"; }
        PostMessage(hw, TIH_WM_AI_DONE, 0, 0);
        delete w; return 0;
    }

    HINTERNET hR = WinHttpOpenRequest(hC, L"POST", L"/v1/chat/completions",
        NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hR) {
        WinHttpCloseHandle(hC); WinHttpCloseHandle(hS);
        { std::lock_guard<std::mutex> lk(g_mtx); g_pendReply = L"[Request error]"; }
        PostMessage(hw, TIH_WM_AI_DONE, 0, 0);
        delete w; return 0;
    }

    std::wstring auth = L"Authorization: Bearer ";
    for (char c : g_apiKey) auth += (wchar_t)c;
    WinHttpAddRequestHeaders(hR, auth.c_str(), (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
    WinHttpAddRequestHeaders(hR, L"Content-Type: application/json", (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);

    BOOL ok = WinHttpSendRequest(hR, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
        (LPVOID)payload.c_str(), (DWORD)payload.size(), (DWORD)payload.size(), NULL);

    if (!ok || !WinHttpReceiveResponse(hR, NULL)) {
        WinHttpCloseHandle(hR); WinHttpCloseHandle(hC); WinHttpCloseHandle(hS);
        { std::lock_guard<std::mutex> lk(g_mtx); g_pendReply = L"[Request failed]"; }
        PostMessage(hw, TIH_WM_AI_DONE, 0, 0);
        delete w; return 0;
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    WinHttpQueryHeaders(hR, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);

    if (statusCode != 200) {
        std::string resp;
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hR, &avail) && avail > 0) {
            std::vector<char> buf(avail + 1, 0);
            DWORD rd = 0;
            WinHttpReadData(hR, buf.data(), avail, &rd);
            resp.append(buf.data(), rd);
        }
        std::string err = JExtract(resp, "message");
        if (err.empty()) err = "HTTP " + std::to_string(statusCode);
        { std::lock_guard<std::mutex> lk(g_mtx); g_pendReply = Utf8ToWide("[Error: " + err + "]"); }
        WinHttpCloseHandle(hR); WinHttpCloseHandle(hC); WinHttpCloseHandle(hS);
        PostMessage(hw, TIH_WM_AI_DONE, 0, 0);
        delete w; return 0;
    }

    std::string buffer;
    std::string accumulated;
    bool done = false;
    DWORD avail = 0;

    while (!done && WinHttpQueryDataAvailable(hR, &avail) && avail > 0) {
        std::vector<char> buf(avail + 1, 0);
        DWORD rd = 0;
        WinHttpReadData(hR, buf.data(), avail, &rd);
        for (DWORD i = 0; i < rd; i++)
            if (buf[i] != '\r') buffer += buf[i];

        size_t pos = 0;
        while (!done) {
            size_t end = buffer.find("\n\n", pos);
            if (end == std::string::npos) break;
            std::string event = buffer.substr(pos, end - pos);
            pos = end + 2;

            size_t dp = event.find("data: ");
            if (dp == std::string::npos) continue;
            std::string json = event.substr(dp + 6);
            if (json.find("[DONE]") != std::string::npos) { done = true; break; }

            std::string content = JExtract(json, "content");
            if (!content.empty()) {
                accumulated += content;
                { std::lock_guard<std::mutex> lk(g_mtx); g_pendReply = Utf8ToWide(accumulated); }
                PostMessage(hw, TIH_WM_AI_CHUNK, 0, 0);
            }
        }
        if (pos > 0) buffer = buffer.substr(pos);
    }

    if (accumulated.empty()) {
        { std::lock_guard<std::mutex> lk(g_mtx);
          if (g_pendReply.empty()) g_pendReply = L"[No response]"; }
    } else {
        { std::lock_guard<std::mutex> lk(g_mtx); g_pendReply = Utf8ToWide(accumulated); }
    }

    WinHttpCloseHandle(hR);
    WinHttpCloseHandle(hC);
    WinHttpCloseHandle(hS);
    PostMessage(hw, TIH_WM_AI_DONE, 0, 0);
    delete w;
    return 0;
}

static void SendToAI(const std::string& imageB64) {
    if (g_apiKey.empty()) {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_msgs.push_back({ R_AI,
            L"No API key. Set OPENAI_API_KEY or add key= to [api] in config.ini", 0 });
        InvalidateRect(g_hWnd, NULL, TRUE);
        return;
    }
    g_thinking = true;
    InvalidateRect(g_hWnd, NULL, TRUE);
    std::string payload = BuildPayload(imageB64);
    WorkItem* w = new WorkItem{ g_hWnd, payload };
    CreateThread(NULL, 0, AIThread, w, 0, NULL);
}

static void FillRoundRect(HDC hdc, int x, int y, int w, int h, int r, COLORREF c) {
    HBRUSH br = CreateSolidBrush(c);
    HPEN pen = CreatePen(PS_SOLID, 1, c);
    HBRUSH ob = (HBRUSH)SelectObject(hdc, br);
    HPEN op = (HPEN)SelectObject(hdc, pen);
    RoundRect(hdc, x, y, x + w, y + h, r, r);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

static int MeasureWrap(HDC hdc, const wchar_t* text, int width, UINT flags = 0) {
    RECT rc = { 0, 0, width, 0 };
    DrawTextW(hdc, text, -1, &rc, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | flags);
    return rc.bottom;
}

static void Paint(HWND hw, HDC hdc) {
    RECT rc;
    GetClientRect(hw, &rc);
    int w = rc.right, h = rc.bottom;

    RECT bgRc = { 0, 0, w, h };
    HBRUSH bgBr = CreateSolidBrush(C_BG_MAIN);
    FillRect(hdc, &bgRc, bgBr);
    DeleteObject(bgBr);

    SetBkMode(hdc, TRANSPARENT);

    RECT titleRc = { 0, 0, w, TITLE_H };
    HBRUSH titleBr = CreateSolidBrush(C_BG_SIDEBAR);
    FillRect(hdc, &titleRc, titleBr);
    DeleteObject(titleBr);

    SelectObject(hdc, g_fBold);
    SetTextColor(hdc, C_TEXT_MAIN);
    RECT titleTxt = { PAD + 8, 0, w - 80, TITLE_H };
    DrawTextA(hdc, "ChatGPT", -1, &titleTxt, DT_SINGLELINE | DT_VCENTER | DT_LEFT);

    int infoCX = PAD + 90, infoCY = TITLE_H / 2, infoR = 10;
    {
        HPEN ip = CreatePen(PS_SOLID, 1, C_TEXT_DIM);
        HBRUSH ib = (HBRUSH)GetStockObject(NULL_BRUSH);
        HPEN oip = (HPEN)SelectObject(hdc, ip);
        HBRUSH oib = (HBRUSH)SelectObject(hdc, ib);
        Ellipse(hdc, infoCX - infoR, infoCY - infoR, infoCX + infoR, infoCY + infoR);
        SelectObject(hdc, oip); SelectObject(hdc, oib);
        DeleteObject(ip);
    }
    SetTextColor(hdc, C_TEXT_DIM);
    SelectObject(hdc, g_fSmall);
    RECT infoTR = { infoCX - infoR, infoCY - infoR, infoCX + infoR, infoCY + infoR };
    DrawTextA(hdc, "i", -1, &infoTR, DT_SINGLELINE | DT_VCENTER | DT_CENTER);

    int dotR = 6, dotCY = TITLE_H / 2, dotGap = 20;
    int dotRightX = w - PAD - 12;
    COLORREF dots[3] = { C_MAC_MAX, C_MAC_MIN, C_MAC_CLOSE };
    for (int i = 0; i < 3; i++) {
        int cx = dotRightX - i * dotGap;
        HBRUSH db = CreateSolidBrush(dots[i]);
        HBRUSH ob = (HBRUSH)SelectObject(hdc, db);
        HPEN dp = CreatePen(PS_SOLID, 1, RGB(
            GetRValue(dots[i]) * 3 / 4,
            GetGValue(dots[i]) * 3 / 4,
            GetBValue(dots[i]) * 3 / 4));
        HPEN op = (HPEN)SelectObject(hdc, dp);
        Ellipse(hdc, cx - dotR, dotCY - dotR, cx + dotR, dotCY + dotR);
        SelectObject(hdc, ob); SelectObject(hdc, op);
        DeleteObject(db); DeleteObject(dp);
    }

    HPEN sepPen = CreatePen(PS_SOLID, 1, C_BORDER);
    HPEN oldPen = (HPEN)SelectObject(hdc, sepPen);
    MoveToEx(hdc, 0, TITLE_H, NULL);
    LineTo(hdc, w, TITLE_H);

    int inputTop = h - INPUT_H - PAD * 2;
    MoveToEx(hdc, 0, inputTop - 6, NULL);
    LineTo(hdc, w, inputTop - 6);
    SelectObject(hdc, oldPen);
    DeleteObject(sepPen);

    int chatTop = TITLE_H + 2;
    int chatBot = inputTop - 10;
    int chatW = w - PAD * 2 - SCROLLBAR_W - 4;
    int bubbleW = chatW - 20;

    HRGN clip = CreateRectRgn(0, chatTop, w, chatBot);
    SelectClipRgn(hdc, clip);

    int y = chatTop + 8 - g_scrollY;
    g_contentH = 8;

    SelectObject(hdc, g_fBody);
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        for (auto& m : g_msgs) {
            UINT rtl = HasRtl(m.text) ? (DT_RIGHT | DT_RTLREADING) : 0;

            if (m.role == R_SYS) {
                SetTextColor(hdc, C_TEXT_DIM);
                SelectObject(hdc, g_fSmall);
                int th = MeasureWrap(hdc, m.text.c_str(), chatW - 40, rtl);
                if (y + th + 16 > chatTop - 50 && y < chatBot + 50) {
                    RECT tr = { PAD + 20, y + 4, PAD + chatW - 20, y + 4 + th };
                    DrawTextW(hdc, m.text.c_str(), -1, &tr, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX | rtl);
                }
                m.measuredH = th + 16;
                SelectObject(hdc, g_fBody);
            }
            else if (m.role == R_USER) {
                int th = MeasureWrap(hdc, m.text.c_str(), bubbleW - 24, rtl);
                int bH = th + 16;
                int bW = (std::min)(bubbleW, chatW - 40);
                int bX = w - PAD - SCROLLBAR_W - 8 - bW;
                if (y + bH + MSG_PAD > chatTop - 50 && y < chatBot + 50) {
                    FillRoundRect(hdc, bX, y, bW, bH, BUBBLE_RAD, C_BG_USER);
                    SetTextColor(hdc, C_TEXT_USER);
                    RECT tr = { bX + 12, y + 8, bX + bW - 12, y + 8 + th };
                    DrawTextW(hdc, m.text.c_str(), -1, &tr, DT_WORDBREAK | DT_NOPREFIX | rtl);
                }
                m.measuredH = bH + MSG_PAD;
            }
            else {
                int th = MeasureWrap(hdc, m.text.c_str(), bubbleW - 24, rtl);
                int bH = th + 16;
                int bX = PAD + 4;
                int bW = (std::min)(bubbleW, chatW - 20);
                if (y + bH + MSG_PAD > chatTop - 50 && y < chatBot + 50) {
                    FillRoundRect(hdc, bX, y + 2, 3, bH - 4, 2, C_ACCENT);
                    SetTextColor(hdc, C_TEXT_AI);
                    RECT tr = { bX + 14, y + 8, bX + bW - 12, y + 8 + th };
                    DrawTextW(hdc, m.text.c_str(), -1, &tr, DT_WORDBREAK | DT_NOPREFIX | rtl);
                }
                m.measuredH = bH + MSG_PAD;
            }
            y += m.measuredH;
            g_contentH += m.measuredH;
        }
    }

    if (g_thinking) {
        SetTextColor(hdc, C_TEXT_DIM);
        SelectObject(hdc, g_fSmall);
        int dotX = PAD + 18;
        DWORD tick = GetTickCount();
        char dotBuf[8] = "";
        int nd = ((tick / 400) % 3) + 1;
        for (int i = 0; i < nd; i++) dotBuf[i] = '.';
        dotBuf[nd] = '\0';
        std::string think = std::string("Thinking") + dotBuf;
        RECT tr = { dotX, y + 4, dotX + 200, y + 24 };
        DrawTextA(hdc, think.c_str(), -1, &tr, DT_SINGLELINE | DT_NOPREFIX);
        g_contentH += 28;
        SelectObject(hdc, g_fBody);
        SetTimer(hw, 99, 400, NULL);
    } else {
        KillTimer(hw, 99);
    }

    SelectClipRgn(hdc, NULL);
    DeleteObject(clip);

    int chatViewH = chatBot - chatTop;
    if (g_contentH > chatViewH) {
        int trackH = chatViewH - 8;
        float ratio = (float)chatViewH / (float)g_contentH;
        int thumbH = (std::max)((int)(trackH * ratio), 20);
        int maxScroll = g_contentH - chatViewH;
        float scrollRatio = (maxScroll > 0) ? (float)g_scrollY / (float)maxScroll : 0.0f;
        int thumbY = chatTop + 4 + (int)((trackH - thumbH) * scrollRatio);
        int sbX = w - SCROLLBAR_W - 4;
        FillRoundRect(hdc, sbX, thumbY, SCROLLBAR_W, thumbH, 3, C_SCROLL_THUMB);
    }

    if (g_showBinds) {
        int panelW = 320, rowH = 42, opacityRowH = 44;
        int panelH = opacityRowH + BIND_COUNT * rowH + 62;
        int px = (w - panelW) / 2;
        int py = (chatTop + chatBot - panelH) / 2;

        FillRoundRect(hdc, px, py, panelW, panelH, 12, RGB(28, 28, 28));
        HPEN bp = CreatePen(PS_SOLID, 1, C_BORDER);
        HBRUSH nb = (HBRUSH)GetStockObject(NULL_BRUSH);
        HPEN obp2 = (HPEN)SelectObject(hdc, bp);
        HBRUSH obb2 = (HBRUSH)SelectObject(hdc, nb);
        RoundRect(hdc, px, py, px + panelW, py + panelH, 12, 12);
        SelectObject(hdc, obp2); SelectObject(hdc, obb2);
        DeleteObject(bp);

        SelectObject(hdc, g_fBold);
        SetTextColor(hdc, C_TEXT_MAIN);
        RECT hdrRc = { px + 16, py + 10, px + panelW - 16, py + 38 };
        DrawTextA(hdc, "Settings", -1, &hdrRc, DT_SINGLELINE | DT_VCENTER | DT_LEFT);

        {
            int sliderY = py + 46;
            int trackX = px + 90;
            int trackW = panelW - 90 - 54;
            int trackY = sliderY + opacityRowH / 2;
            float ratio = (float)(g_opacity - MIN_OPACITY) / (float)(MAX_OPACITY - MIN_OPACITY);
            int thumbX = trackX + (int)(ratio * trackW);

            SelectObject(hdc, g_fBody);
            SetTextColor(hdc, C_TEXT_MAIN);
            RECT olr = { px + 16, sliderY, px + 90, sliderY + opacityRowH };
            DrawTextA(hdc, "Opacity", -1, &olr, DT_SINGLELINE | DT_VCENTER | DT_LEFT);

            FillRoundRect(hdc, trackX, trackY - 2, trackW, 4, 2, RGB(55, 55, 55));
            int filledW = thumbX - trackX;
            if (filledW > 0)
                FillRoundRect(hdc, trackX, trackY - 2, filledW, 4, 2, C_ACCENT);

            int thumbR = 7;
            HBRUSH tb = CreateSolidBrush(RGB(255, 255, 255));
            HBRUSH otb = (HBRUSH)SelectObject(hdc, tb);
            HPEN tp = CreatePen(PS_SOLID, 1, RGB(200, 200, 200));
            HPEN otp = (HPEN)SelectObject(hdc, tp);
            Ellipse(hdc, thumbX - thumbR, trackY - thumbR, thumbX + thumbR, trackY + thumbR);
            SelectObject(hdc, otb); SelectObject(hdc, otp);
            DeleteObject(tb); DeleteObject(tp);

            int pct = (g_opacity * 100 + 127) / 255;
            char pctStr[8];
            wsprintfA(pctStr, "%d%%", pct);
            SelectObject(hdc, g_fSmall);
            SetTextColor(hdc, C_TEXT_DIM);
            RECT pr = { trackX + trackW + 8, sliderY, px + panelW - 8, sliderY + opacityRowH };
            DrawTextA(hdc, pctStr, -1, &pr, DT_SINGLELINE | DT_VCENTER | DT_LEFT);
        }

        {
            int sepY = py + 46 + opacityRowH;
            HPEN sp2 = CreatePen(PS_SOLID, 1, C_BORDER);
            HPEN osp2 = (HPEN)SelectObject(hdc, sp2);
            MoveToEx(hdc, px + 16, sepY, NULL);
            LineTo(hdc, px + panelW - 16, sepY);
            SelectObject(hdc, osp2);
            DeleteObject(sp2);
        }

        int ry = py + 46 + opacityRowH + 8;
        for (int i = 0; i < BIND_COUNT; i++) {
            bool listening = (g_listenIdx == i);
            if (i > 0) {
                HPEN sp = CreatePen(PS_SOLID, 1, C_BORDER);
                HPEN osp = (HPEN)SelectObject(hdc, sp);
                MoveToEx(hdc, px + 16, ry - 1, NULL);
                LineTo(hdc, px + panelW - 16, ry - 1);
                SelectObject(hdc, osp);
                DeleteObject(sp);
            }
            SelectObject(hdc, g_fBody);
            SetTextColor(hdc, C_TEXT_MAIN);
            RECT lr = { px + 16, ry, px + 160, ry + rowH };
            DrawTextA(hdc, g_binds[i].label, -1, &lr, DT_SINGLELINE | DT_VCENTER | DT_LEFT);

            std::string ks = listening ? "Press key..." : BindStr(g_binds[i].mod, g_binds[i].vk);
            COLORREF chipBg = listening ? C_ACCENT : RGB(55, 55, 55);
            int chipW = (int)ks.size() * 8 + 20;
            if (chipW < 60) chipW = 60;
            int chipX = px + panelW - 16 - chipW;
            int chipY = ry + (rowH - 24) / 2;
            FillRoundRect(hdc, chipX, chipY, chipW, 24, 6, chipBg);
            SelectObject(hdc, g_fSmall);
            SetTextColor(hdc, RGB(255, 255, 255));
            RECT cr = { chipX, chipY, chipX + chipW, chipY + 24 };
            DrawTextA(hdc, ks.c_str(), -1, &cr, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            ry += rowH;
        }
    }

    FillRoundRect(hdc, PAD, inputTop, w - PAD * 2, INPUT_H, 22, C_BG_INPUT);

    HPEN bdPen = CreatePen(PS_SOLID, 1, C_BG_INPUT_BD);
    HBRUSH nullBr = (HBRUSH)GetStockObject(NULL_BRUSH);
    HPEN obp = (HPEN)SelectObject(hdc, bdPen);
    HBRUSH obb = (HBRUSH)SelectObject(hdc, nullBr);
    RoundRect(hdc, PAD, inputTop, w - PAD, inputTop + INPUT_H, 22, 22);
    SelectObject(hdc, obp);
    SelectObject(hdc, obb);
    DeleteObject(bdPen);

    int scanSz = INPUT_H - 16;
    int scanX = PAD + 8;
    int scanY = inputTop + 8;
    {
        FillRoundRect(hdc, scanX, scanY, scanSz, scanSz, scanSz / 2, C_SCAN_BG);
        SetTextColor(hdc, RGB(255, 255, 255));
        SelectObject(hdc, g_fBody);
        RECT iconRc = { scanX, scanY, scanX + scanSz, scanY + scanSz };
        DrawTextW(hdc, L"\x2316", -1, &iconRc, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    }

    {
        int editL = scanX + scanSz + 8;
        int editR = w - PAD - 38 - 4;
        int editY = inputTop + 4;
        int editH = INPUT_H - 8;
        SelectObject(hdc, g_fBody);
        if (g_inputBuf.empty()) {
            SetTextColor(hdc, C_TEXT_DIM);
            RECT pr = { editL, editY, editR, editY + editH };
            DrawTextA(hdc, "Message ChatGPT...", -1, &pr, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
        } else {
            SetTextColor(hdc, C_TEXT_MAIN);
            RECT tr = { editL, editY, editR, editY + editH };
            DrawTextW(hdc, g_inputBuf.c_str(), -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
        }
        if (g_vis && g_cursorOn) {
            SIZE sz = {};
            std::wstring before = g_inputBuf.substr(0, g_inputPos);
            GetTextExtentPoint32W(hdc, before.c_str(), (int)before.size(), &sz);
            int cx = editL + sz.cx;
            int cy1 = editY + 6, cy2 = editY + editH - 6;
            HPEN cp = CreatePen(PS_SOLID, 1, C_TEXT_MAIN);
            HPEN ocp = (HPEN)SelectObject(hdc, cp);
            MoveToEx(hdc, cx, cy1, NULL);
            LineTo(hdc, cx, cy2);
            SelectObject(hdc, ocp);
            DeleteObject(cp);
        }
    }

    bool hasText = !g_inputBuf.empty();
    COLORREF sendClr = hasText ? C_BTN_SEND_ACT : C_BTN_SEND;
    int sendX = w - PAD - 38;
    int sendY = inputTop + 8;
    int sendSz = INPUT_H - 16;
    FillRoundRect(hdc, sendX, sendY, sendSz, sendSz, sendSz / 2, sendClr);
    SetTextColor(hdc, RGB(255, 255, 255));
    SelectObject(hdc, g_fBody);
    RECT arrowRc = { sendX, sendY, sendX + sendSz, sendY + sendSz };
    DrawTextW(hdc, L"\x2191", -1, &arrowRc, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
}

static LRESULT CALLBACK LLKeyboardProc(int nCode, WPARAM wp, LPARAM lp) {
    if (nCode != HC_ACTION)
        return CallNextHookEx(g_hookKb, nCode, wp, lp);

    KBDLLHOOKSTRUCT* kb = (KBDLLHOOKSTRUCT*)lp;
    if (wp != WM_KEYDOWN && wp != WM_SYSKEYDOWN)
        return CallNextHookEx(g_hookKb, nCode, wp, lp);

    UINT vk = kb->vkCode;
    bool ctrl  = GetAsyncKeyState(VK_CONTROL) & 0x8000;
    bool shift = GetAsyncKeyState(VK_SHIFT) & 0x8000;
    bool alt   = GetAsyncKeyState(VK_MENU) & 0x8000;

    UINT hhMod = 0;
    if (ctrl)  hhMod |= MOD_CONTROL;
    if (shift) hhMod |= MOD_SHIFT;
    if (alt)   hhMod |= MOD_ALT;
    for (int i = 0; i < BIND_COUNT; i++) {
        if (g_binds[i].vk == vk && g_binds[i].mod == hhMod) {
            if (g_binds[i].id == TIH_HOTKEY_ID) ToggleOverlay();
            else if (g_binds[i].id == TIH_SCAN_ID) { if (!g_thinking) DoScan(); }
            else PostMessage(g_hWnd, WM_HOTKEY, g_binds[i].id, 0);
            return 1;
        }
    }

    if (g_showBinds && g_listenIdx >= 0) {
        if (vk == VK_CONTROL || vk == VK_SHIFT || vk == VK_MENU ||
            vk == VK_LCONTROL || vk == VK_RCONTROL ||
            vk == VK_LSHIFT || vk == VK_RSHIFT ||
            vk == VK_LMENU || vk == VK_RMENU)
            return CallNextHookEx(g_hookKb, nCode, wp, lp);
        if (vk == VK_ESCAPE) {
            g_listenIdx = -1;
            InvalidateRect(g_hWnd, NULL, TRUE);
            return 1;
        }
        g_binds[g_listenIdx].mod = hhMod;
        g_binds[g_listenIdx].vk  = vk;
        g_listenIdx = -1;
        SaveKeybinds();
        InvalidateRect(g_hWnd, NULL, TRUE);
        return 1;
    }

    if (g_showBinds) return 1;
    if (!g_vis) return CallNextHookEx(g_hookKb, nCode, wp, lp);

    if (vk == VK_CONTROL || vk == VK_SHIFT || vk == VK_MENU ||
        vk == VK_LCONTROL || vk == VK_RCONTROL ||
        vk == VK_LSHIFT || vk == VK_RSHIFT ||
        vk == VK_LMENU || vk == VK_RMENU ||
        vk == VK_CAPITAL || vk == VK_NUMLOCK || vk == VK_SCROLL ||
        vk == VK_LWIN || vk == VK_RWIN)
        return CallNextHookEx(g_hookKb, nCode, wp, lp);

    if (vk == VK_RETURN && !shift) {
        if (!g_inputBuf.empty() && !g_thinking)
            PostMessage(g_hWnd, TIH_WM_SEND, 0, 0);
        return 1;
    }
    if (vk == VK_BACK) {
        if (g_inputPos > 0 && !g_inputBuf.empty()) {
            g_inputBuf.erase(g_inputPos - 1, 1);
            g_inputPos--;
            InvalidateRect(g_hWnd, NULL, TRUE);
        }
        return 1;
    }
    if (vk == VK_DELETE) {
        if (g_inputPos < (int)g_inputBuf.size()) {
            g_inputBuf.erase(g_inputPos, 1);
            InvalidateRect(g_hWnd, NULL, TRUE);
        }
        return 1;
    }
    if (vk == VK_LEFT)  { if (g_inputPos > 0) { g_inputPos--; InvalidateRect(g_hWnd, NULL, TRUE); } return 1; }
    if (vk == VK_RIGHT) { if (g_inputPos < (int)g_inputBuf.size()) { g_inputPos++; InvalidateRect(g_hWnd, NULL, TRUE); } return 1; }
    if (vk == VK_HOME && !ctrl)  { g_inputPos = 0; InvalidateRect(g_hWnd, NULL, TRUE); return 1; }
    if (vk == VK_END && !ctrl && !shift) { g_inputPos = (int)g_inputBuf.size(); InvalidateRect(g_hWnd, NULL, TRUE); return 1; }

    if (ctrl && vk == 'V') {
        PasteFromHistory();
        return 1;
    }
    if (ctrl && vk == 'A') { g_inputBuf.clear(); g_inputPos = 0; InvalidateRect(g_hWnd, NULL, TRUE); return 1; }

    if (ctrl || alt) return CallNextHookEx(g_hookKb, nCode, wp, lp);

    {
        BYTE keyState[256] = {};
        keyState[VK_SHIFT]     = shift ? 0x80 : 0;
        keyState[VK_LSHIFT]    = (GetAsyncKeyState(VK_LSHIFT) & 0x8000) ? 0x80 : 0;
        keyState[VK_RSHIFT]    = (GetAsyncKeyState(VK_RSHIFT) & 0x8000) ? 0x80 : 0;
        keyState[VK_CONTROL]   = ctrl ? 0x80 : 0;
        keyState[VK_LCONTROL]  = (GetAsyncKeyState(VK_LCONTROL) & 0x8000) ? 0x80 : 0;
        keyState[VK_RCONTROL]  = (GetAsyncKeyState(VK_RCONTROL) & 0x8000) ? 0x80 : 0;
        keyState[VK_MENU]      = alt ? 0x80 : 0;
        keyState[VK_LMENU]     = (GetAsyncKeyState(VK_LMENU) & 0x8000) ? 0x80 : 0;
        keyState[VK_RMENU]     = (GetAsyncKeyState(VK_RMENU) & 0x8000) ? 0x80 : 0;
        keyState[VK_CAPITAL]   = GetKeyState(VK_CAPITAL) & 1;
        keyState[VK_NUMLOCK]   = GetKeyState(VK_NUMLOCK) & 1;
        keyState[vk]           = 0x80;

        HWND fg = GetForegroundWindow();
        DWORD tid = GetWindowThreadProcessId(fg, NULL);
        HKL layout = GetKeyboardLayout(tid);

        wchar_t buf[4] = {};
        int result = ToUnicodeEx(vk, kb->scanCode, keyState, buf, 4, 0, layout);
        if (result > 0) {
            for (int i = 0; i < result; i++) {
                if (buf[i] >= 0x20) {
                    g_inputBuf.insert(g_inputPos, 1, buf[i]);
                    g_inputPos++;
                }
            }
            InvalidateRect(g_hWnd, NULL, TRUE);
            return 1;
        }
    }

    return 1;
}

static void InstallKeyHook() {
    if (!g_hookKb)
        g_hookKb = SetWindowsHookExA(WH_KEYBOARD_LL, LLKeyboardProc, GetModuleHandle(NULL), 0);
}

static void RemoveKeyHook() {
    if (g_hookKb) { UnhookWindowsHookEx(g_hookKb); g_hookKb = NULL; }
}

// --selftest: assert the environment properties the bypass depends on so every
// result is reproducible per Windows build rather than assumed.
int RunSelfTest(HWND hw) {
    int fails = 0;
    char exePath[MAX_PATH] = {};
    GetModuleFileNameA(NULL, exePath, MAX_PATH);
    char* sl = strrchr(exePath, 0x5C);
    if (sl) *sl = 0;
    char logPath[MAX_PATH];
    wsprintfA(logPath, "%s%cselftest.log", exePath, 0x5C);
    FILE* out = NULL;
    fopen_s(&out, logPath, "w");
    if (!out) return 1;
    DWORD vol = 0;
    char root[4] = { 0x43, 0x3A, 0x5C, 0 };
    bool gotVol = GetVolumeInformationA(root, NULL, 0, &vol, NULL, NULL, NULL, 0) != 0;
    fprintf(out, "volume serial readable: %s (0x%08X)\n", gotVol ? "yes" : "no", vol);
    MakeVisible();
    bool stole = GetForegroundWindow() == hw;
    fprintf(out, "foreground == overlay while visible: %s\n", stole ? "YES (bad)" : "no (good)");
    if (stole) fails++;
    bool noact = (GetWindowLongW(hw, GWL_EXSTYLE) & WS_EX_NOACTIVATE) != 0;
    fprintf(out, "WS_EX_NOACTIVATE present: %s\n", noact ? "yes" : "NO (bad)");
    if (!noact) fails++;
    DWORD aff = 0;
    bool gotAff = pGetWDA && pGetWDA(hw, &aff);
    fprintf(out, "display affinity: 0x%X %s\n", aff, (gotAff && aff == WDA_EXCLUDEFROMCAPTURE) ? "(excluded, good)" : "(NOT excluded)");
    if (!(gotAff && aff == WDA_EXCLUDEFROMCAPTURE)) fails++;
    std::string shot = CaptureScreen();
    fprintf(out, "capture while visible: %s\n", shot.empty() ? "FAILED" : "ok");
    if (shot.empty()) fails++;
    fprintf(out, "capture fade skipped (compositor passthrough): %s\n", ExcludeIsPassthrough() ? "yes (good)" : "no");
    fprintf(out, "watcher copy present: %s\n", g_watchPath.empty() ? "NO (bad)" : "yes (good)");
    if (g_watchPath.empty()) fails++;
    fprintf(out, "\n%d check(s) failed\n", fails);
    fclose(out);
    return fails;
}

static bool g_drag = false;
static POINT g_dragPt = {};

// LockDownBrowser registers a clipboard format listener and empties the
// clipboard on every update, so a bare GetClipboardData on Ctrl+V usually races
// and loses. Snapshot whenever the clipboard changes and paste from history.
static std::vector<std::wstring> g_clipHist;
static const size_t CLIP_HIST_MAX = 10;

static void RememberClipboard(HWND hw) {
    if (!OpenClipboard(hw)) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t* txt = (const wchar_t*)GlobalLock(h);
        if (txt) {
            std::wstring s;
            for (const wchar_t* p = txt; *p; p++)
                if (*p >= 0x20 && *p != 0x7F) s += *p;
            GlobalUnlock(h);
            if (!s.empty() && (g_clipHist.empty() || g_clipHist.front() != s)) {
                g_clipHist.insert(g_clipHist.begin(), s);
                if (g_clipHist.size() > CLIP_HIST_MAX) g_clipHist.pop_back();
            }
        }
    }
    CloseClipboard();
}

static bool PasteFromHistory() {
    std::wstring got;
    if (OpenClipboard(g_hWnd)) {
        HANDLE h = GetClipboardData(CF_UNICODETEXT);
        if (h) {
            const wchar_t* txt = (const wchar_t*)GlobalLock(h);
            if (txt) {
                for (const wchar_t* p = txt; *p; p++)
                    if (*p >= 0x20 && *p != 0x7F) got += *p;
                GlobalUnlock(h);
            }
        }
        CloseClipboard();
    }
    if (got.empty() && !g_clipHist.empty()) got = g_clipHist.front();
    if (got.empty()) return false;
    g_inputBuf.insert(g_inputPos, got);
    g_inputPos += (int)got.size();
    InvalidateRect(g_hWnd, NULL, TRUE);
    return true;
}

static void DoScan() {
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        std::wstring prompt = g_inputBuf.empty()
            ? L"What questions are shown on screen? Answer them."
            : g_inputBuf;
        g_msgs.push_back({ R_USER, L"[Scan] " + prompt, 0 });
        g_inputBuf.clear();
        g_inputPos = 0;
    }
    std::string jpeg = CaptureScreen();
    if (jpeg.empty()) {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_msgs.push_back({ R_AI, L"Screen capture failed.", 0 });
        InvalidateRect(g_hWnd, NULL, TRUE);
        return;
    }
    AutoScrollToBottom();
    SendToAI(jpeg);
}

static void AutoScrollToBottom() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int inputTop = rc.bottom - INPUT_H - PAD * 2;
    int chatViewH = inputTop - 10 - TITLE_H - 2;
    if (g_contentH > chatViewH)
        g_scrollY = g_contentH - chatViewH + 40;
    else
        g_scrollY = 0;
}

// Corner panic: park the cursor top-left and double-tap the left button. Polled
// via GetAsyncKeyState, so it needs no focus, no hook and no keypass-though.
static const int CORNER_PX = 3;
static DWORD g_cornerLastTap = 0;

static void CheckCornerPanic() {
    POINT p;
    if (!GetCursorPos(&p)) return;
    // Low bit of GetAsyncKeyState latches "pressed since last poll", so a tap
    // shorter than the timer interval is still seen.
    if (!(GetAsyncKeyState(VK_LBUTTON) & 0x0001)) return;
    if (p.x > CORNER_PX || p.y > CORNER_PX) return;

    DWORD now = GetTickCount();
    if (now - g_cornerLastTap < 700) {
        g_cornerLastTap = 0;
        ShowOverlay();
    } else {
        g_cornerLastTap = now;
    }
}

static LRESULT CALLBACK WndProc(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {

    case WM_CREATE: {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hw, 20, &dark, sizeof(dark));
        // 40 ms poll: a 120 ms interval merged both halves of a fast double-tap
        // into one sample and the corner panic never fired. Blink gets its own,
        // slower, timer.
        SetTimer(hw, 101, 40, NULL);
        SetTimer(hw, 102, 530, NULL);
        AddClipboardFormatListener(hw);
        return 0;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hw, &ps);
        RECT rc;
        GetClientRect(hw, &rc);
        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        SelectObject(mem, bmp);
        Paint(hw, mem);
        BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hw, &ps);
        return 0;
    }

    case WM_TIMER:
        if (wp == 99 && g_thinking)
            InvalidateRect(hw, NULL, TRUE);
        if (wp == 100) {
            ApplyAffinity(hw);
            if (g_vis) {
                if (!IsWindowVisible(hw))
                    ShowWindow(hw, SW_SHOWNOACTIVATE);
                SetWindowPos(hw, HWND_TOPMOST, 0, 0, 0, 0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
        }
        if (wp == 101) CheckCornerPanic();
        if (wp == 102) {
            g_cursorOn = !g_cursorOn;
            if (g_vis) InvalidateRect(hw, NULL, TRUE);
        }
        return 0;

    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        g_scrollY -= delta / 2;
        if (g_scrollY < 0) g_scrollY = 0;
        RECT rc;
        GetClientRect(hw, &rc);
        int inputTop = rc.bottom - INPUT_H - PAD * 2;
        int chatViewH = inputTop - 10 - TITLE_H - 2;
        int maxScroll = g_contentH - chatViewH;
        if (maxScroll < 0) maxScroll = 0;
        if (g_scrollY > maxScroll) g_scrollY = maxScroll;
        InvalidateRect(hw, NULL, TRUE);
        return 0;
    }

    case WM_LBUTTONDOWN: {
        int x = LOWORD(lp), y = HIWORD(lp);
        RECT rc;
        GetClientRect(hw, &rc);

        {
            bool nearRight = (x > rc.right - 6);
            bool nearBottom = (y > rc.bottom - 6);
            if (nearRight || nearBottom) {
                g_resizing = true;
                g_resizeEdge = (nearRight ? 1 : 0) | (nearBottom ? 2 : 0);
                POINT pt;
                GetCursorPos(&pt);
                g_resizeStart = pt;
                g_resizeStartW = g_width;
                g_resizeStartH = g_height;
                SetCapture(hw);
                return 0;
            }
        }

        int inputTop = rc.bottom - INPUT_H - PAD * 2;

        int dotRightX = rc.right - PAD - 12, dotGap = 20, dotHitR = 10;
        for (int i = 0; i < 3; i++) {
            int cx = dotRightX - i * dotGap;
            int cy = TITLE_H / 2;
            int dx = x - cx, dy = y - cy;
            if (dx * dx + dy * dy <= dotHitR * dotHitR) {
                if (i >= 1) MakeInvisible();
                return 0;
            }
        }

        {
            int infoCX = PAD + 90, infoCY = TITLE_H / 2, infoHitR = 12;
            int dx = x - infoCX, dy = y - infoCY;
            if (dx * dx + dy * dy <= infoHitR * infoHitR) {
                g_showBinds = !g_showBinds;
                g_listenIdx = -1;
                if (g_showBinds) UnregisterAllHotkeys();
                else RegisterAllHotkeys();
                InvalidateRect(hw, NULL, TRUE);
                return 0;
            }
        }

        if (g_showBinds) {
            int chatTop = TITLE_H + 2;
            int chatBot = inputTop - 10;
            int panelW = 320, rowH = 42, opacityRowH = 44;
            int panelH = opacityRowH + BIND_COUNT * rowH + 62;
            int px = (rc.right - panelW) / 2;
            int py = (chatTop + chatBot - panelH) / 2;

            int sliderY = py + 46;
            int trackX = px + 90;
            int trackW = panelW - 90 - 54;
            if (y >= sliderY && y < sliderY + opacityRowH &&
                x >= trackX - 10 && x <= trackX + trackW + 10) {
                g_opacityDrag = true;
                float r = (float)(x - trackX) / (float)trackW;
                if (r < 0) r = 0; if (r > 1) r = 1;
                g_opacity = MIN_OPACITY + (int)(r * (MAX_OPACITY - MIN_OPACITY));
                SetLayeredWindowAttributes(g_hWnd, 0, (BYTE)g_opacity, LWA_ALPHA);
                InvalidateRect(hw, NULL, TRUE);
                SetCapture(hw);
                return 0;
            }

            int keybindTop = py + 46 + opacityRowH + 8;
            if (x >= px && x <= px + panelW && y >= keybindTop && y <= py + panelH) {
                int idx = (y - keybindTop) / rowH;
                if (idx >= 0 && idx < BIND_COUNT) {
                    g_listenIdx = idx;
                    InvalidateRect(hw, NULL, TRUE);
                }
                return 0;
            }

            if (x < px || x > px + panelW || y < py || y > py + panelH) {
                g_showBinds = false;
                g_listenIdx = -1;
                RegisterAllHotkeys();
                InvalidateRect(hw, NULL, TRUE);
                return 0;
            }
            return 0;
        }

        int scanSz = INPUT_H - 16;
        int scanBX = PAD + 8, scanBY = inputTop + 8;
        if (x >= scanBX && x <= scanBX + scanSz &&
            y >= scanBY && y <= scanBY + scanSz && !g_thinking) {
            DoScan();
            return 0;
        }

        int sendX = rc.right - PAD - 38;
        if (y >= inputTop + 8 && y <= inputTop + INPUT_H - 8 &&
            x >= sendX && x <= sendX + INPUT_H - 16 && !g_thinking) {
            if (!g_inputBuf.empty()) {
                { std::lock_guard<std::mutex> lk(g_mtx); g_msgs.push_back({ R_USER, g_inputBuf, 0 }); }
                g_inputBuf.clear(); g_inputPos = 0;
                AutoScrollToBottom();
                SendToAI();
            }
            return 0;
        }

        if (y < TITLE_H && x < rc.right - PAD - 12 - 2 * 20 - 14) {
            g_drag = true;
            g_dragPt = { x, y };
            SetCapture(hw);
        }
        return 0;
    }

    case WM_MOUSEMOVE:
        if (g_opacityDrag) {
            RECT rc2;
            GetClientRect(hw, &rc2);
            int panelW2 = 320;
            int px2 = (rc2.right - panelW2) / 2;
            int trackX2 = px2 + 90;
            int trackW2 = panelW2 - 90 - 54;
            int mx = LOWORD(lp);
            float r = (float)(mx - trackX2) / (float)trackW2;
            if (r < 0) r = 0; if (r > 1) r = 1;
            g_opacity = MIN_OPACITY + (int)(r * (MAX_OPACITY - MIN_OPACITY));
            SetLayeredWindowAttributes(g_hWnd, 0, (BYTE)g_opacity, LWA_ALPHA);
            InvalidateRect(hw, NULL, TRUE);
            return 0;
        }
        if (g_resizing) {
            POINT pt;
            GetCursorPos(&pt);
            int dx = pt.x - g_resizeStart.x;
            int dy = pt.y - g_resizeStart.y;
            int newW = g_resizeStartW;
            int newH = g_resizeStartH;
            if (g_resizeEdge & 1) newW = (std::max)(MIN_WIDTH, g_resizeStartW + dx);
            if (g_resizeEdge & 2) newH = (std::max)(MIN_HEIGHT, g_resizeStartH + dy);
            g_width = newW;
            g_height = newH;
            SetWindowPos(hw, NULL, 0, 0, newW, newH, SWP_NOMOVE | SWP_NOZORDER);
            return 0;
        }
        if (g_drag) {
            POINT pt;
            GetCursorPos(&pt);
            SetWindowPos(hw, NULL, pt.x - g_dragPt.x, pt.y - g_dragPt.y,
                0, 0, SWP_NOSIZE | SWP_NOZORDER);
            return 0;
        }
        {
            int mx = LOWORD(lp), my = HIWORD(lp);
            RECT rc2;
            GetClientRect(hw, &rc2);
            bool nearR = (mx > rc2.right - 6 && my > TITLE_H);
            bool nearB = (my > rc2.bottom - 6);
            if (nearR && nearB) SetCursor(LoadCursor(NULL, IDC_SIZENWSE));
            else if (nearR)     SetCursor(LoadCursor(NULL, IDC_SIZEWE));
            else if (nearB)     SetCursor(LoadCursor(NULL, IDC_SIZENS));
            else                SetCursor(LoadCursor(NULL, IDC_ARROW));
        }
        return 0;

    case WM_LBUTTONUP:
        if (g_opacityDrag) {
            g_opacityDrag = false;
            ReleaseCapture();
            SaveWindowSettings();
            return 0;
        }
        if (g_resizing) {
            g_resizing = false;
            g_resizeEdge = 0;
            ReleaseCapture();
            SaveWindowSettings();
            return 0;
        }
        if (g_drag) { g_drag = false; ReleaseCapture(); }
        return 0;

    case TIH_WM_SEND: {
        std::wstring text;
        { std::lock_guard<std::mutex> lk(g_mtx);
          text = g_inputBuf;
          g_msgs.push_back({ R_USER, text, 0 });
          g_inputBuf.clear(); g_inputPos = 0;
        }
        AutoScrollToBottom();
        SendToAI();
        InvalidateRect(hw, NULL, TRUE);
        return 0;
    }

    case WM_HOTKEY:
        if (wp == TIH_HOTKEY_ID) ToggleOverlay();
        if (wp == TIH_SCAN_ID) { ShowOverlay(); if (!g_thinking) DoScan(); }
        if (wp == TIH_KILL_ID) {
            // Hook stays installed until the process dies; removing it here
            // racing with ExitProcess only ever lost the cleanup.
            StopWatcher();
            UnregisterAllHotkeys();
            ExitProcess(0);
        }
        if (wp == TIH_NUKE_ID) {
            RemoveKeyHook();
            UnregisterAllHotkeys();

            char exePath[MAX_PATH] = {};
            GetModuleFileNameA(NULL, exePath, MAX_PATH);
            std::string dir(exePath);
            auto sl = dir.find_last_of("\\/");
            std::string folder = (sl != std::string::npos) ? dir.substr(0, sl) : dir;
            std::string ini = folder + "\\config.ini";

            // cmd only: powershell.exe on a command line is a giveaway, and it
            // takes ~600 ms to spin up. fsutil zeroes the real bytes in place
            // (a rename-then-delete would leave the originals in the freed
            // cluster), three passes so a recovering tool sees no MZ header.
            StopWatcher();

            std::string files[2] = { std::string(exePath), ini };
            std::string cmd = "cmd /c ping -n 3 127.0.0.1 >nul";
            for (int i = 0; i < 2; i++) {
                WIN32_FILE_ATTRIBUTE_DATA fa = {};
                if (!GetFileAttributesExA(files[i].c_str(), GetFileExInfoStandard, &fa))
                    continue;
                std::string len = std::to_string(
                    ((unsigned long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow);
                for (int pass = 0; pass < 3; pass++)
                    cmd += " & fsutil file setzerodata offset=0 length=" + len +
                           " " + Quoted(files[i]);
                char rnd[16];
                wsprintfA(rnd, "%X%X", GetTickCount() ^ (DWORD)i, GetSeed());
                std::string dead = folder + "\\" + rnd + ".tmp";
                cmd += " & move /y " + Quoted(files[i]) + " " + Quoted(dead);
            }
            cmd += " & rd /s /q " + Quoted(folder);
            SpawnShort(cmd, NULL);
            SecureZeroMemory(exePath, sizeof(exePath));
            ExitProcess(0);
        }
        return 0;

    case TIH_WM_AI_CHUNK: {
        std::lock_guard<std::mutex> lk(g_mtx);
        if (!g_streamActive) {
            g_thinking = false;
            g_streamActive = true;
            g_msgs.push_back({ R_AI, g_pendReply, 0 });
        } else if (!g_msgs.empty() && g_msgs.back().role == R_AI) {
            g_msgs.back().text = g_pendReply;
        }
        AutoScrollToBottom();
        InvalidateRect(hw, NULL, TRUE);
        return 0;
    }

    case TIH_WM_AI_DONE: {
        std::lock_guard<std::mutex> lk(g_mtx);
        if (g_streamActive) {
            if (!g_msgs.empty() && g_msgs.back().role == R_AI)
                g_msgs.back().text = g_pendReply;
        } else {
            g_msgs.push_back({ R_AI, g_pendReply, 0 });
        }
        g_pendReply.clear();
        g_thinking = false;
        g_streamActive = false;
        AutoScrollToBottom();
        InvalidateRect(hw, NULL, TRUE);
        return 0;
    }

    case WM_SIZE:
        InvalidateRect(hw, NULL, TRUE);
        return 0;

    case WM_SETCURSOR: {
        if (LOWORD(lp) == HTCLIENT) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(hw, &pt);
            RECT rc2;
            GetClientRect(hw, &rc2);
            bool nR = (pt.x > rc2.right - 6 && pt.y > TITLE_H);
            bool nB = (pt.y > rc2.bottom - 6);
            if (nR && nB) { SetCursor(LoadCursor(NULL, IDC_SIZENWSE)); return TRUE; }
            if (nR)       { SetCursor(LoadCursor(NULL, IDC_SIZEWE));   return TRUE; }
            if (nB)       { SetCursor(LoadCursor(NULL, IDC_SIZENS));   return TRUE; }
        }
        return DefWindowProc(hw, msg, wp, lp);
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_CLIPBOARDUPDATE:
        RememberClipboard(hw);
        return 0;

    case WM_WINDOWPOSCHANGING: {
        WINDOWPOS* pos = (WINDOWPOS*)lp;
        if (pos->flags & SWP_HIDEWINDOW)
            pos->flags &= ~SWP_HIDEWINDOW;
        return 0;
    }

    case WM_CLOSE:
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hw, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int) {
    bool selfTest = strstr(GetCommandLineA(), "--selftest") != NULL;
    if (strstr(GetCommandLineA(), "--watch ") != NULL) return RunWatcherMode();

    FILE* console = NULL;
    if (selfTest) {
        AllocConsole();
        freopen_s(&console, "CONOUT$", "w", stdout);
    }

    // Per-monitor v2: without it the overlay blurs and hit-testing drifts on
    // scaled displays.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    Gdiplus::GdiplusStartupInput gsi;
    ULONG_PTR gdipTok;
    Gdiplus::GdiplusStartup(&gdipTok, &gsi, NULL);

    LoadCfg();

    g_brBg    = CreateSolidBrush(C_BG_MAIN);
    g_brInput = CreateSolidBrush(C_BG_INPUT);

    g_fBody  = CreateFontA(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0,
        DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
    g_fBold  = CreateFontA(-16, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0,
        DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
    g_fSmall = CreateFontA(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0,
        DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
    g_fLabel = CreateFontA(-11, 0, 0, 0, FW_NORMAL, 0, 0, 0,
        DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");

    std::string cls = MakeClassName();

    WNDCLASSEXA wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = 0;
    wc.lpfnWndProc   = WndProc;
    wc.cbClsExtra    = 0;
    wc.cbWndExtra    = 0;
    wc.hInstance     = hInst;
    wc.hIcon         = NULL;
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = g_brBg;
    wc.lpszMenuName  = NULL;
    wc.lpszClassName = cls.c_str();
    wc.hIconSm       = NULL;
    RegisterClassExA(&wc);

    int sx = GetSystemMetrics(SM_CXSCREEN);
    int sy = GetSystemMetrics(SM_CYSCREEN);

    g_hWnd = CreateWindowExA(
        WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE,
        cls.c_str(), "",
        WS_POPUP,
        sx - g_width - 20, (sy - g_height) / 2,
        g_width, g_height,
        NULL, NULL, hInst, NULL);

    SetLayeredWindowAttributes(g_hWnd, 0, 0, LWA_ALPHA);
    ShowWindow(g_hWnd, SW_SHOWNOACTIVATE);
    ApplyAffinity(g_hWnd);
    InstallKeyHook();

    SetTimer(g_hWnd, 100, 3000, NULL);

    RegisterAllHotkeys();

    g_vis = false;

    SpawnWatcher();

    MSG msg;
    if (selfTest) {
        int fails = RunSelfTest(g_hWnd);
        if (console) fflush(stdout);
        Sleep(400);
        StopWatcher();
        return fails;
    }

    while (GetMessageA(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    StopWatcher();

    RemoveKeyHook();
    UnregisterAllHotkeys();
    DeleteObject(g_brBg);
    DeleteObject(g_brInput);
    DeleteObject(g_fBody);
    DeleteObject(g_fBold);
    DeleteObject(g_fSmall);
    DeleteObject(g_fLabel);
    UnregisterClassA(cls.c_str(), hInst);
    Gdiplus::GdiplusShutdown(gdipTok);
    return 0;
}
