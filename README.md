<div align="center">

<img src="docs/charts/0-hero.svg" alt="wattbar: battery drain in watts on the Windows 11 taskbar. 13 KB program, 0.05% of one CPU core, about 0.02 W" width="100%">

<br>

![Platform](https://img.shields.io/badge/Windows%2011-x64-0078D4?logo=windows)
![Language](https://img.shields.io/badge/language-C-A8B9CC?logo=c&logoColor=white)
![Size](https://img.shields.io/badge/exe-13%20KB-1E7B34)
![Dependencies](https://img.shields.io/badge/dependencies-none-1E7B34)
![Code](https://img.shields.io/badge/source-1%20file%20·%20520%20lines-6E40C9)
![Admin](https://img.shields.io/badge/administrator%20rights-not%20needed-6E40C9)
[![License](https://img.shields.io/badge/license-PolyForm%20Noncommercial%20·%20CC%20BY--NC%204.0-555555)](COPYRIGHT.md)

**A tiny Windows program that shows how many watts your laptop is drawing from its battery,<br>right on the taskbar, and a careful measurement of what showing it costs.**

<img src="docs/images/taskbar.png" width="620" alt="Screenshot: the number 8.1w on the Windows 11 taskbar, left of the tray icons and the clock">

<sub>A real screenshot. <code>8.1w</code> is wattbar; everything right of it is Windows.</sub>

</div>

---

## ⚡ In 30 seconds

| Question | Answer |
|---|---|
| **What is it?** | One number next to the clock, such as `6.7w`: the power leaving your battery right now. Lower means longer battery life |
| **When does it show?** | Only **on battery**. While the laptop charges, the number disappears and wattbar stops reading |
| **Where does the number come from?** | Straight from the **Windows battery driver**. No other program is needed |
| **How big is it?** | **13 KB**. One C file, no libraries to install, not even the C runtime |
| **How much CPU does it use?** | **30 ms per minute**, or **0.05 % of one core** (averaging mode, on battery, measured for 60 s) |
| **How much power does it use?** | Best estimate **about 0.02 W**, or roughly **2 minutes** out of a 9.7-hour charge. See [Results](#-results) |
| **Honesty clause** | That power figure comes from the **GPU meter**. The meter for the whole chip is too noisy to confirm a change this small, so "less than 0.05 W" is **likely, not proven** |

> **New to programming Windows?** Start with [How it works](#-how-it-works) below, then read [`docs/HOW_IT_WORKS.md`](docs/HOW_IT_WORKS.md), which goes through the code piece by piece. Every technical term is explained in [`docs/GLOSSARY.md`](docs/GLOSSARY.md).

---

## 🚀 Quick start

You need a laptop with 64-bit Windows 11 and, to compile, [Visual Studio](https://visualstudio.microsoft.com/downloads/) or the free *Build Tools for Visual Studio* with the **"Desktop development with C++"** option ticked.

**1. Get the code and compile it.** Compiling takes a few seconds and creates `wattbar.exe`.

```powershell
git clone https://github.com/XEF2ZQ/wattbar
cd wattbar
.\build.cmd
```

**2. Start it now and at every login.** No administrator rights needed.

```powershell
powershell -ExecutionPolicy Bypass -File install.ps1 -Mode avg
```

**3. Unplug the charger.** The number appears within a few seconds. Click it to choose between 4-second averages and a new number every second. If it doesn't, see [Troubleshooting](#-troubleshooting).

**To remove it,** run this and then delete the folder:

```powershell
powershell -ExecutionPolicy Bypass -File install.ps1 -Uninstall
```

<details>
<summary><b>What exactly does <code>install.ps1</code> change on my computer?</b></summary>
<br>

One registry value, and nothing else. Windows starts every program listed under this key when you log in:

```
HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run
    wattbar = "C:\path\to\wattbar.exe" avg
```

The last word is the mode. Switching by click updates it. `-Uninstall` deletes the value. `-ExecutionPolicy Bypass` applies only to this one command; it lets PowerShell run a script that is not digitally signed. The script is about 35 lines, so read it first.

Don't move the folder after installing, because the registry value contains its full path. If you do move it, run `install.ps1` again.
</details>

---

## 🎛️ Click the number to switch

**Left-click the number** and pick how you want it shown. A check mark shows the current choice, and wattbar remembers it for the next login.

<p align="center"><img src="docs/images/menu.png" width="287" alt="The menu above the number, with the entries Every second (checked) and 4-second average"></p>

| | 🟦 **Every second** | 🟥 **4-second average** | ⬜ **When the driver has news** |
|---|---|---|---|
| **Set it with** | a click, or `-Mode 1` | a click, or `-Mode avg` | `install.ps1` without `-Mode` |
| **Reads the battery** | once per second | once per second | when the driver reports: after 0.7 to 6.3 s in our test |
| **What you see** | the latest reading | the average of the last 4 readings | the latest reading |
| **Best for** | seeing changes at once | a calmer, steadier number | the lowest possible overhead |

> **What does the switch itself cost?** Nothing while you don't touch it. Windows delivers a click as a message, so wattbar doesn't have to look for one. Counted over 40 quiet seconds, the versions with and without the menu both woke up **80 times**: twice per reading. Work happens only while the mouse is on the number or the menu is open.

All modes follow the **0.2 W rule**: the number is redrawn only when it has moved by at least 0.2 W. Small wobbles such as 6.7 → 6.8 → 6.7 are ignored, because [drawing is the expensive part](#1-redraws-are-what-the-power-meter-sees).

<p align="center"><img src="docs/charts/4-timeline.svg" width="100%" alt="One reading per second falling from 8.3 to 6.8 watts, and the stepped 4-second average that wattbar shows"></p>

**How to read it:** each grey dot is one reading. Every fourth dot completes a group, and the red line steps to the group's average. After 28 s the average still falls slightly, but by less than 0.2 W, so the number stays at `6.9w` and nothing is redrawn.

---

## 🧠 How it works

<p align="center"><img src="docs/charts/6-how-it-works.svg" width="100%" alt="Path of a reading: battery, battery driver, wattbar.exe, DWM, taskbar. Below: the six events that wake wattbar"></p>

Most programs that show a live value do this: *wait a bit, read, draw, repeat*. wattbar turns that around: **do nothing until Windows says that something happened.**

**Step 1: ask the battery driver, and leave the question open.** A *driver* is the part of Windows that talks to a piece of hardware. Programs send it requests with a function called `DeviceIoControl`. The battery driver accepts an unusual one: *"tell me the battery status, but only once you have a new one"*. wattbar sends that request and goes to sleep.

```c
g_ws.Timeout = (ULONG)-1;                             // "I can wait forever"
DeviceIoControl(g_bat, IOCTL_BATTERY_QUERY_STATUS,    // the question
                &g_ws, sizeof g_ws,                   // its details
                &g_out, sizeof g_out,                 // the answer goes here, later
                NULL, &g_ov);                         // g_ov holds an event: our alarm clock
```

**Step 2: sleep.** The whole program is one loop around one line. `INFINITE` means there is no time limit, so a sleeping wattbar uses no CPU at all.

```c
MsgWaitForMultipleObjectsEx(1, &g_ov.hEvent, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
```

**Step 3: wake up and do the maths.** The driver answers in **milliwatts**, with a minus sign while the battery drains: `-6746`. wattbar drops the sign, averages if asked to, and rounds to tenths of a watt: `6.7`.

**Step 4: draw, if it is worth it.** If the number moved by 0.2 W or more, wattbar draws it into a small transparent picture, 38 × 32 pixels on the test laptop, and hands that to Windows. Then back to step 1.

> **Why is the number part of the taskbar, not on top of it?** wattbar's window is a *child* of the taskbar window. Children move, hide and show together with their parent, so the number disappears by itself when a video goes full screen. A separate window "on top" would have to check for that all the time.

➡️ **The full walkthrough, with line numbers:** [`docs/HOW_IT_WORKS.md`](docs/HOW_IT_WORKS.md)

---

## 🏁 Results

The question was: **does showing the number cost more than 0.05 W?** A tool that reports battery drain should not cause much of it.

### 1. Redraws are what the power meter sees

<p align="center"><img src="docs/charts/1-gpu-cost.svg" width="100%" alt="Extra GPU power: nothing, reads and wakeups within noise; one redraw every 3 seconds 22.5 mW; 10 redraws per second 241.8 mW"></p>

**How to read the chart:** the laptop switched between doing nothing and doing one kind of work, 12 times per row. A bar shows how much *extra* power the graphics chip used during the work. The **±** is the uncertainty. **▲ measured** means the change is more than twice its uncertainty; **≈ within noise** means it could be pure chance.

**What it means:**
- **One redraw every 3 seconds costs about 0.02 W** on the graphics chip: **22.5 ± 5.3 mW**, or **72 ± 17 mJ** for each redraw.
- **Ten redraws per second cost 242 mW**, which is only about 24 mJ each. A likely reason: after a pause the graphics chip has to wake up first, and frequent redraws share that wake-up.
- **So the cheapest redraw is the one you skip**, and that is why the 0.2 W rule exists.
- **"1 per second" is not cheaper than "one every 3 seconds".** It only looks that way: the two bars differ by 7 ± 8 mW, which is within noise.
- **Reading the battery did not show up on any meter,** even at 50 reads per second. Reading is CPU work, so the meter to look at is the whole-chip one: −1.6 ± 65.6 mW. wattbar reads 50 times less often.

### 2. The 0.2 W rule skips 22 to 57 % of the redraws

<p align="center"><img src="docs/charts/3-redraw-limiter.svg" width="100%" alt="Redraws in 39 seconds with and without the 0.2 W rule: 10 vs 23, 6 vs 9, 7 vs 9"></p>

The same 39 seconds of recorded readings, replayed through wattbar's rules. The rule helps most when every reading is shown (**23 → 10**). Averaging already removes most of the wobble, so there it saves less (**9 → 7**).

### 3. Does it stay under 0.05 W?

| Scenario | Redraws | GPU cost | Answer |
|---|---|---|---|
| A new number **every 3 s** | 0.33 per second | **+22.5 ± 5.3 mW** 📏 measured | Probably under 0.05 W |
| **4 s averages** (`avg`) | at most 0.25 per second | **≈ 18 mW** 🔮 calculated: 0.25 × 72 mJ | Probably under 0.05 W |
| **4 s averages + 0.2 W rule** | 0.18 per second in the replay | **≈ 13 mW** 🔮 calculated: 0.18 × 72 mJ | Probably under 0.05 W |

CPU time comes on top, but there is little of it: **0.5 ms per second** for wattbar itself.

**In battery life:** at 7.5 W, this laptop's 72.4 Wh battery lasts 9.7 hours. An extra 22.5 mW shortens that by **about 2 minutes**.

> **Why only "probably"?** For the same 3-second test, the whole-chip meter said **+46.8 ± 25.1 mW**. That range reaches from about zero to well above 0.05 W, so this meter can neither confirm nor rule out the limit. The panel's own power was not measured at all.

<details>
<summary><b>More charts:</b> how small a change each meter can see · how long one battery read takes</summary>
<br>
<p align="center"><img src="docs/charts/2-meter-noise.svg" width="100%" alt="Smallest visible change: GPU meter 13 mW, package 70, CPU 90, socket 153, system 171"></p>

Before trusting a measurement, run it with **nothing** to measure. Whatever it reports then is noise. Only the GPU meter was quiet enough to see 50 mW.

<p align="center"><img src="docs/charts/5-read-cost.svg" width="100%" alt="One battery read: 27 microseconds back to back, 673 microseconds when one second apart; CPU time about 80 microseconds"></p>

A read that comes 1 s after the previous one takes **0.67 ms** until the answer arrives, but only about **0.08 ms** of that is work for the thread that asks. The rest is waiting, presumably for the driver and the battery hardware.
</details>

**All numbers, the method and the mistakes made along the way:** [`docs/MEASUREMENTS.md`](docs/MEASUREMENTS.md)

---

## 🔧 Build configuration

[`build.cmd`](build.cmd) finds Visual Studio, then runs the compiler (`cl`) and the linker (`link`) once each.

| Setting | What it does | Why |
|---|---|---|
| `/O1` | Optimise for **small size** | The program sleeps nearly all the time, so speed hardly matters |
| `/NODEFAULTLIB`, `/ENTRY:start`, `/Zl` | Leave out the **C runtime** and start at our own function | No `printf` or `malloc` is needed. Keeps the program at 13 KB |
| `/GS-`, `/Gs1000000` | No stack-protection helpers | Both need the C runtime |
| `/W4 /WX` | Strict warnings, and every warning stops the build | Catches mistakes early |
| `/MANIFEST:EMBED` | Puts [`wattbar.manifest`](src/wattbar.manifest) into the program | Tells Windows that it handles display scaling itself, and unlocks transparent child windows |

**Why C and not assembly?** Assembly would not save power here. The program is asleep nearly all the time, and what remains is spent inside Windows: in the driver, the window system and the graphics chip. Even a "4 numbers → 1 average" calculation takes **1.1 ns** in plain C, and a version with special CPU instructions (SSE) was slightly *slower* at 1.3 ns.

---

## 🩺 Troubleshooting

| What you see | What to do |
|---|---|
| **No number** | Is the charger unplugged? wattbar hides while charging. Otherwise check in Task Manager → Details that `wattbar.exe` is running |
| **`cannot open file 'wattbar.exe'` while building** | The program is still running, so Windows has locked the file. Run `.\wattbar.exe quit` and build again |
| **`Visual Studio … was not found`** | Open the *Visual Studio Installer*, choose *Modify* and tick *Desktop development with C++* |
| **The number differs from another tool** | The battery reports a new value about once per second, and tools read at different moments. Averaging mode also lags by up to 4 s |
| **It no longer starts at login** | The folder was probably moved. Run `install.ps1` again |

---

## 🎓 Try changing something

Good first experiments. After each one, run `.\wattbar.exe quit`, then `.\build.cmd`, then `install.ps1` again.

| Idea | Where | Level |
|---|---|:---:|
| Make the text bigger | `FONT_PT 9` in [`wattbar.c`](src/wattbar.c#L38) | 🟢 |
| Redraw at every 0.1 W | `REPAINT_STEP 2` → `1` | 🟢 |
| Average over 10 s | `AVG_N 4` → `10`, and the menu text in `choose_mode()` | 🟢 |
| Show `W` instead of `w` | the line `g_text[n++] = L'w';` in `update()` | 🟢 |
| Turn the number red above 15 W | `paint()`: each pixel is `0xAARRGGBB` | 🟡 |
| Also show the charging power | `discharging()` and `active()` decide when to hide | 🟠 |

---

## ⚠️ Limitations

- **Tested on one laptop:** ASUS ROG Zephyrus G16 (GA605WI), Ryzen AI 9 HX 370, Radeon 890M, Windows 11 build 26300, at 100 % scaling.
- **The energy tests ran with the charger plugged in.** A repeat on battery was too noisy to use, because the laptop was busy with other programs. Those results are [published too](benchmark/results).
- **Not tested yet:** restarting Explorer, hiding in full screen, moving aside for new tray icons, switching to the light theme, changing the display scaling, the pause while the display is off, and reading intervals other than one second (`wattbar.exe 5`). The code is written to handle all of them, but nobody has watched it do so.
- **Only the first battery is read,** and only the main taskbar shows the number.
- **It is not an official taskbar feature.** Windows 11 has no supported way to add text there. wattbar finds the taskbar by its internal window names, and a Windows update could change those.
- **Memory can grow.** It used 1 MB shortly after starting and 10 MB about six hours later. By then Windows had loaded its accessibility libraries into the program, which is the likely reason.
- **No ready-made `.exe` is offered here.** Build it yourself, so that you know what you run.

---

## 📁 Repository map

```
src/
  wattbar.c          the whole program, with comments
  wattbar.manifest   tells Windows which features the program supports
build.cmd            compile: build.cmd · build.cmd trace · build.cmd bench
install.ps1          start at login · change the mode · uninstall
docs/
  HOW_IT_WORKS.md    the code explained step by step
  MEASUREMENTS.md    method, every result, and what went wrong
  GLOSSARY.md        the technical terms in plain words
  charts/ images/    pictures used on these pages
benchmark/
  probe.c            how does the battery driver behave?
  ebench.c           how much energy does each kind of work cost?
  results/           raw output of every test, by date
tools/
  make_charts.py     draws every chart from benchmark/results
```

## 🔁 Reproduce

```powershell
.\build.cmd bench                                      # build the two test programs
.\benchmark\probe.exe sources 30                       # how often does the battery value change?
.\benchmark\probe.exe spacing                          # how long does one read take?
.\benchmark\ebench.exe null 1 10 12                    # control test: how noisy is this machine?
.\benchmark\ebench.exe repaint 0.3333 15 12            # cost of one redraw every 3 s (about 6 min)
python tools\make_charts.py                            # redraw the charts from the published results
```

Run `probe` on battery power. For `ebench`, close other programs and don't touch the laptop: anything that moves on the screen adds noise.

---

<div align="center">

**A personal project.** Not affiliated with ASUS, AMD or Microsoft.<br>
<b>© 2026 Peter Gabor Kosanyi</b> · code: <a href="LICENSE.md">PolyForm Noncommercial 1.0.0</a> · docs, charts and data: <a href="LICENSE-DOCS.txt">CC BY-NC 4.0</a> · commercial use by licence only. <a href="COPYRIGHT.md">Details</a>

</div>
