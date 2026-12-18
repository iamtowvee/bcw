#define _WIN32_WINNT 0x0601
#define _CRT_SECURE_NO_WARNINGS
#include "sys.h"
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void sys_com_init(void)   { CoInitialize(NULL); }
void sys_com_uninit(void) { CoUninitialize(); }
void sys_sleep_ms(int ms) { Sleep((DWORD)ms); }

void sys_gen_uuid(char out[SYS_UUID_LEN]) {
    GUID g;
    CoCreateGuid(&g);
    snprintf(out, SYS_UUID_LEN,
             "%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             (unsigned long)g.Data1, g.Data2, g.Data3,
             g.Data4[0], g.Data4[1],
             g.Data4[2], g.Data4[3], g.Data4[4],
             g.Data4[5], g.Data4[6], g.Data4[7]);
}

static HWND g_msgwnd;

// ---------- Буфер обмена ----------
static bool g_ignore_next_clipboard = false;

void sys_clipboard_ignore_next(void) {
    g_ignore_next_clipboard = true;
}

static char *wide_to_utf8(const wchar_t *w) {
    if (!w) return NULL;
    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (len <= 0) return NULL;
    char *out = (char*)malloc(len);
    if (!out) return NULL;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out, len, NULL, NULL);
    return out;
}

static bool open_clipboard_retry(void) {
    for (int i = 0; i < 20; i++) {
        if (OpenClipboard(NULL)) return true;
        Sleep(5);
    }
    return false;
}

char *sys_clipboard_get_text(void) {
    char *result = NULL;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return NULL;
    if (!open_clipboard_retry()) return NULL;

    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        wchar_t *w = (wchar_t*)GlobalLock(h);
        if (w) {
            result = wide_to_utf8(w);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return result;
}

bool sys_clipboard_set_text(const char *text) {
    if (!text) return false;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    if (wlen <= 0) return false;

    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, wlen * sizeof(wchar_t));
    if (!h) return false;
    wchar_t *w = (wchar_t*)GlobalLock(h);
    if (!w) { GlobalFree(h); return false; }
    MultiByteToWideChar(CP_UTF8, 0, text, -1, w, wlen);
    GlobalUnlock(h);

    bool ok = false;
    if (open_clipboard_retry()) {
        EmptyClipboard();
        if (SetClipboardData(CF_UNICODETEXT, h)) {
            g_ignore_next_clipboard = true;
            if (g_msgwnd) SetTimer(g_msgwnd, 1, 200, NULL);
            ok = true;
            h = NULL;
        }
        CloseClipboard();
    }
    if (h) GlobalFree(h);
    return ok;
}

// ---------- Картинки (CF_DIB) ----------
bool sys_clipboard_has_image(void) {
    return IsClipboardFormatAvailable(CF_DIB) != 0;
}

unsigned char *sys_clipboard_get_image(size_t *out_size) {
    if (out_size) *out_size = 0;
    if (!IsClipboardFormatAvailable(CF_DIB)) return NULL;
    if (!OpenClipboard(NULL)) return NULL;

    unsigned char *result = NULL;
    HANDLE h = GetClipboardData(CF_DIB);
    if (h) {
        SIZE_T sz = GlobalSize(h);
        void *ptr = GlobalLock(h);
        if (ptr && sz > 0) {
            result = (unsigned char*)malloc(sz);
            if (result) {
                memcpy(result, ptr, sz);
                if (out_size) *out_size = sz;
            }
        }
        if (ptr) GlobalUnlock(h);
    }
    CloseClipboard();
    return result;
}

bool sys_clipboard_set_image(const unsigned char *dib, size_t size) {
    if (!dib || size == 0) return false;
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!h) return false;
    void *p = GlobalLock(h);
    if (!p) { GlobalFree(h); return false; }
    memcpy(p, dib, size);
    GlobalUnlock(h);

    bool ok = false;
    if (open_clipboard_retry()) {
        EmptyClipboard();
        if (SetClipboardData(CF_DIB, h)) {
            g_ignore_next_clipboard = true;
            if (g_msgwnd) SetTimer(g_msgwnd, 1, 200, NULL);
            ok = true;
            h = NULL;
        }
        CloseClipboard();
    }
    if (h) GlobalFree(h);
    return ok;
}

// ---------- Процесс на переднем плане ----------
bool sys_get_foreground_process(char *out, size_t out_size) {
    HWND hwnd = GetForegroundWindow();
    if (!hwnd) return false;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid) return false;

    HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hp) return false;

    char path[MAX_PATH];
    DWORD size = MAX_PATH;
    bool ok = false;
    if (QueryFullProcessImageNameA(hp, 0, path, &size)) {
        const char *name = path;
        for (const char *p = path; *p; p++)
            if (*p == '\\' || *p == '/') name = p + 1;
        strncpy(out, name, out_size - 1);
        out[out_size - 1] = '\0';
        ok = true;
    }
    CloseHandle(hp);
    return ok;
}

// ---------- Скрытое окно + clipboard listener ----------
static HWND g_own_hwnd = NULL;
static HWND g_prev_hwnd = NULL;
static SysKeyCallback g_cb = NULL;
static HHOOK g_hook = NULL;

static bool g_ctrl_down = false;
static bool g_alt_down = false;
static bool g_paste_v_down = false;
static char g_open_key = 'V';
static bool g_open_alt = true;
static bool g_open_ctrl = false;

#define BCW_MSGWND_CLASS "BcwMsgWndClass"
#define WM_APP_PASTE (WM_APP + 1)

static void inject_ctrl_v(void) {
    INPUT inputs[4];
    memset(inputs, 0, sizeof(inputs));
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_CONTROL;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = 'V';
    inputs[2].type = INPUT_KEYBOARD;
    inputs[2].ki.wVk = 'V';
    inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[3].type = INPUT_KEYBOARD;
    inputs[3].ki.wVk = VK_CONTROL;
    inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(4, inputs, sizeof(INPUT));
}

static LRESULT CALLBACK msgwnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_CLIPBOARDUPDATE) {
        if (g_ignore_next_clipboard) {
            g_ignore_next_clipboard = false;
        } else if (g_cb) {
            g_cb(SYS_CLIPBOARD_CHANGED);
        }
        return 0;
    }
    if (msg == WM_TIMER && wParam == 1) {
        // страховка: если наш set не вызвал WM_CLIPBOARDUPDATE, сбрасываем флаг
        g_ignore_next_clipboard = false;
        KillTimer(hwnd, 1);
        return 0;
    }
    if (msg == WM_APP_PASTE) {
        sys_paste_to_prev();
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static bool create_msgwnd(void) {
    if (g_msgwnd) return true;

    WNDCLASSEXA wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = msgwnd_proc;
    wc.hInstance = GetModuleHandle(NULL);
    wc.lpszClassName = BCW_MSGWND_CLASS;
    RegisterClassExA(&wc);

    g_msgwnd = CreateWindowExA(0, BCW_MSGWND_CLASS, "", 0,
                               0, 0, 0, 0, HWND_MESSAGE, NULL,
                               GetModuleHandle(NULL), NULL);
    if (!g_msgwnd) return false;

    return AddClipboardFormatListener(g_msgwnd) != 0;
}

static void destroy_msgwnd(void) {
    if (g_msgwnd) {
        RemoveClipboardFormatListener(g_msgwnd);
        DestroyWindow(g_msgwnd);
        g_msgwnd = NULL;
    }
}

void sys_pump_messages(void) {
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

// ---------- Хук клавиатуры ----------
static LRESULT CALLBACK keyboard_proc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION) {
        KBDLLHOOKSTRUCT *k = (KBDLLHOOKSTRUCT*)lParam;
        if (k->flags & LLKHF_INJECTED) {
            return CallNextHookEx(g_hook, code, wParam, lParam);
        }

        bool is_down = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        bool is_up   = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);

        if (k->vkCode == VK_LCONTROL || k->vkCode == VK_RCONTROL)
            g_ctrl_down = is_down;
        if (k->vkCode == VK_LMENU || k->vkCode == VK_RMENU)
            g_alt_down = is_down;

        if (is_up && k->vkCode == 'V') {
            g_paste_v_down = false;
        }

        if (is_down && g_cb) {
            HWND fg = GetForegroundWindow();
            bool own_fg = (g_own_hwnd && fg == g_own_hwnd);

            if ((char)k->vkCode == g_open_key &&
                g_alt_down == g_open_alt &&
                g_ctrl_down == g_open_ctrl) {
                g_cb(SYS_KEY_OPEN_WINDOW);
                return 1;
            }

            if (k->vkCode == 'C' && g_ctrl_down && !g_alt_down && !own_fg) {
                if (fg && fg != g_own_hwnd) g_prev_hwnd = fg;
            }

            if (k->vkCode == 'V' && g_ctrl_down && !g_alt_down && !own_fg) {
                if (!g_paste_v_down) {
                    g_paste_v_down = true;
                    if (g_cb) g_cb(SYS_KEY_PASTE);
                    if (g_msgwnd) PostMessageA(g_msgwnd, WM_APP_PASTE, 0, 0);
                }
                return 1;
            }
        }
    }
    return CallNextHookEx(g_hook, code, wParam, lParam);
}

bool sys_hook_install(SysKeyCallback cb) {
    g_cb = cb;
    if (!create_msgwnd()) return false;
    if (g_hook) return true;
    g_hook = SetWindowsHookExA(WH_KEYBOARD_LL, keyboard_proc,
                               GetModuleHandle(NULL), 0);
    return g_hook != NULL;
}

void sys_hook_uninstall(void) {
    if (g_hook) {
        UnhookWindowsHookEx(g_hook);
        g_hook = NULL;
    }
    destroy_msgwnd();
    g_cb = NULL;
}

void sys_set_open_hotkey(char key, bool alt, bool ctrl) {
    g_open_key = key;
    g_open_alt = alt;
    g_open_ctrl = ctrl;
}

void sys_set_own_window(void *hwnd) {
    g_own_hwnd = (HWND)hwnd;
}

void sys_update_foreground(void) {
    HWND fg = GetForegroundWindow();
    if (fg && fg != g_own_hwnd && IsWindow(fg)) {
        g_prev_hwnd = fg;
    }
}

void sys_bring_own_to_front(void) {
    if (!g_own_hwnd) return;
    if (IsIconic(g_own_hwnd)) ShowWindow(g_own_hwnd, SW_RESTORE);
    else ShowWindow(g_own_hwnd, SW_SHOW);
    SetWindowPos(g_own_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetWindowPos(g_own_hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(g_own_hwnd);
    BringWindowToTop(g_own_hwnd);
}

void sys_paste_to_prev(void) {
    HWND fg = GetForegroundWindow();
    HWND target = NULL;
    if (g_own_hwnd && fg == g_own_hwnd) {
        target = g_prev_hwnd;
    } else {
        target = fg;
    }

    if (target && IsWindow(target) && target != g_own_hwnd) {
        // несколько попыток вернуть фокус (Windows может блокировать смену фокуса)
        for (int i = 0; i < 10; i++) {
            SetForegroundWindow(target);
            Sleep(15);
            if (GetForegroundWindow() == target) break;
        }
    } else {
        Sleep(10);
    }
    inject_ctrl_v();
}

// ---------- Show / hide / popup ----------
void sys_show_window(void) {
    if (!g_own_hwnd) return;
    ShowWindow(g_own_hwnd, SW_SHOW);
    SetWindowPos(g_own_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetWindowPos(g_own_hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(g_own_hwnd);
    BringWindowToTop(g_own_hwnd);
}

void sys_hide_window(void) {
    if (!g_own_hwnd) return;
    ShowWindow(g_own_hwnd, SW_HIDE);
}

bool sys_is_window_visible(void) {
    if (!g_own_hwnd) return false;
    return IsWindowVisible(g_own_hwnd) != 0;
}

void sys_set_popup_window(bool enable) {
    if (!g_own_hwnd) return;
    LONG_PTR ex = GetWindowLongPtrA(g_own_hwnd, GWL_EXSTYLE);
    if (enable) {
        ex |= WS_EX_TOOLWINDOW;
        ex &= ~WS_EX_APPWINDOW;
    } else {
        ex &= ~WS_EX_TOOLWINDOW;
        ex |= WS_EX_APPWINDOW;
    }
    SetWindowLongPtrA(g_own_hwnd, GWL_EXSTYLE, ex);
}

// ---------- Autostart ----------
static const char *RUN_KEY = "Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const char *RUN_VAL = "BloomClipWindow";

bool sys_autostart_get(void) {
    HKEY hk;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_READ, &hk) != ERROR_SUCCESS)
        return false;
    char buf[MAX_PATH * 2] = {0};
    DWORD sz = sizeof(buf);
    DWORD type = 0;
    LONG r = RegQueryValueExA(hk, RUN_VAL, NULL, &type, (LPBYTE)buf, &sz);
    RegCloseKey(hk);
    if (r != ERROR_SUCCESS || type != REG_SZ) return false;
    return buf[0] != '\0';
}

void sys_autostart_set(bool enable) {
    HKEY hk;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &hk) != ERROR_SUCCESS)
        return;
    if (enable) {
        char exe[MAX_PATH] = {0};
        GetModuleFileNameA(NULL, exe, MAX_PATH);
        char quoted[MAX_PATH + 4];
        snprintf(quoted, sizeof(quoted), "\"%s\"", exe);
        RegSetValueExA(hk, RUN_VAL, 0, REG_SZ, (const BYTE*)quoted, (DWORD)(strlen(quoted) + 1));
    } else {
        RegDeleteValueA(hk, RUN_VAL);
    }
    RegCloseKey(hk);
}

// ---------- User dir ----------
static char g_user_dir[MAX_PATH] = {0};

const char *sys_user_dir(void) {
    if (g_user_dir[0]) return g_user_dir;

    char profile[MAX_PATH] = {0};
    DWORD sz = sizeof(profile);
    if (GetEnvironmentVariableA("USERPROFILE", profile, sz) == 0) {
        sz = sizeof(profile);
        if (GetEnvironmentVariableA("APPDATA", profile, sz) == 0) {
            strcpy(profile, ".");
        }
    }

    snprintf(g_user_dir, sizeof(g_user_dir), "%s\\bcw", profile);
    CreateDirectoryA(g_user_dir, NULL);
    return g_user_dir;
}

// ---------- Tray icon ----------
#define WM_TRAY_CALLBACK (WM_APP + 10)
#define TRAY_ICON_ID 1

static NOTIFYICONDATAA g_nid;
static bool g_tray_ready = false;
static bool g_tray_quit = false;

static LRESULT CALLBACK tray_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_TRAY_CALLBACK) {
        if (lParam == WM_LBUTTONUP || lParam == WM_LBUTTONDBLCLK) {
            sys_show_window();
        } else if (lParam == WM_RBUTTONUP) {
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, 1, L"Показать");
            AppendMenuW(menu, MF_STRING, 2, L"Выход");
            POINT pt;
            GetCursorPos(&pt);
            SetForegroundWindow(hwnd);
            int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                     pt.x, pt.y, 0, hwnd, NULL);
            if (cmd == 1) sys_show_window();
            else if (cmd == 2) {
                g_tray_quit = true;
                PostQuitMessage(0);
            }
            DestroyMenu(menu);
        }
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

void sys_tray_init(void) {
    if (g_tray_ready) return;

    WNDCLASSEXA wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = tray_wnd_proc;
    wc.hInstance = GetModuleHandle(NULL);
    wc.lpszClassName = "BcwTrayClass";
    RegisterClassExA(&wc);

    HWND hwnd = CreateWindowExA(0, "BcwTrayClass", "", 0, 0, 0, 0, 0,
                                HWND_MESSAGE, NULL, GetModuleHandle(NULL), NULL);
    if (!hwnd) return;

    memset(&g_nid, 0, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = TRAY_ICON_ID;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY_CALLBACK;
    g_nid.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    strncpy(g_nid.szTip, "BloomClipWindow", sizeof(g_nid.szTip) - 1);

    Shell_NotifyIconA(NIM_ADD, &g_nid);
    g_tray_ready = true;
}

void sys_tray_shutdown(void) {
    if (!g_tray_ready) return;
    Shell_NotifyIconA(NIM_DELETE, &g_nid);
    g_tray_ready = false;
}

void sys_tray_set_tip(const char *tip) {
    if (!g_tray_ready || !tip) return;
    strncpy(g_nid.szTip, tip, sizeof(g_nid.szTip) - 1);
    Shell_NotifyIconA(NIM_MODIFY, &g_nid);
}

bool sys_tray_quit_requested(void) {
    return g_tray_quit;
}

void sys_open_url(const char *url) {
    if (!url || !url[0]) return;
    ShellExecuteA(NULL, "open", url, NULL, NULL, SW_SHOWNORMAL);
}