// ebench - what does wattbar's work cost in energy and CPU time?
//
// Alternates blocks that do nothing (OFF) with blocks that do one kind of
// periodic work (ON), and compares each ON block with the mean of its two OFF
// neighbours, so that slow drift cancels. Energy comes from the Windows Energy
// Meter Interface (EMI): the chip's own counters, the same for every program.
//
//   null     no work at all in the ON blocks (A/A test: the noise floor)
//   wake     a timer wakeup that does nothing
//   read     a forced battery read, like wattbar's avg mode
//   repaint  a new number in an always-visible window, drawn like wattbar
//   avgsim   wattbar's avg mode, worst case: 1 read per tick, 1 repaint every 4th
//
//   ebench <mode> <events per second> <block seconds> <pairs> [raw.jsonl]
//   ebench math      cost of a 4-number average, scalar against SSE
//
// The display is kept on while it runs. Leave the machine alone meanwhile.

#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <initguid.h>
#include <cfgmgr32.h>
#include <batclass.h>
#include <emi.h>
#include <winternl.h>
#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#pragma comment(lib, "cfgmgr32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "ntdll.lib")

static const GUID kBattery = { 0x72631e54, 0x78a4, 0x11d0, { 0xbc, 0xf7, 0x00, 0xaa, 0x00, 0xb7, 0xb3, 0x2a } };

// ------------------------------------------------------------------ EMI --
#define MAXCH 48
typedef struct { HANDLE h; int ver, n, base; } Meter;
static Meter g_m[8];
static int g_nm, g_nch;
static WCHAR g_chname[MAXCH][64];

static WCHAR *iface_list(const GUID *g) {
    ULONG cch = 0;
    if (CM_Get_Device_Interface_List_SizeW(&cch, (LPGUID)g, NULL, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS || cch < 2) return NULL;
    WCHAR *l = calloc(cch, sizeof(WCHAR));
    if (CM_Get_Device_Interface_ListW((LPGUID)g, NULL, l, cch, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS) { free(l); return NULL; }
    return l;
}

static void emi_open(void) {
    WCHAR *l = iface_list(&GUID_DEVICE_ENERGY_METER);
    for (WCHAR *p = l; p && *p && g_nm < 8; p += wcslen(p) + 1) {
        HANDLE h = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) continue;
        EMI_VERSION v; EMI_METADATA_SIZE ms; DWORD out;
        if (!DeviceIoControl(h, IOCTL_EMI_GET_VERSION, NULL, 0, &v, sizeof v, &out, NULL) ||
            !DeviceIoControl(h, IOCTL_EMI_GET_METADATA_SIZE, NULL, 0, &ms, sizeof ms, &out, NULL)) { CloseHandle(h); continue; }
        BYTE *md = calloc(1, ms.MetadataSize);
        DeviceIoControl(h, IOCTL_EMI_GET_METADATA, NULL, 0, md, ms.MetadataSize, &out, NULL);
        Meter *m = &g_m[g_nm++];
        m->h = h; m->ver = v.EmiVersion; m->base = g_nch;
        if (v.EmiVersion == EMI_VERSION_V1) {
            EMI_METADATA_V1 *a = (EMI_METADATA_V1 *)md;
            m->n = 1;
            wcsncpy_s(g_chname[g_nch++], 64, a->MeteredHardwareName, a->MeteredHardwareNameSize / 2);
        } else {
            EMI_METADATA_V2 *a = (EMI_METADATA_V2 *)md;
            EMI_CHANNEL_V2 *c = a->Channels;
            m->n = a->ChannelCount;
            for (int i = 0; i < a->ChannelCount && g_nch < MAXCH; i++, c = EMI_CHANNEL_V2_NEXT_CHANNEL(c))
                wcsncpy_s(g_chname[g_nch++], 64, c->ChannelName, c->ChannelNameSize / 2);
        }
        free(md);
    }
    free(l);
}

// energy in joules per channel
static void emi_read(double *j) {
    for (int k = 0; k < g_nm; k++) {
        EMI_CHANNEL_MEASUREMENT_DATA d[MAXCH]; DWORD out;
        if (!DeviceIoControl(g_m[k].h, IOCTL_EMI_GET_MEASUREMENT, NULL, 0, d, sizeof(d[0]) * g_m[k].n, &out, NULL)) continue;
        for (int i = 0; i < g_m[k].n; i++) j[g_m[k].base + i] = (double)d[i].AbsoluteEnergy * 3.6e-9;  // pWh -> J
    }
}

// ------------------------------------------------------------- workload --
static HANDLE g_bat = INVALID_HANDLE_VALUE;
static ULONG g_tag;
static OVERLAPPED g_ov;

static void bat_open(void) {
    WCHAR *l = iface_list(&kBattery);
    if (!l) return;
    g_bat = CreateFileW(l, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    free(l);
    g_ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    DWORD w = 0, out;
    DeviceIoControl(g_bat, IOCTL_BATTERY_QUERY_TAG, &w, sizeof w, &g_tag, sizeof g_tag, NULL, &g_ov);
    GetOverlappedResult(g_bat, &g_ov, &out, TRUE);
}

static LONG bat_read(void) {  // exactly what wattbar does for a fresh read
    BATTERY_WAIT_STATUS ws = { 0 }; BATTERY_STATUS st = { 0 }; DWORD out;
    ws.BatteryTag = g_tag;
    DeviceIoControl(g_bat, IOCTL_BATTERY_QUERY_STATUS, &ws, sizeof ws, &st, sizeof st, NULL, &g_ov);
    GetOverlappedResult(g_bat, &g_ov, &out, TRUE);
    return (LONG)st.Rate;
}

// A window drawn exactly like wattbar's.
static HWND g_wnd;
static HDC g_dc;
static DWORD *g_bits;
static int g_w, g_h, g_gap;

static LRESULT CALLBACK wproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    return m == WM_NCHITTEST ? HTTRANSPARENT : DefWindowProcW(h, m, w, l);
}

static void paint_open(void) {
    HWND tray = FindWindowW(L"Shell_TrayWnd", NULL);
    HWND anchor = FindWindowExW(tray, NULL, L"wattbar.wnd", NULL);
    if (!anchor) anchor = FindWindowExW(tray, NULL, L"TrayNotifyWnd", NULL);
    RECT r; GetWindowRect(anchor, &r);
    UINT dpi = GetDpiForWindow(tray);
    WNDCLASSW wc = { 0 }; wc.lpfnWndProc = wproc; wc.hInstance = GetModuleHandleW(NULL); wc.lpszClassName = L"ebench.wnd";
    RegisterClassW(&wc);
    g_dc = CreateCompatibleDC(NULL);
    SetBkMode(g_dc, TRANSPARENT); SetTextColor(g_dc, RGB(255, 255, 255));
    SelectObject(g_dc, CreateFontW(-MulDiv(9, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS,
                                   CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI Variable Text"));
    SIZE ext; GetTextExtentPoint32W(g_dc, L"88.8w", 5, &ext);
    g_gap = MulDiv(6, dpi, 96); g_w = ext.cx + g_gap + MulDiv(2, dpi, 96); g_h = r.bottom - r.top;
    BITMAPINFO bi = { 0 };
    bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = g_w; bi.bmiHeader.biHeight = -g_h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    SelectObject(g_dc, CreateDIBSection(g_dc, &bi, DIB_RGB_COLORS, (void **)&g_bits, NULL, 0));
    POINT p = { r.left - g_w - MulDiv(8, dpi, 96), r.top };
    // A topmost popup where wattbar sits. wattbar itself is a child of the
    // taskbar; this one must stay visible when another window covers the
    // taskbar, because Windows skips the GPU work for hidden updates.
    g_wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"ebench.wnd",
                            NULL, WS_POPUP, p.x, p.y, g_w, g_h, NULL, NULL, wc.hInstance, NULL);
}

static void paint(unsigned n) {  // identical work to wattbar's paint()
    WCHAR s[8]; int len = 0; unsigned t = 60 + n % 40;  // 6.0w .. 9.9w, new text every call
    s[len++] = (WCHAR)(L'0' + t / 10); s[len++] = L'.'; s[len++] = (WCHAR)(L'0' + t % 10); s[len++] = L'w';
    __stosd((unsigned long *)g_bits, 0, (size_t)g_w * g_h);
    RECT rc = { 0, 0, g_w - g_gap, g_h };
    DrawTextW(g_dc, s, len, &rc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    GdiFlush();
    for (DWORD *p = g_bits, *e = p + (size_t)g_w * g_h; p < e; p++) *p = (*p & 0xFF) * 0x01010101u;
    SIZE sz = { g_w, g_h }; POINT src = { 0, 0 }; BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(g_wnd, NULL, NULL, &sz, g_dc, &src, 0, &bf, ULW_ALPHA);
    if (!IsWindowVisible(g_wnd)) ShowWindow(g_wnd, SW_SHOWNA);
}

static void pump(void) { MSG m; while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m); }

// ------------------------------------------------------------- blocks --
// CPU time of wattbar-like work is spread over several processes: ours, the
// compositor (dwm.exe) and the kernel (System: ACPI, drivers). The kernel
// keeps a cycle counter per process; this reads it for all of them at once.
enum { SELF, DWM, SYSTEM, ALL, NPROC };
static const char *const kProc[NPROC] = { "self", "dwm", "system", "all" };
typedef struct { double j[MAXCH], sec; unsigned events; double cyc[NPROC]; int ac; } Block;

static void cycles(double *c) {
    static BYTE *buf;
    static ULONG cap = 1 << 20;
    ULONG need = 0;
    if (!buf) buf = malloc(cap);
    while (NtQuerySystemInformation(SystemProcessInformation, buf, cap, &need) == (NTSTATUS)0xC0000004L) buf = realloc(buf, cap = need + 65536);
    memset(c, 0, NPROC * sizeof *c);
    for (BYTE *p = buf;;) {
        ULONG next = *(ULONG *)p;
        double cyc = (double)*(ULONGLONG *)(p + 24);          // CycleTime
        UNICODE_STRING *name = (UNICODE_STRING *)(p + 56);    // ImageName
        DWORD pid = (DWORD)*(ULONG_PTR *)(p + 80);            // UniqueProcessId
        if (pid == GetCurrentProcessId()) c[SELF] += cyc;
        if (pid == 4) c[SYSTEM] += cyc;
        if (name->Buffer && !_wcsnicmp(name->Buffer, L"dwm.exe", 7)) c[DWM] += cyc;
        if (pid) c[ALL] += cyc;                               // pid 0 is the idle process
        if (!next) break;
        p += next;
    }
}

static int on_ac(void) { SYSTEM_POWER_STATUS ps; GetSystemPowerStatus(&ps); return ps.ACLineStatus == 1; }

static void run_block(const char *mode, int on, DWORD ms, DWORD period, HANDLE timer, Block *b) {
    double j0[MAXCH] = { 0 }, j1[MAXCH] = { 0 }, c0[NPROC], c1[NPROC];
    LARGE_INTEGER f, t0, t1;
    BOOL work = on && strcmp(mode, "null"), sim = !strcmp(mode, "avgsim");
    BOOL rd = sim || !strcmp(mode, "read"), pt = !strcmp(mode, "repaint");
    static unsigned n;
    QueryPerformanceFrequency(&f);
    cycles(c0); emi_read(j0); QueryPerformanceCounter(&t0);
    if (work) { LARGE_INTEGER due; due.QuadPart = -(LONGLONG)period * 10000; SetWaitableTimer(timer, &due, period, NULL, NULL, FALSE); }
    ULONGLONG end = GetTickCount64() + ms;
    unsigned ev = 0;
    for (;;) {
        ULONGLONG now = GetTickCount64();
        if (now >= end) break;
        DWORD r = MsgWaitForMultipleObjectsEx(work ? 1 : 0, &timer, (DWORD)(end - now), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (work && r == WAIT_OBJECT_0) {
            ev++;
            if (rd) bat_read();
            if (pt || (sim && ev % 4 == 0)) paint(n++);
        }
        pump();
    }
    if (work) CancelWaitableTimer(timer);
    QueryPerformanceCounter(&t1); emi_read(j1); cycles(c1);
    for (int i = 0; i < g_nch; i++) b->j[i] = j1[i] - j0[i];
    for (int i = 0; i < NPROC; i++) b->cyc[i] = c1[i] - c0[i];
    b->sec = (double)(t1.QuadPart - t0.QuadPart) / f.QuadPart;
    b->events = ev;
    b->ac = on_ac();
}

static int interesting(const WCHAR *n) { return !wcsstr(n, L"Core") && !wcsstr(n, L"NPU"); }

// ------------------------------------------------------------- math --
static volatile LONG g_s[4] = { -6810, -6837, -6803, -6746 };
static volatile __m128i g_v;
static void math_bench(void) {
    const int N = 100000000;
    g_v = _mm_setr_epi32(-6810, -6837, -6803, -6746);
    LONG acc = 0;
    unsigned __int64 a = __rdtsc();
    for (int i = 0; i < N; i++) { LONG s = g_s[0] + g_s[1] + g_s[2] + g_s[3]; acc += (s - 200) / 400; }  // tenths of W, rounded
    unsigned __int64 b = __rdtsc();
    __m128i z = _mm_setzero_si128();
    for (int i = 0; i < N; i++) {
        __m128i v = g_v;  // volatile: a real load every iteration
        v = _mm_hadd_epi32(v, v); v = _mm_hadd_epi32(v, v);
        z = _mm_add_epi32(z, _mm_srai_epi32(v, 2));
    }
    unsigned __int64 c = __rdtsc();
    acc += _mm_cvtsi128_si32(z);
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    unsigned __int64 t0 = __rdtsc(); LARGE_INTEGER q0, q1; QueryPerformanceCounter(&q0); Sleep(200); QueryPerformanceCounter(&q1);
    double tscGHz = (double)(__rdtsc() - t0) / ((double)(q1.QuadPart - q0.QuadPart) / f.QuadPart) / 1e9;
    printf("TSC %.2f GHz\n", tscGHz);
    printf("scalar 4-sum + /400 : %.2f TSC ticks = %.2f ns per average\n", (double)(b - a) / N, (double)(b - a) / N / tscGHz);
    printf("SSE hadd x2 + shift  : %.2f TSC ticks = %.2f ns per average  (sink %ld)\n", (double)(c - b) / N, (double)(c - b) / N / tscGHz, acc);
    LONG r0 = (LONG)0, rr; ULONG64 y0, y1; LARGE_INTEGER p0, p1;
    QueryThreadCycleTime(GetCurrentThread(), &y0); QueryPerformanceCounter(&p0);
    for (int i = 0; i < 200; i++) { rr = bat_read(); r0 += rr; }
    QueryPerformanceCounter(&p1); QueryThreadCycleTime(GetCurrentThread(), &y1);
    printf("battery read (IOCTL) : %.1f us wall, %.0f thread cycles each  (rate %ld mW)\n",
           (double)(p1.QuadPart - p0.QuadPart) / f.QuadPart * 1e6 / 200, (double)(y1 - y0) / 200, r0 / 200);
}

// Mean and standard error of "ON block minus the mean of its OFF neighbours".
static double paired(const double *rate, int pairs, double *se) {
    double sum = 0, sq = 0;
    for (int p = 0; p < pairs; p++) {
        double d = rate[2 * p + 1] - 0.5 * (rate[2 * p] + rate[2 * p + 2]);
        sum += d; sq += d * d;
    }
    double mean = sum / pairs;
    *se = pairs > 1 ? sqrt((sq - pairs * mean * mean) / (pairs - 1) / pairs) : 0;
    return mean;
}

static double tsc_hz(void) {  // the kernel's cycle counters tick at this rate
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&a); unsigned __int64 t0 = __rdtsc();
    Sleep(300);
    QueryPerformanceCounter(&b); unsigned __int64 t1 = __rdtsc();
    return (double)(t1 - t0) * f.QuadPart / (double)(b.QuadPart - a.QuadPart);
}

int main(int argc, char **argv) {
    // Same quality of service as wattbar: efficiency cores, low clocks.
    PROCESS_POWER_THROTTLING_STATE pt = { PROCESS_POWER_THROTTLING_CURRENT_VERSION,
        PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION,
        PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION };
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof pt);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const char *mode = argc > 1 ? argv[1] : "null";
    bat_open();
    if (!strcmp(mode, "math")) { math_bench(); return 0; }

    double hz = argc > 2 ? atof(argv[2]) : 1;
    int blk = argc > 3 ? atoi(argv[3]) : 10, pairs = argc > 4 ? atoi(argv[4]) : 12;
    if (hz <= 0 || blk < 1 || pairs < 2) { puts("usage: ebench <mode> <events per second> <block seconds> <pairs> [raw.jsonl]"); return 1; }
    DWORD period = (DWORD)(1000.0 / hz + 0.5);
    emi_open();
    if (!g_nch) { puts("no energy meter on this machine"); return 1; }
    if (!strcmp(mode, "repaint") || !strcmp(mode, "avgsim")) paint_open();
    SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);
    double tsc = tsc_hz();
    printf("mode=%s period=%lums block=%ds pairs=%d power=%s tsc=%.3fGHz\n", mode, period, blk, pairs, on_ac() ? "AC" : "battery", tsc / 1e9);

    HANDLE timer = CreateWaitableTimerW(NULL, FALSE, NULL);
    int nb = 2 * pairs + 1;
    Block *b = calloc(nb, sizeof(Block));
    double *rate = calloc(nb, sizeof(double));
    for (int i = 0; i < nb; i++) { run_block(mode, i & 1, blk * 1000, period, timer, &b[i]); fputc(i & 1 ? '+' : '.', stdout); fflush(stdout); }
    putchar('\n');
    if (g_wnd) DestroyWindow(g_wnd);
    SetThreadExecutionState(ES_CONTINUOUS);

    double sec = 0, ev = 0;
    int acs = 0;
    for (int i = 0; i < nb; i++) { if (i & 1) { sec += b[i].sec; ev += b[i].events; } acs += b[i].ac; }
    if (acs && acs != nb) puts("WARNING: the charger was plugged in or pulled out during the run");
    double hzr = ev / sec, se, m;
    printf("events %.3f/s\n%-22s %9s %18s %20s\n", hzr, "energy", "off W", "delta mW", "per event mJ");
    for (int c = 0; c < g_nch; c++) {
        if (!interesting(g_chname[c])) continue;
        double off = 0;
        for (int i = 0; i < nb; i++) { rate[i] = b[i].j[c] / b[i].sec; if (!(i & 1)) off += rate[i] / (pairs + 1); }
        m = paired(rate, pairs, &se);
        printf("%-22ls %9.3f %+9.1f +-%6.1f", g_chname[c], off, m * 1e3, se * 1e3);
        if (hzr > 0) printf(" %+11.3f +-%6.3f", m / hzr * 1e3, se / hzr * 1e3);
        putchar('\n');
    }
    printf("%-22s %9s %18s %20s\n", "CPU time", "off ms/s", "delta ms/s", "per event ms");
    for (int c = 0; c < NPROC; c++) {
        double off = 0;
        for (int i = 0; i < nb; i++) { rate[i] = b[i].cyc[c] / tsc * 1e3 / b[i].sec; if (!(i & 1)) off += rate[i] / (pairs + 1); }
        m = paired(rate, pairs, &se);
        printf("%-22s %9.3f %+9.3f +-%6.3f", kProc[c], off, m, se);
        if (hzr > 0) printf(" %+11.3f +-%6.3f", m / hzr, se / hzr);
        putchar('\n');
    }

    FILE *o = argc > 5 ? fopen(argv[5], "a") : NULL;
    for (int i = 0; o && i < nb; i++) {  // one line per block, for tools/analyse.py
        fprintf(o, "{\"mode\":\"%s\",\"hz\":%g,\"block\":%d,\"on\":%d,\"ac\":%d,\"sec\":%.4f,\"events\":%u", mode, hz, i, i & 1, b[i].ac, b[i].sec, b[i].events);
        for (int c = 0; c < g_nch; c++) if (interesting(g_chname[c])) fprintf(o, ",\"%ls_J\":%.6f", g_chname[c], b[i].j[c]);
        for (int c = 0; c < NPROC; c++) fprintf(o, ",\"%s_ms\":%.4f", kProc[c], b[i].cyc[c] / tsc * 1e3);
        fputs("}\n", o);
    }
    if (o) fclose(o);
    return 0;
}
