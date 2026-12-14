// probe - find out how Windows can tell us the battery's discharge rate, how
// fresh each answer is, and what asking costs. Run it on battery power.
//
//   probe sources <seconds>   sample both sources every 100 ms, print changes
//   probe cached  <seconds>   only the power manager's cached copy
//   probe wait    <count>     leave one request pending in the driver, time it
//   probe spacing             cost of a forced read against the time between reads

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <cfgmgr32.h>
#include <batclass.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#pragma comment(lib, "cfgmgr32.lib")
#pragma comment(lib, "ntdll.lib")

// What NtPowerInformation(SystemBatteryState) fills in (documented as
// SYSTEM_BATTERY_STATE). Rate is negative while discharging, in mW.
typedef struct {
    BOOLEAN AcOnLine, BatteryPresent, Charging, Discharging, Spare1[3];
    BYTE Tag;
    DWORD MaxCapacity, RemainingCapacity;
    LONG Rate;
    DWORD EstimatedTime, DefaultAlert1, DefaultAlert2;
} BATTERY_STATE;
__declspec(dllimport) LONG __stdcall NtPowerInformation(int, PVOID, ULONG, PVOID, ULONG);

static const GUID kBattery = { 0x72631e54, 0x78a4, 0x11d0, { 0xbc, 0xf7, 0x00, 0xaa, 0x00, 0xb7, 0xb3, 0x2a } };
static HANDLE g_bat;
static ULONG g_tag;
static OVERLAPPED g_ov;
static LARGE_INTEGER g_f, g_t0;

static double ms(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (t.QuadPart - g_t0.QuadPart) * 1000.0 / g_f.QuadPart;
}

static int bat_open(void) {
    WCHAR path[1024];
    if (CM_Get_Device_Interface_ListW((LPGUID)&kBattery, NULL, path, 1024, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS || !path[0]) return 0;
    g_bat = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    if (g_bat == INVALID_HANDLE_VALUE) return 0;
    g_ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    DWORD wait = 0, out;
    DeviceIoControl(g_bat, IOCTL_BATTERY_QUERY_TAG, &wait, sizeof wait, &g_tag, sizeof g_tag, NULL, &g_ov);
    return GetOverlappedResult(g_bat, &g_ov, &out, TRUE) && g_tag;
}

static BOOL status(BATTERY_WAIT_STATUS *ws, BATTERY_STATUS *st) {
    DWORD out;
    ws->BatteryTag = g_tag;
    DeviceIoControl(g_bat, IOCTL_BATTERY_QUERY_STATUS, ws, sizeof *ws, st, sizeof *st, NULL, &g_ov);
    return GetOverlappedResult(g_bat, &g_ov, &out, TRUE);
}

static void sources(int secs, int cached_only) {
    LONG lastC = 0x7fffffff, lastD = 0x7fffffff;
    double costC = 0, costD = 0;
    int n = 0, chC = 0, chD = 0;
    for (; ms() < secs * 1000.0; n++) {
        BATTERY_STATE c;
        double a = ms();
        NtPowerInformation(5 /* SystemBatteryState */, NULL, 0, &c, sizeof c);
        double b = ms();
        costC += b - a;
        if (c.Rate != lastC) { printf("%8.0f ms  cached  %6ld mW\n", a, c.Rate); lastC = c.Rate; chC++; }
        if (!cached_only) {
            BATTERY_WAIT_STATUS ws = { 0 };
            BATTERY_STATUS st = { 0 };
            status(&ws, &st);
            costD += ms() - b;
            if ((LONG)st.Rate != lastD) { printf("%8.0f ms  driver  %6ld mW  %lu mWh\n", b, (LONG)st.Rate, st.Capacity); lastD = (LONG)st.Rate; chD++; }
        }
        Sleep(100);
    }
    printf("samples %d\ncached: %d new values, %.1f us per call\n", n, chC, costC / n * 1000);
    if (!cached_only) printf("driver: %d new values, %.1f us per call\n", chD, costD / n * 1000);
}

static void wait_test(int count) {
    for (int k = 0; k < count; k++) {
        BATTERY_WAIT_STATUS ws = { 0 };
        BATTERY_STATUS a = { 0 }, b = { 0 };
        status(&ws, &a);  // where we are now
        ws.Timeout = (ULONG)-1;
        ws.PowerState = a.PowerState;
        ws.LowCapacity = ws.HighCapacity = a.Capacity;
        double t = ms();
        BOOL ok = status(&ws, &b);
        printf("wait %2d: ok=%d after %5.0f ms  capacity %lu -> %lu mWh  state %lX -> %lX  rate %ld -> %ld mW\n", k, ok, ms() - t,
               a.Capacity, b.Capacity, a.PowerState, b.PowerState, (LONG)a.Rate, (LONG)b.Rate);
        fflush(stdout);
    }
}

static int cmp(const void *a, const void *b) { double x = *(double *)a, y = *(double *)b; return (x > y) - (x < y); }

static void spacing(void) {
    static const int gap[] = { 0, 5, 10, 20, 50, 100, 200, 500, 1000 };
    printf("gap_ms,reads,median_us,p90_us,thread_kcycles\n");
    for (int g = 0; g < 9; g++) {
        int n = gap[g] >= 500 ? 20 : 60;
        double v[60];
        ULONG64 c0, c1, cyc = 0;
        for (int i = 0; i < n; i++) {
            if (gap[g]) Sleep(gap[g]);
            BATTERY_WAIT_STATUS ws = { 0 };
            BATTERY_STATUS st = { 0 };
            QueryThreadCycleTime(GetCurrentThread(), &c0);
            double a = ms();
            status(&ws, &st);
            v[i] = (ms() - a) * 1000;
            QueryThreadCycleTime(GetCurrentThread(), &c1);
            cyc += c1 - c0;
        }
        qsort(v, n, sizeof *v, cmp);
        printf("%d,%d,%.1f,%.1f,%.0f\n", gap[g], n, v[n / 2], v[n * 9 / 10], (double)cyc / n / 1000);
        fflush(stdout);
    }
}

int main(int argc, char **argv) {
    QueryPerformanceFrequency(&g_f);
    QueryPerformanceCounter(&g_t0);
    const char *mode = argc > 1 ? argv[1] : "sources";
    int n = argc > 2 ? atoi(argv[2]) : 30;
    if (!bat_open()) { puts("no battery found"); return 1; }
    SYSTEM_POWER_STATUS ps;
    GetSystemPowerStatus(&ps);
    printf("# probe %s  power=%s  energy_saver=%d\n", mode, ps.ACLineStatus == 1 ? "AC" : "battery", ps.SystemStatusFlag);
    if (!strcmp(mode, "wait")) wait_test(n);
    else if (!strcmp(mode, "spacing")) spacing();
    else sources(n, !strcmp(mode, "cached"));
    return 0;
}
