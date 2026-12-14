# How wattbar works, step by step

This page walks through [`src/wattbar.c`](../src/wattbar.c) from start to finish. You should know basic C: functions, pointers and structs. You don't need any Windows programming experience. Unknown word? Look in the [glossary](GLOSSARY.md).

**Contents:** [1. The big picture](#1-the-big-picture) · [2. Starting up](#2-starting-up-start) · [3. The main loop](#3-the-main-loop) · [4. Asking the battery](#4-asking-the-battery-bat_open-bat_arm-bat_done) · [5. Averaging](#5-averaging-four-readings) · [6. To draw or not to draw](#6-to-draw-or-not-to-draw-update) · [7. Drawing transparent text](#7-drawing-transparent-text-paint) · [8. Living inside the taskbar](#8-living-inside-the-taskbar-attach-layout-on_move) · [9. When to sleep completely](#9-when-to-sleep-completely-ctl_proc) · [10. Life without the C runtime](#10-life-without-the-c-runtime) · [11. Saving power on purpose](#11-saving-power-on-purpose) · [12. Design choices](#12-design-choices)

---

## 1. The big picture

<p align="center"><img src="charts/6-how-it-works.svg" width="100%" alt="Path of a reading from the battery to the taskbar, and the events that wake wattbar"></p>

A simple version of this program would look like this:

```c
while (1) {
    read_battery();
    draw_number();
    sleep(1);          // and again, and again, forever
}
```

That is called **polling**: asking again and again whether something is new. It works, but it wakes the processor even when nothing changed, and it keeps going while the laptop charges or the screen is off.

wattbar is **event-driven** instead. It tells Windows which events it cares about and sleeps until one of them happens.

| Event | Who sends it | What wattbar does |
|---|---|---|
| The battery has a new status | the battery driver | work out the number, maybe draw it |
| One second has passed *(not in the default mode)* | a Windows timer | ask for a fresh reading |
| Charger plugged in or pulled out | Windows power management | stop or start reading |
| Display turned on or off | Windows power management | stop or start reading |
| You clicked the number | Windows | open the menu |
| The tray area moved | the taskbar | move next to it |
| Light or dark theme, or resolution changed | Windows | redraw with the right colour and size |
| The taskbar was created again | Explorer | create the window again |

---

## 2. Starting up: `start()`

➡️ [`start()`](../src/wattbar.c#L457)

A normal C program begins at `main()`. This one begins at `start()`, for a reason explained in [section 10](#10-life-without-the-c-runtime). It does the following, in order:

1. **Read the command line.** Only the first character matters: `q` closes the running copy, `a` turns on averaging, and digits set the seconds between readings.
2. **Make sure only one copy runs.** It creates a *mutex*, an object that all programs of the same login can see by its name. If the name is already taken, another wattbar is running and this one exits.
3. **Ask Windows for low-power treatment** ([section 11](#11-saving-power-on-purpose)).
4. **Create a hidden window** that only receives messages.
5. **Open the battery**, attach to the taskbar and send the first question to the driver.
6. **Enter the main loop** and never leave it.

> **Why does a program that shows one number need two windows?** Windows delivers notifications such as "the power source changed" to a *window*. The hidden one (`g_ctl`) receives those. The visible one (`g_wnd`) lives inside the taskbar and disappears if Explorer crashes. The hidden one survives that and creates a new visible one.

---

## 3. The main loop

➡️ [the end of `start()`](../src/wattbar.c#L506)

```c
for (;;) {
    DWORD r = MsgWaitForMultipleObjectsEx(1, &g_ov.hEvent, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    if (r == WAIT_OBJECT_0) bat_done();                      // the battery answered
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) ...    // window messages
}
```

*(Slightly shortened.)* This one function call waits for **two kinds of things at once**:

- **an event object**, `g_ov.hEvent`, which Windows switches on when the battery driver has answered;
- **window messages**, which carry everything else in the table above.

While it waits, the thread is not running at all. The processor can spend that time in its deepest sleep states.

---

## 4. Asking the battery: `bat_open()`, `bat_arm()`, `bat_done()`

### Opening the battery like a file

➡️ [`bat_open()`](../src/wattbar.c#L272)

In Windows, a device can be opened with the same function as a file: `CreateFileW`. You only need its path, which looks like `\\?\acpi#pnp0c0a#1#{72631e54-…}`. `CM_Get_Device_Interface_ListW` returns the paths of all devices of one kind, and the long number `kBattery` is the official ID of the kind "battery". wattbar uses the first one it finds.

The flag `FILE_FLAG_OVERLAPPED` is the important part. It makes requests **asynchronous**: the call returns at once, and the answer arrives later.

### Asking the question

➡️ [`bat_arm()`](../src/wattbar.c#L291)

The battery driver needs two steps:

1. **Get the tag.** Every battery has a number, its *tag*. If you swap the battery, the tag changes, so nobody can mix up two batteries.
2. **Ask for the status** of that tag. The field `Timeout` decides how:

| `Timeout` | Meaning | Used when |
|---|---|---|
| `0` | "Tell me now." | at the start, and for every timer tick |
| `-1` (= forever) | "Tell me **when you have something new**." | default mode |

The second kind is the trick behind the default mode. The request stays open inside the driver, and wattbar sleeps. No timer is involved.

> **How often does the driver answer?** In our test, after **0.7 to 6.3 seconds**. When *another* program read the battery once per second at the same time, the answers came every **0.5 to 2 seconds**: somebody else's read refreshes the value, and that seems to count as news for everybody who is waiting. The request also has capacity limits (`LowCapacity`, `HighCapacity`), which should hold the answer back until the charge level passes them. On this laptop they did not.

### Receiving the answer

➡️ [`bat_done()`](../src/wattbar.c#L321)

The answer is a `BATTERY_STATUS` struct:

```c
typedef struct {
    ULONG PowerState;   // flags: on AC? discharging? charging?
    ULONG Capacity;     // energy left, in milliwatt-hours
    ULONG Voltage;      // in millivolts
    LONG  Rate;         // power in milliwatts, NEGATIVE while discharging
} BATTERY_STATUS;
```

So `Rate = -6746` means that 6.746 W are leaving the battery. `bat_done()` removes the sign, stores the value, calls `update()` to show it, and calls `bat_arm()` to ask the next question. That closes the circle.

---

## 5. Averaging four readings

➡️ [inside `bat_done()`](../src/wattbar.c#L344)

In averaging mode, a timer asks for a fresh reading once per second. The readings are added up, and every fourth one produces an average. `g_n` is the group size: 4 for averages and 1 for "every second", so both use the same code:

```c
g_sum += mw;                                // add this reading
if (++g_cnt < g_n && g_shown)               // fewer than 4 so far?
    show = FALSE;                           //   then keep the old number on screen
else {
    g_mw = (g_sum + g_cnt / 2) / g_cnt;     // the average, rounded
    g_sum = g_cnt = 0;                      // start the next group
}
```

Two details are worth learning from:

- **`+ g_cnt / 2` rounds correctly.** Dividing whole numbers in C cuts off the rest: `7 / 4` is `1`. Adding half of the divisor first gives normal rounding: `(7 + 2) / 4` is `2`.
- **`&& g_shown` makes the first number appear at once.** If nothing is on screen yet, the first reading is shown immediately, and you don't have to wait 4 seconds.

<p align="center"><img src="charts/4-timeline.svg" width="100%" alt="Readings once per second and the stepped average shown by wattbar"></p>

> **Should this use special CPU instructions?** We tried. Adding 4 numbers and dividing takes **1.1 nanoseconds** in plain C. A version with SSE instructions took 1.3 ns, probably because it has to move the numbers around first. One battery read takes about half a million times longer than either. **Measure before you optimise, and optimise the part that takes the time.**

---

## 6. To draw or not to draw: `update()`

➡️ [`update()`](../src/wattbar.c#L210)

`update()` turns milliwatts into tenths of a watt and then decides:

```c
UINT t = (g_mw + 50) / 100;                                // 6746 mW -> 67 -> "6.7w"
UINT diff = t > g_shownT ? t - g_shownT : g_shownT - t;    // distance to the number on screen
if (g_dirty || !g_shown || !g_len || diff >= REPAINT_STEP) // REPAINT_STEP is 2, so 0.2 W
    ... paint();
```

`g_dirty` means that the picture is out of date for another reason, for example a new theme.

The comparison is made with the number **on screen**, not with the previous reading. That matters: if the power creeps up by 0.1 W each time, every single step is too small, but after two steps the distance to the screen is 0.2 W and the number is redrawn. The display can never be wrong by more than about 0.15 W because of this rule.

> **Why `t - g_shownT` twice?** Both are *unsigned*, so they cannot be negative. `67 - 69` would not give `-2` but about 4.29 billion. Subtracting the smaller from the larger avoids the trap.

Then the number is turned into text by hand, digit by digit, because `sprintf` belongs to the C runtime, which this program doesn't have.

---

## 7. Drawing transparent text: `paint()`

➡️ [`paint()`](../src/wattbar.c#L177)

The text has smooth edges, and the taskbar must show through around them. That needs a picture with an **alpha channel**: each pixel stores not only red, green and blue, but also how *opaque* it is.

GDI, the old Windows drawing library, cannot write alpha. So `paint()` uses a trick with three steps:

1. **Fill the picture with black and draw the text in white.** The edge of a letter becomes grey. A pixel that the letter covers halfway gets the value 128 of 255. The brightness *is* the coverage.
2. **Turn brightness into opacity,** one pixel at a time:

   | Taskbar | Formula | A half-covered pixel becomes |
   |---|---|---|
   | dark, white text | `(p & 0xFF) * 0x01010101 \| 0x01000000` | `0x81808080`: half opaque, white |
   | light, black text | `(p & 0xFF) << 24 \| 0x01000000` | `0x81000000`: half opaque, black |

   Multiplying by `0x01010101` copies one byte into all four. White at half opacity is stored as `0x80` and not `0xFF`, because Windows wants colours already multiplied by their opacity (*premultiplied alpha*). The last part, `| 0x01000000`, makes the number [clickable](#the-click-menu-choose_mode).
3. **Hand the picture to Windows** with `UpdateLayeredWindow`. From here the **DWM**, the part of Windows that puts all windows together into the final image, does the blending on the graphics chip.

Step 3 is where the energy goes. The picture has only about 1,200 pixels, but the graphics chip has to wake up to show it: [about 72 mJ per redraw](MEASUREMENTS.md#4-results), when redraws are 3 seconds apart.

---

## 8. Living inside the taskbar: `attach()`, `layout()`, `on_move()`

➡️ [`attach()`](../src/wattbar.c#L252) · [`layout()`](../src/wattbar.c#L156) · [`on_move()`](../src/wattbar.c#L239)

The taskbar is a window too. Its internal name is `Shell_TrayWnd`, and the area with the clock and the icons is called `TrayNotifyWnd`. wattbar finds both by name and creates its own window as a **child** of the taskbar:

```c
g_wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_NOPARENTNOTIFY,
                        CLS_WND, NULL, WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 1, 1, g_tray, ...);
```

| Flag | Meaning |
|---|---|
| `WS_CHILD` | lives inside the taskbar, and moves and hides together with it |
| `WS_EX_LAYERED` | may be partly transparent |
| `WS_EX_NOACTIVATE` | never takes the keyboard focus away from your program |

When the tray area gets wider, for example because a new icon appears, the number has to move left. Checking the position again and again would be polling, so wattbar asks for a notification with `SetWinEventHook`: *"call `on_move()` when something in the taskbar's thread changes its position"*.

### The click menu: `choose_mode()`

➡️ [`choose_mode()`](../src/wattbar.c#L396) · [`set_mode()`](../src/wattbar.c#L384) · [`remember()`](../src/wattbar.c#L371)

Windows sends a `WM_LBUTTONDOWN` message when you click the number. `choose_mode()` then creates a menu, waits for your choice and destroys the menu again. `set_mode()` changes two variables, `g_readMs` and `g_n`, and `remember()` writes the choice into the start-up entry, so that it survives a restart.

There is one trap. Windows gives a click on a **fully transparent** pixel to the window below, and most of the number's window is transparent. You would have to hit a digit exactly. So `paint()` gives every pixel an opacity of at least 1 out of 255: you can't see it, but you can click it.

**What does waiting for a click cost?** Nothing: the main loop already waits for window messages. Two [test copies](../benchmark/results/2026-12-14/switch-wakeups.csv), one without and one with the menu, both woke up 80 times in 40 quiet seconds.

> **Is this allowed?** It uses only public functions, but Microsoft doesn't promise that the internal names stay the same. A future Windows update could break it.

---

## 9. When to sleep completely: `ctl_proc()`

➡️ [`ctl_proc()`](../src/wattbar.c#L415)

On AC power there is nothing to show, and with the display off there is nobody to look. `active()` combines the two:

```c
static BOOL active(void) { return g_displayOn && !g_ac; }
```

When `active()` becomes false, the open request is cancelled (`CancelIoEx`) and the timer is stopped. When it becomes true again, old readings are thrown away and a fresh one is requested. Windows reports both changes by itself after `RegisterPowerSettingNotification`.

**Check:** with the charger plugged in, a test copy with counters woke up twice while starting. In the rest of the 15-second test it did not wake up again and drew nothing. The display-off case has not been tested.

---

## 10. Life without the C runtime

A normal C program contains the **C runtime** (CRT): `printf`, `malloc`, and the code that runs before `main()`. wattbar uses Windows functions directly and leaves the CRT out. That has consequences:

| Missing | Replacement |
|---|---|
| `main()` and its start-up code | the linker starts at our own `start()`, and `ExitProcess(0)` ends the program |
| `argc`, `argv` | `GetCommandLineW()`, read by hand |
| `malloc`, `free` | `HeapAlloc`, `HeapFree` |
| `sprintf` | a small loop that writes the digits |
| `memset`, `memcpy` | two one-line functions at the top of the file |

The last row surprises most people. The program hardly calls `memset`, but the *compiler* adds calls to it on its own, for example for `WNDCLASSW wc = { 0 };`. Without a CRT, the linker then complains that `memset` is missing.

The result is a 13 KB program that needs only five system libraries. Every Windows installation has them.

---

## 11. Saving power on purpose

| Technique | Where | What it does |
|---|---|---|
| **EcoQoS** | `SetProcessInformation` in `start()` | Tells Windows that this program is never in a hurry, so it can run on the efficient cores at a low clock speed |
| **Coalescable timer** | `SetCoalescableTimer` in `timer_sync()` | Lets Windows delay a tick by up to 10 %, so that it can serve several programs with one wake-up |
| **The 0.2 W rule** | `update()` | Skips redraws that would hardly change anything |
| **Complete stop** | `active()` | No requests and no timer on AC power or with the display off |
| **Small memory** | `SetProcessWorkingSetSize` in `bat_done()` | Gives start-up memory back after the first reading |

The effect of these techniques was not measured one by one, except for the [0.2 W rule](MEASUREMENTS.md#5-the-02-w-rule).

---

## 12. Design choices

| Choice | Alternatives | Reason |
|---|---|---|
| **C** | C++, Rust, assembly, C# | All of them could do it. C talks to Windows directly and makes a tiny file. Assembly would save nothing, because nearly all the time is spent inside Windows. C# would load the .NET runtime |
| **Battery driver** | the power manager's cached value (`NtPowerInformation`) | Asking the cache takes 14 µs instead of 314 µs. But when wattbar was not reading, the cached value changed only about every 8 s |
| **Own request** | reading the value from [G-Helper](https://github.com/seerge/g-helper) | G-Helper asks the same driver with the same request (checked in its source code, commit `9ab7cc3`), so going through it would only add a step |
| **Child of the taskbar** | a separate window on top | It hides with the taskbar and needs no extra checks |
| **No settings window** | a menu | Two modes fit into one command-line word |

**Next:** [what all this costs, measured](MEASUREMENTS.md)
