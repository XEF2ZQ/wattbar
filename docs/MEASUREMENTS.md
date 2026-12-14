# Measurements: what does showing the number cost?

**Question:** does wattbar add more than **0.05 W** to the battery drain?
**Short answer:** probably not. The best estimate is **about 0.02 W**. The meters in this laptop are not precise enough to prove it.

This page contains the method, every result, and the mistakes made along the way. Raw output: [`benchmark/results/`](../benchmark/results). Unknown word? See the [glossary](GLOSSARY.md).

**Contents:** [1. Units](#1-units-in-one-minute) · [2. Method](#2-method) · [3. Noise](#3-how-noisy-is-the-measurement) · [4. Results](#4-results) · [5. The 0.2 W rule](#5-the-02-w-rule) · [6. How the battery driver behaves](#6-how-the-battery-driver-behaves) · [7. The running program](#7-the-running-program) · [8. Battery life](#8-what-it-means-for-battery-life) · [9. What went wrong](#9-what-went-wrong) · [10. Open questions](#10-open-questions)

---

## 1. Units in one minute

| Unit | Measures | Example |
|---|---|---|
| **Watt (W)** | how *fast* energy is used | this laptop on battery: about 7 W |
| **Milliwatt (mW)** | 1/1000 of a watt | the limit here: 0.05 W = 50 mW |
| **Joule (J)** | an *amount* of energy | 1 W for 1 second = 1 J |
| **Millijoule (mJ)** | 1/1000 of a joule | one redraw: about 72 mJ |
| **Watt-hour (Wh)** | a large amount of energy | this battery: 72.4 Wh when full |

Useful formula: **power = energy per event × events per second.** One redraw of 72 mJ every 4 seconds is 72 × 0.25 = 18 mW.

---

## 2. Method

**Machine:** ASUS ROG Zephyrus G16 (GA605WI), Ryzen AI 9 HX 370, Radeon 890M, Windows 11 build 26300, Balanced power plan.

**Meters:** processors contain energy counters. Windows makes them available through the *Energy Meter Interface* (EMI). The test program [`ebench.c`](../benchmark/ebench.c) reads them directly.

**The problem:** the laptop uses about 7 W, and that changes all the time. We are looking for 0.02 W.

**The solution: ON/OFF blocks.**

```
 OFF   ON   OFF   ON   OFF   ON   OFF  ...
 10 s  10 s 10 s  10 s
       └── compared with the average of the OFF blocks on both sides
```

If the laptop slowly gets warmer, both neighbours together contain that drift, and it cancels out. Each test has 12 such comparisons. Their average is the result, and their spread gives the **standard error**, written after the ±.

**When is a change real?** Here, when it is **more than twice its standard error**. That is marked ▲ **measured**; everything else is ≈ **within noise**.

**Each ingredient was tested alone, and faster than in real use,** so that small costs add up to something visible: 50 battery reads per second instead of 1, and 10 redraws per second instead of 0.25.

---

## 3. How noisy is the measurement?

The most important test is the one where **nothing** happens in the ON blocks. It should report zero. What it reports instead is noise.

<p align="center"><img src="charts/2-meter-noise.svg" width="100%" alt="Smallest visible change per meter: GPU 13 mW, package 70, CPU 90, socket 153, system 171"></p>

Only the **GPU meter** can see changes below 50 mW, because the graphics chip is almost idle (0.06 W). The other meters include the whole processor, which is always busy with something.

---

## 4. Results

<p align="center"><img src="charts/1-gpu-cost.svg" width="100%" alt="Extra GPU power for each kind of work"></p>

All values are **extra milliwatts ± standard error**, with the charger plugged in and 12 block pairs per test. Bold means ▲ measured.

| Work | Rate | GPU | Package (RAPL) | CPU | Socket | System |
|---|---:|---:|---:|---:|---:|---:|
| nothing (control) | 0 | +0.1 ± 6.7 | +33.9 ± 35.1 | +47.4 ± 45.0 | +93.7 ± 76.3 | +49.2 ± 85.6 |
| battery read | 49.86 /s | −4.1 ± 3.1 | −1.6 ± 65.6 | −34.9 ± 75.8 | −66.5 ± 84.4 | −181.4 ± 121.1 |
| empty wakeup | 49.93 /s | −0.5 ± 1.8 | +44.6 ± 37.1 | −10.2 ± 23.5 | −44.7 ± 247.6 | +104.0 ± 176.4 |
| redraw | 0.31 /s | **+22.5 ± 5.3** | +46.8 ± 25.1 | +49.1 ± 31.5 | +8.3 ± 76.2 | +79.1 ± 78.1 |
| redraw | 0.94 /s | **+15.4 ± 6.0** | −521.4 ± 357.0 | −620.8 ± 401.4 | −560.1 ± 341.2 | −646.7 ± 571.8 |
| redraw | 9.96 /s | **+241.8 ± 6.6** | +58.4 ± 30.4 | +64.1 ± 40.2 | +54.9 ± 70.8 | +376.9 ± 197.9 |

**Energy for one redraw (GPU meter):**

| Redraws per second | Energy each |
|---:|---:|
| 0.31 | 72 ± 17 mJ |
| 0.94 | 16 ± 6 mJ |
| 9.96 | 24.3 ± 0.7 mJ |

**What this tells us**

- **Redraws cost graphics power.** At 10 per second the effect is 36 times larger than its uncertainty.
- **A lone redraw seems to cost more than one of many.** The likely mechanism: a sleeping graphics chip has to be woken first. The low-rate values have large uncertainties, so the exact factor is unknown.
- **The one-per-second row is odd.** It shows *less* GPU power than one redraw every 3 seconds, and its other meters are the noisiest of all tests. The two GPU values differ by less than their combined uncertainty, so this can be chance.
- **Battery reads and wakeups cost too little to see.** For reads, the package meter allows at most about 2.6 mJ each (twice the standard error). At one read per second, that would be 2.6 mW. This limit was found with the charger plugged in and reads 20 ms apart. Reads that are 1 s apart take longer ([section 6](#6-how-the-battery-driver-behaves)), so it is a guide, not a guarantee.

**Estimates for real use** (🔮 calculated from the numbers above)

| Scenario | Redraws | GPU cost |
|---|---|---:|
| new number every 3 s | 0.33 /s | +22.5 ± 5.3 mW (📏 measured) |
| 4 s averages, every one drawn | 0.25 /s | 0.25 × 72 ≈ 18 mW |
| 4 s averages with the 0.2 W rule | 7 in 39 s | 0.18 × 72 ≈ 13 mW |

CPU time adds a little: 0.5 ms per second for wattbar ([section 7](#7-the-running-program)), plus about 1 ms per redraw in DWM (from a short separate check). Even if a busy core used 5 W, which is an assumption, all of it together would be less than 5 mW.

### The same test on battery: no usable result

On December 14 the control and the 3-second test were repeated on battery. Other programs were busy at the same time, and all processes together used 0.6 to 1.0 s of CPU time per second. The noise was five to eight times higher than before:

| Work | GPU | Package |
|---|---:|---:|
| nothing (control) | +58.8 ± 54.4 mW | +94.0 ± 192.1 mW |
| redraw every 3 s | −74.6 ± 48.8 mW | −413.3 ± 218.5 mW |

A redraw does not *save* 75 mW. This only shows that the test could not see anything that day.

---

## 5. The 0.2 W rule

wattbar redraws only if the number moved by at least 0.2 W. To see what that saves, 39 recorded readings were replayed through the program's rules (in [`tools/make_charts.py`](../tools/make_charts.py)):

<p align="center"><img src="charts/3-redraw-limiter.svg" width="100%" alt="Redraws with and without the rule"></p>

| Shown value | Without the rule | With it | Saved |
|---|---:|---:|---:|
| every reading | 23 | 10 | 57 % |
| every 4th reading | 9 | 6 | 33 % |
| 4 s averages | 9 | 7 | 22 % |

In these 39 seconds the power fell steadily from 8.3 to 6.8 W. With steady power there would be fewer redraws in every row.

---

## 6. How the battery driver behaves

Measured with [`probe.c`](../benchmark/probe.c) on battery power.

**The value changes about once per second.** Reading more often returns the same number again.

**Two ways to ask:**

| Source | Time per call | New values |
|---|---:|---|
| the driver (`IOCTL_BATTERY_QUERY_STATUS`) | 314 µs | about 1 per second |
| the power manager's cache (`NtPowerInformation`) | 14 µs | about every 8 s by itself, but about 1 per second while something else reads the driver |

**How long one read takes:**

<p align="center"><img src="charts/5-read-cost.svg" width="100%" alt="Read time against the pause since the previous read"></p>

Two reads directly after each other: the second takes 27 µs, probably answered from memory. After a pause of one second: 673 µs. The thread's own CPU time stays near 80 µs, so the rest is waiting.

**The request that waits for news** (the default mode) was answered after:

| Situation | Waiting times (ms) |
|---|---|
| December 10 | 4618, 702, 6297, 1744, 3260, 4776, 2220, 5813 |
| December 14, while another program read once per second | 493, 1007, 2000, 2003, 1001, 1008, 1019, 1006, 996, 704, 1317, 1005, 2001, 1408 |

So anybody's read seems to wake everybody who waits. Who triggered the answers on December 10 is unknown: it can be the battery's firmware, Windows or another program.

---

## 7. The running program

*Measured with version 1, before the click menu was added.*

**Averaging mode, on battery, 60 seconds** (the copy in daily use, after 5.8 hours):

| What | Value |
|---|---:|
| CPU time | 30.2 ms per minute, 0.05 % of one core |
| Thread switches | 733 per minute, about 12 per second |
| Memory (working set / private) | 10.1 MB / 2.2 MB |
| Threads | 4: one by wattbar, three started by Windows libraries |

Two things were not expected. There are **more thread switches** than one read per second explains. And the **memory grew**: a fresh copy used 1.0 MB. Windows had loaded its UI Automation libraries into the program, which happens when an accessibility or automation tool looks at its windows. That probably explains both, but it was not traced.

**Default mode, first minute** (test version with counters, *before* the 0.2 W rule was added):

| After | Wake-ups | Battery reports | Redraws |
|---:|---:|---:|---:|
| 3 s | 5 | 4 | 2 |
| 33 s | 14 | 13 | 8 |
| 63 s | 20 | 19 | 10 |

That is about **one wake-up every 4 seconds**, and nearly every one brought a new battery status.

---

## 8. What it means for battery life

A full battery holds 72.4 Wh. At 7.5 W it lasts:

| | Power | Time |
|---|---:|---:|
| without redraws | 7.5000 W | 9 h 39.5 min |
| with one redraw every 3 s | 7.5225 W | 9 h 37.7 min |

**About 2 minutes less.** For comparison: the whole-chip meter's uncertainty in that test is as large as the effect itself.

---

## 9. What went wrong

Mistakes are part of measuring. These are worth knowing:

1. **The first redraw test measured nothing.** It reported −0.2 ± 2.1 mW for 10 redraws per second, which looked like great news. But the test window had not been visible, and Windows does no graphics work for what nobody can see. Repeated with a window that was always on top, the result was **+241.8 mW**. *Lesson: check that the thing you measure is really happening.* The invalid run is still in the [log](../benchmark/results/2026-12-11/energy-ac.txt), as "paint 10 Hz".
2. **A short test gave a wrong CPU figure.** The usual Windows counter for CPU time moves in steps of 15.6 ms, and one 45-second sample showed exactly 0. The figure on this page comes from the cycle counter, which has no such steps.
3. **"The firmware reports every 2 to 6 seconds" was too simple.** That was the first explanation for the waiting times. The test in section 6 shows that other programs' reads trigger answers too.
4. **The screen was not checked in every run.** Visibility was confirmed with a screenshot during a short 10-per-second run, but not during the two slow redraw runs.

---

## 10. Open questions

- **Is it really under 0.05 W in total?** This needs a quieter machine, much longer tests, or an external power meter.
- **How much does the display panel add?** Some panels save power while the picture stays the same. No meter in this laptop shows it.
- **What do battery reads cost on battery power?** See the caveat in section 4.
- **Other laptops:** battery drivers and firmware differ, so the timings in section 6 will too.
