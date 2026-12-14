# Raw results

The output of the test programs, sorted by date. [`docs/MEASUREMENTS.md`](../../docs/MEASUREMENTS.md) explains what it means, and [`tools/make_charts.py`](../../tools/make_charts.py) turns it into charts. All of it comes from one laptop (ASUS ROG Zephyrus G16 GA605WI, Ryzen AI 9 HX 370, Windows 11 build 26300).

| File | Power | Contents |
|---|---|---|
| `2026-12-10/readings-1s.csv` | battery | 39 battery readings, one per second, in mW |
| `2026-12-10/wait.txt` | battery | how long the driver kept the "tell me when there is news" request open |
| `2026-12-10/event-mode-counters.csv` | battery | wake-ups and redraws of the default mode, from a `build.cmd trace` copy, before the 0.2 W rule existed |
| `2026-12-11/energy-ac.txt` | charger | energy tests. **"paint 10 Hz" is invalid**: the test window was not visible. Use the "paint visible" tests |
| `2026-12-11/math.txt` | charger | the time for averaging four numbers, plain C against SSE |
| `2026-12-14/energy-battery.txt`, `.jsonl` | battery | the repeated energy tests, too noisy to use. The `.jsonl` file has one line per block |
| `2026-12-14/probe-*.txt` | battery | output of `probe.exe sources`, `spacing` and `wait`, while wattbar was running in averaging mode |
| `2026-12-14/switch-wakeups.csv` | battery | wake-ups in 40 s with and without the click menu, from `build.cmd trace` copies. Taskbar events are unrelated to the menu; each one causes about two more wake-ups |
| `2026-12-14/running-copy.csv` | battery | CPU time, memory and threads of the copy in daily use |

The logs of December 10 and 11 come from earlier versions of the test programs. They were changed afterwards (clearer names, CPU time per process, raw data output), but draw and read in the same way.
