// wattbar - battery discharge rate ("6.7w") on the Windows 11 taskbar.
//
// New to this code? docs/HOW_IT_WORKS.md walks through it step by step.
//
// One thread, asleep in MsgWaitForMultipleObjectsEx. Three ways to get a number:
//
//   default  One "wait" request stays pending in the battery driver. The driver
//            completes it when it has a new battery status, and only that wakes
//            us. No timer, no polling.
//   1        A timer asks for a fresh reading every second and shows it.
//   avg      The same timer, but every 4th reading the mean of the 4 is shown.
//
// Clicking the number opens a menu to switch between "1" and "avg". Windows
// delivers the click as a message, so waiting for it costs nothing.
//
// On AC power or with the display off there is nothing to show: no request is
// queued, no timer runs, and Windows tells us when that changes.
//
// The number is drawn into a small per-pixel-alpha layered window that is a
// child of the taskbar, so it hides with the taskbar (full screen, auto-hide)
// and needs no z-order fighting.
//
// No C runtime: the program imports only kernel32, user32, gdi32, advapi32
// and cfgmgr32. Build with build.cmd.
//
// Usage:  wattbar.exe          show each status the battery driver reports
//         wattbar.exe 1        read every 1 s and show it (any number of seconds)
//         wattbar.exe avg      read every 1 s, show the average of each 4 s
//         wattbar.exe quit     close the running instance

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <cfgmgr32.h>
#include <batclass.h>
#include <intrin.h>

#define FONT_PT  9     // the taskbar clock's size
#define GAP_DIP  6     // space between the number and the tray, in 1/96 inch
#define REPAINT_STEP 2 // redraw only when the value moves this many tenths of a watt
#define READ_MS  1000  // both modes in the click menu: one read per second...
#define AVG_N    4     // ..."avg" shows the mean of each 4 reads
#define CLS_CTL  L"wattbar.ctl"
#define CLS_WND  L"wattbar.wnd"

// No CRT: the compiler may still emit memset/memcpy for struct and loop copies.
#pragma function(memset, memcpy)
void *__cdecl memset(void *d, int c, size_t n) { __stosb((unsigned char *)d, (unsigned char)c, n); return d; }
void *__cdecl memcpy(void *d, const void *s, size_t n) { __movsb((unsigned char *)d, (const unsigned char *)s, n); return d; }

static const GUID kBattery = { 0x72631e54, 0x78a4, 0x11d0, { 0xbc, 0xf7, 0x00, 0xaa, 0x00, 0xb7, 0xb3, 0x2a } };
static const GUID kDisplay = { 0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 } }; // GUID_CONSOLE_DISPLAY_STATE
static const GUID kAcDc    = { 0x5d3e9a59, 0xe9d5, 0x4b00, { 0xa6, 0xbd, 0xff, 0x34, 0xff, 0x51, 0x65, 0x48 } }; // GUID_ACDC_POWER_SOURCE

static HINSTANCE g_inst;
static HWND g_ctl, g_wnd, g_tray, g_notify;
static HWINEVENTHOOK g_hook;
static UINT g_msgTaskbarCreated;

// battery
enum { OP_NONE, OP_TAG, OP_STATUS };
static HANDLE g_bat = INVALID_HANDLE_VALUE;
static OVERLAPPED g_ov;
static int g_op, g_fails;
static ULONG g_tag, g_tagIn = (ULONG)-1, g_tagOut;
static BATTERY_WAIT_STATUS g_ws;
static BATTERY_STATUS g_st, g_out;
static BOOL g_have, g_fresh = TRUE, g_displayOn = TRUE, g_ac, g_trimmed;
static UINT g_readMs;            // time between timer reads; 0 = wait for the driver
static UINT g_n = 1;             // readings per number shown
static BOOL g_timer;
static UINT g_mw, g_sum, g_cnt;  // value to show (mW); running sum of the current group

// drawing
static HDC g_dc;
static HBITMAP g_bmp;
static HFONT g_font;
static DWORD *g_bits;
static int g_w, g_h, g_x, g_y, g_gap;
static UINT g_dpi;
static BOOL g_light, g_shown, g_dirty;
static WCHAR g_text[8];
static int g_len;
static UINT g_shownT;  // value on screen, tenths of a watt

#ifdef TRACE  // counters shown in the hidden window's title (read with InternalGetWindowText)
static int t_bat, t_hook, t_hookmine, t_msg, t_paint, t_wake, t_lastmsg;
static void trace(void) {
    WCHAR b[160];
    wsprintfW(b, L"wake=%d bat=%d hook=%d/%d msg=%d last=%04X paint=%d", t_wake, t_bat, t_hookmine, t_hook, t_msg, t_lastmsg, t_paint);
    SetWindowTextW(g_ctl, b);
}
#define T(x) (x)
#else
#define T(x) ((void)0)
#endif

static BOOL guid_eq(const GUID *a, const GUID *b) {
    const ULONGLONG *x = (const ULONGLONG *)a, *y = (const ULONGLONG *)b;
    return x[0] == y[0] && x[1] == y[1];
}

// Only read the battery while it can be seen and is the power source.
static BOOL active(void) { return g_displayOn && !g_ac; }

static BOOL discharging(void) {
    return !g_ac && g_have && (g_st.PowerState & BATTERY_DISCHARGING) && g_st.Rate != BATTERY_UNKNOWN_RATE;
}

// ---------------------------------------------------------------- drawing --

static void read_theme(void) {
    DWORD v = 0, cb = sizeof v;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"SystemUsesLightTheme", RRF_RT_REG_DWORD, NULL, &v, &cb);
    g_light = v != 0;
}

static void make_surface(UINT dpi, int h) {
    if (!g_dc) {
        g_dc = CreateCompatibleDC(NULL);
        SetBkMode(g_dc, TRANSPARENT);
        SetTextColor(g_dc, RGB(255, 255, 255));  // coverage mask; colour is applied in paint()
    }
    HFONT f = CreateFontW(-MulDiv(FONT_PT, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS,
                          CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI Variable Text");
    SelectObject(g_dc, f);
    if (g_font) DeleteObject(g_font);
    g_font = f;

    SIZE ext;
    GetTextExtentPoint32W(g_dc, L"88.8w", 5, &ext);
    g_gap = MulDiv(GAP_DIP, dpi, 96);
    int w = ext.cx + g_gap + MulDiv(2, dpi, 96);

    BITMAPINFO bi = { 0 };
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP bmp = CreateDIBSection(g_dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!bmp) { g_bits = NULL; return; }
    SelectObject(g_dc, bmp);
    if (g_bmp) DeleteObject(g_bmp);
    g_bmp = bmp;
    g_bits = (DWORD *)bits;
    g_w = w; g_h = h; g_dpi = dpi;
    g_x = g_y = 0x7fffffff;  // force a move
    g_dirty = TRUE;
}

// Keep the window just left of the notification area, sized to the taskbar.
static void layout(void) {
    RECT r;
    if (!g_notify || !GetWindowRect(g_notify, &r)) {
        g_notify = FindWindowExW(g_tray, NULL, L"TrayNotifyWnd", NULL);
        if (!g_notify || !GetWindowRect(g_notify, &r)) return;
    }
    int h = r.bottom - r.top;
    UINT dpi = GetDpiForWindow(g_tray);
    if (h <= 0 || !dpi) return;
    if (dpi != g_dpi || h != g_h || !g_bits) make_surface(dpi, h);
    if (!g_bits) return;

    POINT p = { r.left, r.top };
    ScreenToClient(g_tray, &p);
    int x = p.x - g_w;
    if (x != g_x || p.y != g_y || GetWindow(g_tray, GW_CHILD) != g_wnd) {
        SetWindowPos(g_wnd, HWND_TOP, x, p.y, g_w, g_h, SWP_NOACTIVATE);
        g_x = x; g_y = p.y;
    }
}

static void paint(void) {
    __stosd((unsigned long *)g_bits, 0, (size_t)g_w * g_h);
    RECT rc = { 0, 0, g_w - g_gap, g_h };
    DrawTextW(g_dc, g_text, g_len, &rc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    GdiFlush();
    // GDI drew white grayscale-antialiased text on black: every channel is the
    // glyph coverage. Turn it into premultiplied ARGB in the taskbar's text colour.
    // Windows sends clicks on fully transparent pixels to the window below, so
    // every pixel gets an opacity of at least 1/255: invisible, but clickable.
    DWORD *p = g_bits, *e = p + (size_t)g_w * g_h;
    if (g_light) for (; p < e; p++) *p = (*p & 0xFF) << 24 | 0x01000000;
    else         for (; p < e; p++) *p = (*p & 0xFF) * 0x01010101u | 0x01000000;

    T(t_paint++);
    SIZE sz = { g_w, g_h };
    POINT src = { 0, 0 };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(g_wnd, NULL, NULL, &sz, g_dc, &src, 0, &bf, ULW_ALPHA);
    g_dirty = FALSE;
}

static void timer_sync(void) {
    BOOL want = g_readMs && active() && discharging();
    if (want == g_timer) return;
    if (want) SetCoalescableTimer(g_ctl, 1, g_readMs, NULL, g_readMs / 10);
    else KillTimer(g_ctl, 1);
    g_timer = want;
}

// Show the current reading (or hide when not discharging). Redraws only when
// the value moved by REPAINT_STEP or more since the number on screen, or when
// the geometry/theme changed or the number is reappearing: redraws are the
// part that shows up on the energy meter (docs/MEASUREMENTS.md).
static void update(void) {
    timer_sync();
    if (!g_wnd) return;
    if (!discharging()) {
        if (g_shown) { ShowWindow(g_wnd, SW_HIDE); g_shown = FALSE; }
        return;
    }
    UINT t = (g_mw + 50) / 100;  // tenths of a watt

    layout();
    if (!g_bits) return;
    UINT diff = t > g_shownT ? t - g_shownT : g_shownT - t;
    if (g_dirty || !g_shown || !g_len || diff >= REPAINT_STEP) {
        WCHAR d[6];
        int n = 0, k = 0;
        UINT w = t / 10;
        do { d[k++] = (WCHAR)(L'0' + w % 10); w /= 10; } while (w && k < 4);
        while (k) g_text[n++] = d[--k];
        if (t < 1000) { g_text[n++] = L'.'; g_text[n++] = (WCHAR)(L'0' + t % 10); }
        g_text[n++] = L'w';
        g_len = n;
        g_shownT = t;
        paint();
    }
    if (!g_shown) { ShowWindow(g_wnd, SW_SHOWNA); g_shown = TRUE; }
}

// ---------------------------------------------------------------- taskbar --

static void CALLBACK on_move(HWINEVENTHOOK h, DWORD ev, HWND hwnd, LONG obj, LONG child, DWORD tid, DWORD ms) {
    (void)h; (void)ev; (void)child; (void)tid; (void)ms;
    T(t_hook++);
    T(hwnd == g_notify ? t_hookmine++ : 0);
    if (hwnd == g_notify && obj == OBJID_WINDOW && g_wnd) update();
}

static void detach(void) {
    if (g_hook) { UnhookWinEvent(g_hook); g_hook = NULL; }
    if (g_wnd && IsWindow(g_wnd)) DestroyWindow(g_wnd);
    g_wnd = NULL;
}

static void attach(void) {
    detach();
    g_tray = FindWindowW(L"Shell_TrayWnd", NULL);
    if (!g_tray) return;  // TaskbarCreated will call us again
    g_notify = FindWindowExW(g_tray, NULL, L"TrayNotifyWnd", NULL);
    g_wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_NOPARENTNOTIFY,
                            CLS_WND, NULL, WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 1, 1, g_tray, NULL, g_inst, NULL);
    if (!g_wnd) return;
    g_shown = FALSE;
    g_dpi = 0;
    g_x = g_y = 0x7fffffff;
    DWORD pid, tid = GetWindowThreadProcessId(g_tray, &pid);
    // Only the taskbar thread's move events: tray width changes (clock, icons).
    g_hook = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, NULL, on_move, pid, tid,
                             WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    update();
}

// ---------------------------------------------------------------- battery --

static BOOL bat_open(void) {
    ULONG cch = 0;
    if (CM_Get_Device_Interface_List_SizeW(&cch, (LPGUID)&kBattery, NULL, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS || cch < 2)
        return FALSE;
    WCHAR *list = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, cch * sizeof(WCHAR));
    if (!list) return FALSE;
    if (CM_Get_Device_Interface_ListW((LPGUID)&kBattery, NULL, list, cch, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) == CR_SUCCESS)
        g_bat = CreateFileW(list, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                            OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    HeapFree(GetProcessHeap(), 0, list);
    if (g_bat == INVALID_HANDLE_VALUE) return FALSE;
    g_ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    return g_ov.hEvent != NULL;
}

// Queue the next request. A "fresh" one completes at once. A wait completes
// when the driver gets a new status: every 0.7-6.3 s on the test laptop, or
// every 0.5-2 s while another program reads the battery once per second. The
// capacity thresholds did not hold it back.
static void bat_arm(void) {
    if (g_op != OP_NONE || g_bat == INVALID_HANDLE_VALUE || !active()) return;
    BOOL ok;
    if (!g_tag) {
        g_op = OP_TAG;
        ok = DeviceIoControl(g_bat, IOCTL_BATTERY_QUERY_TAG, &g_tagIn, sizeof g_tagIn, &g_tagOut, sizeof g_tagOut, NULL, &g_ov);
    } else {
        g_op = OP_STATUS;
        g_ws.BatteryTag = g_tag;
        g_ws.PowerState = g_st.PowerState;
        if (g_fresh || !g_have) {
            g_ws.Timeout = 0;
        } else if (g_readMs && discharging()) {
            g_op = OP_NONE;  // reads come from the timer only
            return;
        } else {
            g_ws.Timeout = (ULONG)-1;
            if (g_st.PowerState & BATTERY_DISCHARGING) { g_ws.LowCapacity = g_ws.HighCapacity = g_st.Capacity; }
            else { g_ws.LowCapacity = 0; g_ws.HighCapacity = 0xFFFFFFFE; }
        }
        g_fresh = FALSE;
        ok = DeviceIoControl(g_bat, IOCTL_BATTERY_QUERY_STATUS, &g_ws, sizeof g_ws, &g_out, sizeof g_out, NULL, &g_ov);
    }
    if (!ok && GetLastError() != ERROR_IO_PENDING) {  // completion will not be signalled
        g_op = OP_NONE;
        ResetEvent(g_ov.hEvent);
        if (g_tag) { g_tag = 0; bat_arm(); }  // battery swapped: re-acquire the tag once
    }
}

static void bat_done(void) {
    DWORD n;
    BOOL ok = GetOverlappedResult(g_bat, &g_ov, &n, FALSE);
    DWORD err = ok ? 0 : GetLastError();
    if (err == ERROR_IO_INCOMPLETE) return;
    int op = g_op;
    g_op = OP_NONE;
    T(t_bat++);
    ResetEvent(g_ov.hEvent);

    if (op == OP_TAG) {
        if (!ok || !g_tagOut) return;  // no battery: stay asleep
        g_tag = g_tagOut;
        g_fresh = TRUE;
    } else if (op == OP_STATUS) {
        if (ok) {
            g_fails = 0;
            g_st = g_out;
            g_have = TRUE;
            BOOL show = TRUE;
            if (discharging()) {
                LONG r = (LONG)g_st.Rate;
                UINT mw = (UINT)(r < 0 ? -r : r);
                g_sum += mw;
                if (++g_cnt < g_n && g_shown) show = FALSE;  // group not full yet
                else { g_mw = (g_sum + g_cnt / 2) / g_cnt; g_sum = g_cnt = 0; }
            } else g_sum = g_cnt = 0;
            if (show) update();
            if (!g_trimmed) { g_trimmed = TRUE; SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1); }
        } else if (err != ERROR_OPERATION_ABORTED) {  // tag changed / battery removed
            g_have = FALSE;
            g_tag = 0;
            update();
            if (++g_fails > 3) return;
        }
    }
    bat_arm();
}

// ------------------------------------------------------------------ switch --

// Read now, replacing any pending wait.
static void read_now(void) {
    g_fresh = TRUE;
    if (g_op == OP_STATUS) CancelIoEx(g_bat, &g_ov);  // bat_done() asks again
    else bat_arm();
}

// Make the choice survive a restart: install.ps1 stored our command line under
// the Run key, so replace the part after the quoted path. Not installed: no-op.
static void remember(void) {
    static const WCHAR key[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    static WCHAR v[1024];
    DWORD cb = sizeof v - 8 * sizeof(WCHAR);
    if (RegGetValueW(HKEY_CURRENT_USER, key, L"wattbar", RRF_RT_REG_SZ, NULL, v, &cb) != ERROR_SUCCESS || v[0] != L'"') return;
    WCHAR *p = v + 1;
    while (*p && *p != L'"') p++;
    if (!*p++) return;
    const WCHAR *a = g_n == 1 ? L" 1" : L" avg";
    while ((*p = *a++) != 0) p++;
    RegSetKeyValueW(HKEY_CURRENT_USER, key, L"wattbar", REG_SZ, v, (DWORD)((p + 1 - v) * sizeof(WCHAR)));
}

static void set_mode(UINT n) {
    if (g_readMs == READ_MS && g_n == n) return;
    if (g_timer) { KillTimer(g_ctl, 1); g_timer = FALSE; }
    g_readMs = READ_MS;
    g_n = n;
    g_sum = g_cnt = 0;
    timer_sync();
    read_now();
    remember();
}

// The menu exists only while it is open.
static void choose_mode(void) {
    HMENU m = CreatePopupMenu();
    RECT r;
    if (!m || !GetWindowRect(g_wnd, &r)) return;
    BOOL timed = g_readMs == READ_MS;
    AppendMenuW(m, MF_STRING | (timed && g_n == 1 ? MF_CHECKED : 0), 1, L"Every second");
    AppendMenuW(m, MF_STRING | (timed && g_n == AVG_N ? MF_CHECKED : 0), AVG_N, L"4-second average");
    SetForegroundWindow(g_ctl);  // otherwise a click elsewhere would not close it
    UINT n = (UINT)TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_BOTTOMALIGN | TPM_RIGHTALIGN, r.right, r.top, g_ctl, NULL);
    DestroyMenu(m);
    // A click that closes the menu is also delivered to the window under the
    // mouse. If that is the number, drop it, or the menu would open again.
    MSG msg;
    while (PeekMessageW(&msg, g_wnd, WM_LBUTTONDOWN, WM_LBUTTONDOWN, PM_REMOVE)) {}
    if (n) set_mode(n);
}

// ---------------------------------------------------------------- windows --

static LRESULT CALLBACK ctl_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == g_msgTaskbarCreated && m) { attach(); return 0; }
    switch (m) {
    case WM_POWERBROADCAST:
        if (w == PBT_POWERSETTINGCHANGE) {
            POWERBROADCAST_SETTING *s = (POWERBROADCAST_SETTING *)l;
            BOOL was = active();
            DWORD v = *(DWORD *)s->Data;
            if (guid_eq(&s->PowerSetting, &kDisplay)) g_displayOn = v != 0;  // 0 off, 1 on, 2 dimmed
            else if (guid_eq(&s->PowerSetting, &kAcDc)) g_ac = v == 0;       // 0 AC, 1 battery, 2 UPS
            if (active() != was) { g_sum = g_cnt = 0; g_have = FALSE; }  // drop stale reads
            if (active() && !was) { g_fresh = TRUE; g_fails = 0; bat_arm(); }
            else if (!active() && was && g_op != OP_NONE) CancelIoEx(g_bat, &g_ov);
            update();  // hides on AC
        }
        return TRUE;
    case WM_SETTINGCHANGE:
    case WM_DISPLAYCHANGE:
        read_theme();
        g_dirty = TRUE;
        update();
        return 0;
    case WM_TIMER:
        read_now();
        return 0;
    case WM_CLOSE:
        detach();
        ExitProcess(0);  // not PostQuitMessage: an open menu would swallow it
    }
    return DefWindowProcW(h, m, w, l);
}

static LRESULT CALLBACK wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (m == WM_LBUTTONDOWN) { choose_mode(); return 0; }
    if (m == WM_DESTROY && h == g_wnd) {  // taskbar went away (explorer restart)
        g_wnd = NULL;
        if (g_hook) { UnhookWinEvent(g_hook); g_hook = NULL; }
    }
    return DefWindowProcW(h, m, w, l);
}

void __stdcall start(void) {
    g_inst = GetModuleHandleW(NULL);

    // argument: "quit", "avg" or the seconds between readings
    LPCWSTR c = GetCommandLineW();
    if (*c == L'"') { c++; while (*c && *c != L'"') c++; if (*c) c++; }
    else while (*c > L' ') c++;
    while (*c == L' ' || *c == L'\t') c++;
    if ((*c | 0x20) == L'q') {
        HWND o = FindWindowW(CLS_CTL, NULL);
        if (o) PostMessageW(o, WM_CLOSE, 0, 0);
        ExitProcess(0);
    }
    if ((*c | 0x20) == L'a') { g_readMs = READ_MS; g_n = AVG_N; }
    else {
        while (*c >= L'0' && *c <= L'9' && g_readMs < 100000) g_readMs = g_readMs * 10 + (UINT)(*c++ - L'0');
        g_readMs *= 1000;
    }

    CreateMutexW(NULL, FALSE, L"Local\\wattbar");
    if (GetLastError() == ERROR_ALREADY_EXISTS) ExitProcess(0);

    // EcoQoS: run on efficiency cores at low clocks; never raise timer resolution.
    PROCESS_POWER_THROTTLING_STATE pt = { PROCESS_POWER_THROTTLING_CURRENT_VERSION,
        PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION,
        PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION };
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof pt);

    WNDCLASSW wc = { 0 };
    wc.hInstance = g_inst;
    wc.lpfnWndProc = ctl_proc;
    wc.lpszClassName = CLS_CTL;
    RegisterClassW(&wc);
    wc.lpfnWndProc = wnd_proc;
    wc.lpszClassName = CLS_WND;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    RegisterClassW(&wc);

    // Hidden top-level window: receives TaskbarCreated, theme and power broadcasts.
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_ctl = CreateWindowExW(WS_EX_TOOLWINDOW, CLS_CTL, NULL, WS_POPUP, 0, 0, 0, 0, NULL, NULL, g_inst, NULL);
    RegisterPowerSettingNotification(g_ctl, &kDisplay, DEVICE_NOTIFY_WINDOW_HANDLE);
    RegisterPowerSettingNotification(g_ctl, &kAcDc, DEVICE_NOTIFY_WINDOW_HANDLE);

    read_theme();
    bat_open();
    attach();
    bat_arm();

    for (;;) {
        DWORD r = MsgWaitForMultipleObjectsEx(g_ov.hEvent ? 1 : 0, &g_ov.hEvent, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        T(t_wake++);
        if (r == WAIT_OBJECT_0 && g_ov.hEvent) bat_done();
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            T(t_msg++);
            T(t_lastmsg = (int)msg.message);
            DispatchMessageW(&msg);
        }
#ifdef TRACE
        trace();
#endif
    }
}
