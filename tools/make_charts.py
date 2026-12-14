"""Generate the SVG charts used by README.md and docs/.

Inputs: benchmark/results/ (see the README there). No number is typed in here by
hand: every bar is read from a log or computed from one.
Output: docs/charts/*.svg. Standard library only:  python tools/make_charts.py

Chart style and the hbar_chart function come from the sister project
https://github.com/XEF2ZQ/thorium-z5 (tools/make_charts.py).
"""
import csv
import re
from pathlib import Path
from xml.sax.saxutils import escape

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "docs" / "charts"
RES = ROOT / "benchmark" / "results"

FONT = "Segoe UI, Helvetica Neue, Arial, sans-serif"
MONO = "Cascadia Mono, Consolas, monospace"
INK, MUTED, GRID = "#262626", "#6b6b6b", "#dcdcdc"
GOOD, BAD = "#1e7b34", "#b3261e"
RED, BLUE, BLACK, GREY = "#C0504D", "#4F81BD", "#1a1a1a", "#a6a6a6"
MINUS = "\u2212"


# ---------------------------------------------------------------- data --

def energy_log(path):
    """{test title: {meter: (off_W, delta_mW, standard_error_mW)}} from an ebench log."""
    tests, cur = {}, None
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith("===="):
            cur = tests.setdefault(line.strip("= ").strip(), {})
        m = re.match(r"(.+?)\s+(\d+\.\d+)\s+([+-]\d+\.\d)\s*\+-\s*(\d+\.\d)", line)
        if m and cur is not None:
            cur[m[1].strip()] = (float(m[2]), float(m[3]), float(m[4]))
    return tests


AC = energy_log(RES / "2026-12-11/energy-ac.txt")
T_NULL, T_READ, T_WAKE = "null (A/A noise floor)", "read 50 Hz", "wake 50 Hz"
T_P10, T_P1, T_P3S = "paint visible 10 Hz", "paint visible 1 Hz", "paint visible every 3 s"
READINGS = [int(r["mW"]) for r in csv.DictReader(open(RES / "2026-12-10/readings-1s.csv", encoding="utf-8"))]
COPY = {r["what"]: r["value"] for r in csv.DictReader(open(RES / "2026-12-14/running-copy.csv", encoding="utf-8"))}
REPAINT_STEP, AVG_N = 2, 4  # the constants in src/wattbar.c


def tenths(mw):
    return (mw + 50) // 100


def averaged(values):
    """bat_done() in avg mode: the first reading is shown at once, then means of 4.
    Returns [(index of the reading that completed it, mW)]."""
    out, total, count = [], 0, 0
    for i, mw in enumerate(values):
        total += mw
        count += 1
        if count < AVG_N and out:
            continue
        out.append((i, (total + count // 2) // count))
        total = count = 0
    return out


def redraws(values, step):
    """update(): redraw when the number moved by at least `step` tenths of a watt.
    Returns [(index, shown tenths)]."""
    out = []
    for i, mw in values:
        t = tenths(mw)
        if not out or abs(t - out[-1][1]) >= step:
            out.append((i, t))
    return out


# ------------------------------------------------------------- drawing --

def text(x, y, s, size=12, color=INK, anchor="start", weight="normal", extra="", font=FONT):
    return (f'<text x="{x:.1f}" y="{y:.1f}" font-family="{font}" font-size="{size}" fill="{color}" '
            f'text-anchor="{anchor}" font-weight="{weight}" {extra}>{escape(str(s))}</text>')


def frame(W, H, title, subtitle):
    return [f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">',
            f'<rect width="{W}" height="{H}" fill="#ffffff"/>',
            f'<rect x="0.5" y="0.5" width="{W-1}" height="{H-1}" fill="none" stroke="#c8c8c8"/>',
            text(W / 2, 36, title, 21, INK, "middle"), text(W / 2, 60, subtitle, 12.5, MUTED, "middle")]


def save(name, o):
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / name).write_text("\n".join(o + ["</svg>"]) + "\n", encoding="utf-8", newline="\n")
    print("wrote", name)


def hbar_chart(name, title, subtitle, groups, xmax, ticks, fmt, footer, series, ref=None, ref_label=None,
               label_w=200, unit_note=None):
    """groups: [(label, sublabel, [(value, bar label) per series], marker or None)]. Bars start at 0."""
    W, bar_h, gap, ggap = 960, 15, 2, 16
    x0, x1 = label_w + 20, W - 150
    top = 92
    gh = len(series) * (bar_h + gap) - gap
    if len(series) == 1:
        ggap = 24  # room for the two-line label
    legend = len(series) > 1
    H = top + len(groups) * (gh + ggap) + 40 + (22 * len(series) if legend else 0) + 40
    sx = lambda v: x0 + (x1 - x0) * max(0, min(v, xmax)) / xmax
    o = frame(W, H, title, subtitle)
    plot_bottom = top + len(groups) * (gh + ggap)
    for t in ticks:
        X = sx(t)
        o.append(f'<line x1="{X:.1f}" y1="{top-8}" x2="{X:.1f}" y2="{plot_bottom}" stroke="{GRID}"/>')
        o.append(text(X, plot_bottom + 16, fmt(t), 11, MUTED, "middle"))
    if unit_note:
        o.append(text((x0 + x1) / 2, plot_bottom + 34, unit_note, 11, MUTED, "middle"))
    if ref is not None:  # behind the bars, so that it never cuts through a label
        X = sx(ref)
        o.append(f'<line x1="{X:.1f}" y1="{top-8}" x2="{X:.1f}" y2="{plot_bottom}" stroke="#4d4d4d" '
                 f'stroke-dasharray="4 3"/>')
        if ref_label:
            o.append(text(X, top - 12, ref_label, 10.5, MUTED, "middle"))
    y = top
    for label, sub, vals, mk in groups:
        cy = y + gh / 2
        o.append(text(x0 - 12, cy + (0 if sub else 4), label, 12.5, INK, "end", "600"))
        if sub:
            o.append(text(x0 - 12, cy + 14, sub, 10.5, MUTED, "end"))
        for i, ((_, color), (v, lab)) in enumerate(zip(series, vals)):
            by = y + i * (bar_h + gap)
            X = sx(v)
            o.append(f'<rect x="{x0}" y="{by}" width="{X-x0:.1f}" height="{bar_h}" fill="{color}"/>')
            width = 6.4 * len(lab) + 8
            o.append(f'<rect x="{X+2:.1f}" y="{by}" width="{width:.1f}" height="{bar_h}" fill="#ffffff"/>')
            o.append(text(X + 5, by + 11.5, lab, 11.5, INK, weight="600" if i == 0 else "normal"))
            if i == 0 and mk:
                o.append(f'<rect x="{X+width+2:.1f}" y="{by}" width="{6*len(mk[0])+8}" height="{bar_h}" fill="#ffffff"/>')
                o.append(text(X + 5 + width, by + 11.5, mk[0], 10.5, mk[1], weight="600"))
        y += gh + ggap
    o.append(f'<line x1="{x0}" y1="{top-8}" x2="{x0}" y2="{plot_bottom}" stroke="#8a8a8a"/>')
    ly = plot_bottom + (56 if unit_note else 40)
    for nm, color in series if legend else []:
        o.append(f'<rect x="{x0}" y="{ly-10}" width="12" height="12" fill="{color}"/>')
        o.append(text(x0 + 20, ly, nm, 12, INK))
        ly += 22
    o.append(text(W / 2, H - 14, footer, 10.5, MUTED, "middle"))
    save(name, o)


def mw(v, se):
    return f"{'+' if v >= 0 else MINUS}{abs(v):.1f} ± {se:.1f} mW"


def verdict(v, se):
    """'measured' when the difference is more than twice its own uncertainty."""
    if abs(v) <= 2 * se:
        return ("≈ within noise", MUTED)
    return ("▲ measured cost", BAD) if v > 0 else ("▼ measured saving", GOOD)


# -------------------------------------------------------------- charts --

def hero():
    W, H = 1200, 430
    d, se = AC[T_P3S]["GPU Power"][1:]
    pkg_se = AC[T_P3S]["RAPL_Package0_PKG"][2]
    core = float(COPY["cpu_time_in_sample"]) / float(COPY["sample_length"]) / 10
    full = float(COPY["battery_full_charge"]) / 1000
    minutes = (full / 7.5 - full / (7.5 + d / 1000)) * 60
    tiles = [
        ("13 KB", "the whole program", "one .exe, one C file", "no C runtime, no .NET", "#5ee08a"),
        (f"{core:.2f}%", "of one CPU core", "avg mode, on battery", "measured for 60 s", "#5ee08a"),
        (f"~{d/1000:.2f} W", "for one redraw every 3 s", "GPU meter", f"{mw(d, se)} · 12 block pairs", "#7fb2ff"),
        (f"±{pkg_se:.0f} mW", "whole-chip meter noise", "too coarse to prove < 0.05 W", "the open question", "#ff7b72"),
    ]
    o = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">',
         '<defs><linearGradient id="bg" x1="0" y1="0" x2="1" y2="1">'
         '<stop offset="0" stop-color="#0b0f17"/><stop offset="0.62" stop-color="#161b2e"/>'
         '<stop offset="1" stop-color="#0f3d2a"/></linearGradient>'
         '<linearGradient id="bar" x1="0" x2="1"><stop offset="0" stop-color="#2f9e5b"/>'
         '<stop offset="1" stop-color="#8ff0b0"/></linearGradient></defs>',
         f'<rect width="{W}" height="{H}" rx="18" fill="url(#bg)"/>',
         '<rect x="56" y="58" width="6" height="96" rx="3" fill="url(#bar)"/>',
         text(80, 74, "WINDOWS 11 TASKBAR  ·  PLAIN C  ·  WIN32 API  ·  NO C RUNTIME", 13, "#8b98b5", weight="600",
              extra='letter-spacing="1.5"'),
         f'<text x="78" y="124" font-family="{FONT}" font-size="50"><tspan fill="#ffffff" font-weight="800">'
         f'wattbar</tspan><tspan fill="#c9d1e3" font-weight="300" dx="14">battery drain in watts</tspan></text>',
         text(80, 154, "reads the battery driver directly  ·  asleep between readings  ·  hidden while charging", 17, "#c9d1e3"),
         # a piece of taskbar, drawn, with the number in it
         '<rect x="888" y="70" width="252" height="48" rx="8" fill="#ffffff" fill-opacity="0.07" stroke="#ffffff" stroke-opacity="0.14"/>',
         text(908, 101, "6.7w", 21, "#8ff0b0", weight="700"),
         '<path d="M972 98 l6 -6 l6 6" fill="none" stroke="#c9d1e3" stroke-width="2"/>',
         '<rect x="1004" y="86" width="24" height="14" rx="3" fill="none" stroke="#c9d1e3" stroke-width="1.6"/>'
         '<rect x="1007" y="89" width="12" height="8" fill="#c9d1e3"/><rect x="1029" y="90" width="2.5" height="6" fill="#c9d1e3"/>',
         text(1050, 100, "10:21 PM", 16, "#c9d1e3")]
    for i, (big, l1, l2, l3, color) in enumerate(tiles):
        x = 56 + i * 276
        o += [f'<rect x="{x}" y="190" width="256" height="150" rx="12" fill="#ffffff" fill-opacity="0.06" '
              f'stroke="#ffffff" stroke-opacity="0.12"/>',
              text(x + 20, 248, big, 44, color, weight="800"),
              text(x + 20, 276, l1, 15, "#ffffff", weight="600"), text(x + 20, 297, l2, 14, "#c9d1e3"),
              text(x + 20, 323, l3, 12, "#8b98b5")]
    o.append(f'<text x="56" y="384" font-family="{FONT}" font-size="14.5"><tspan fill="#ffffff" font-weight="700">'
             f'In battery life:</tspan><tspan fill="#c9d1e3" dx="8">'
             f'{d:.1f} mW out of 7.5 W is {d/75:.1f}%, or about {minutes:.0f} minutes of a {full/7.5:.1f}-hour charge '
             f'(estimate from the GPU meter).</tspan></text>')
    o.append(text(56, 408, "ASUS ROG Zephyrus G16 (GA605WI)  ·  AMD Ryzen AI 9 HX 370  ·  Windows 11 build 26300  ·  December 2026",
                  12.5, "#8b98b5"))
    save("0-hero.svg", o)


def main():
    hero()

    rows = [("Nothing (control)", "shows the noise", T_NULL), ("Battery read", "50 per second", T_READ),
            ("Empty wakeup", "50 per second", T_WAKE), ("Redraw", "one every 3 seconds", T_P3S),
            ("Redraw", "1 per second", T_P1), ("Redraw", "10 per second", T_P10)]
    groups = []
    for label, sub, test in rows:
        v, se = AC[test]["GPU Power"][1:]
        groups.append((label, sub, [(v, mw(v, se))], verdict(v, se) if test != T_NULL else None))
    hbar_chart("1-gpu-cost.svg", "Redraws show up on the GPU meter",
               "Extra GPU power while one kind of work runs. Reads and wakeups are CPU work, so they should show nothing here",
               groups, 300, [0, 50, 100, 150, 200, 250, 300], lambda v: f"{v:.0f}",
               "Charger plugged in · 12 ON/OFF block pairs per row · ± = standard error · “measured” = more than twice the standard error",
               [("", RED)], ref=50, ref_label="0.05 W limit", unit_note="extra milliwatts")

    meters = [("GPU Power", "GPU meter", "“GPU Power”"), ("RAPL_Package0_PKG", "Package meter", "“RAPL_Package0_PKG”"),
              ("CPU Power", "CPU meter", "“CPU Power”"), ("Socket Power", "Socket meter", "“Socket Power”"),
              ("System Power", "System meter", "“System Power”")]
    groups = []
    for ch, label, sub in meters:
        v = 2 * AC[T_NULL][ch][2]
        groups.append((label, sub, [(v, f"{v:.0f} mW")], ("can see 0.05 W", GOOD) if v < 50 else ("too coarse", BAD)))
    hbar_chart("2-meter-noise.svg", "The smallest change each power meter can see",
               "Twice the standard error in the control test, where nothing at all was running",
               groups, 200, [0, 50, 100, 150, 200], lambda v: f"{v:.0f}",
               "A change smaller than its bar cannot be told apart from noise in a 12-pair test",
               [("", BLUE)], ref=50, ref_label="0.05 W limit", unit_note="milliwatts (shorter is better)")

    every = list(enumerate(READINGS))
    groups = []
    for label, sub, vals in [("Show every reading", "1 per second", every),
                             ("Show every 4th reading", "like a slow refresh", every[::4]),
                             ("Show 4 s averages", "wattbar avg mode", averaged(READINGS))]:
        a, b = len(redraws(vals, 1)), len(redraws(vals, REPAINT_STEP))
        groups.append((label, sub, [(b, str(b)), (a, str(a))], None))
    hbar_chart("3-redraw-limiter.svg", "Redraws saved by the 0.2 W rule",
               f"The same {len(READINGS)} recorded readings (one per second) replayed through wattbar's rules",
               groups, 25, [0, 5, 10, 15, 20, 25], lambda v: f"{v:.0f}",
               "Computed from benchmark/results/2026-12-10/readings-1s.csv · fewer is better",
               [("with the rule: redraw only if the number moved by 0.2 W or more", RED),
                ("without it: redraw whenever the last digit changed", BLUE)], unit_note=f"redraws in {len(READINGS)} seconds")

    timeline()

    rows = [l.split(",") for l in (RES / "2026-12-14/probe-spacing.txt").read_text().splitlines() if re.match(r"\d", l)]
    groups = []
    for gap, _, med, _, kc in rows:
        groups.append((f"{gap} ms apart" if gap != "0" else "back to back", None,
                       [(float(med), f"{float(med):.0f} µs"), (float(kc) / 1.996, f"{float(kc)/1.996:.0f} µs")], None))
    hbar_chart("5-read-cost.svg", "How long one battery read takes",
               "The longer ago the last read was, the longer the next one waits. Its CPU time stays about the same",
               groups, 700, [0, 100, 200, 300, 400, 500, 600, 700], lambda v: f"{v:.0f}",
               "On battery · median of 60 reads (20 for the last two rows) · 1,000 µs = 1 ms",
               [("time until the answer arrives (median)", RED), ("CPU time used by the reading thread (mean)", BLUE)],
               label_w=130, unit_note="microseconds")

    diagram()


def timeline():
    W, H = 960, 480
    x0, x1, y0, y1 = 80, W - 40, 92, 360
    lo, hi = 6.5, 8.5
    n = len(READINGS)
    sx = lambda s: x0 + (x1 - x0) * s / (n - 1)
    sy = lambda w: y1 - (y1 - y0) * (w - lo) / (hi - lo)
    shown = redraws(averaged(READINGS), REPAINT_STEP)
    o = frame(W, H, "What you see in avg mode", "Grey: one reading per second. Red: the number on the taskbar")
    for k in range(5):
        w = lo + k * 0.5
        o.append(f'<line x1="{x0}" y1="{sy(w):.1f}" x2="{x1}" y2="{sy(w):.1f}" stroke="{GRID}"/>')
        o.append(text(x0 - 10, sy(w) + 4, f"{w:.1f} W", 11, MUTED, "end"))
    for s in range(0, n, 4):
        o.append(text(sx(s), y1 + 18, f"{s} s", 11, MUTED, "middle"))
    pts = " ".join(f"{sx(i):.1f},{sy(v/1000):.1f}" for i, v in enumerate(READINGS))
    o.append(f'<polyline points="{pts}" fill="none" stroke="{GREY}" stroke-width="1.5"/>')
    o += [f'<circle cx="{sx(i):.1f}" cy="{sy(v/1000):.1f}" r="2.6" fill="{GREY}"/>' for i, v in enumerate(READINGS)]
    path = ""
    for k, (i, t) in enumerate(shown):
        end = shown[k + 1][0] if k + 1 < len(shown) else n - 1
        path += f"{'M' if not k else 'L'}{sx(i):.1f} {sy(t/10):.1f} L{sx(end):.1f} {sy(t/10):.1f} "
        o.append(text(sx(i) + 5, sy(t / 10) - 8, f"{t/10:.1f}w", 12.5, RED, weight="700"))
    o.append(f'<path d="{path}" fill="none" stroke="{RED}" stroke-width="3"/>')
    ly = y1 + 46
    for nm, color in [("battery driver, one reading per second", GREY),
                      ("wattbar.exe avg: mean of 4 readings, redrawn only after a change of 0.2 W or more", RED)]:
        o.append(f'<rect x="{x0}" y="{ly-10}" width="12" height="12" fill="{color}"/>')
        o.append(text(x0 + 20, ly, nm, 12, INK))
        ly += 22
    o.append(text(W / 2, H - 14, "Recorded readings, replayed through wattbar's averaging and redraw rules · "
                  "the vertical axis starts at 6.5 W", 10.5, MUTED, "middle"))
    save("4-timeline.svg", o)


def diagram():
    W, H = 960, 500
    o = frame(W, H, "How one number reaches your taskbar", "Top: the path of a reading. Bottom: the only things that wake wattbar")
    boxes = [("Battery", ["its firmware measures", "current and voltage"], "#eef3fa", BLUE),
             ("Battery driver", ["part of Windows", "Rate = " + MINUS + "6746 mW"], "#eef3fa", BLUE),
             ("wattbar.exe", ["average, round,", "draw “6.7w”"], "#fbeeee", RED),
             ("DWM", ["Windows compositor:", "blends it on the GPU"], "#eef3fa", BLUE)]
    bw, bh, y = 188, 96, 96
    xs = [34 + i * (bw + 46) for i in range(4)]
    for x, (name, lines, fill, stroke) in zip(xs, boxes):
        o.append(f'<rect x="{x}" y="{y}" width="{bw}" height="{bh}" rx="8" fill="{fill}" stroke="{stroke}" stroke-width="1.6"/>')
        o.append(text(x + bw / 2, y + 30, name, 16, INK, "middle", "700"))
        for k, l in enumerate(lines):
            o.append(text(x + bw / 2, y + 54 + 18 * k, l, 12.5, MUTED, "middle"))
    arrow = lambda ax, ay, bx, by, c: (f'<line x1="{ax}" y1="{ay}" x2="{bx}" y2="{by}" stroke="{c}" stroke-width="2" marker-end="url(#a)"/>')
    o.insert(1, '<defs><marker id="a" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse">'
                '<path d="M0 0 L10 5 L0 10 z" fill="#4d4d4d"/></marker></defs>')
    for i in range(3):
        o.append(arrow(xs[i] + bw + 4, y + bh / 2, xs[i + 1] - 4, y + bh / 2, "#4d4d4d"))
    # the taskbar strip
    tx, ty = xs[3] - 60, 226
    o.append(arrow(xs[3] + bw / 2, y + bh + 4, xs[3] + bw / 2, ty - 4, "#4d4d4d"))
    o.append(f'<rect x="{tx}" y="{ty}" width="{bw+60}" height="36" rx="4" fill="#23233a"/>')
    o += [text(tx + 16, ty + 23, "6.7w", 14, "#ffffff", weight="600"),
          f'<path d="M{tx+68} {ty+21} l5 -5 l5 5" fill="none" stroke="#ffffff" stroke-width="1.6"/>',
          f'<rect x="{tx+98}" y="{ty+12}" width="19" height="11" rx="2" fill="none" stroke="#ffffff" stroke-width="1.4"/>',
          f'<rect x="{tx+100}" y="{ty+14}" width="9" height="7" fill="#ffffff"/>',
          text(tx + 140, ty + 23, "10:21 PM", 13, "#ffffff")]
    # the wait box
    by = 300
    o.append(f'<rect x="34" y="{by}" width="{W-68}" height="158" rx="8" fill="#fafafa" stroke="#c8c8c8"/>')
    o.append(text(54, by + 28, "One thread, asleep in MsgWaitForMultipleObjectsEx(…, INFINITE, …) until Windows reports one of these:",
                  13.5, INK, weight="600"))
    items = [("a battery answer", "default: the driver has a new status"), ("the 1-second timer, or a click", "timer only on battery, not in default mode"),
             ("charger or display changed", "start or stop reading"), ("the tray area moved", "keep the number next to it"),
             ("theme or resolution changed", "pick the colour and size again"), ("Explorer restarted", "create the window again")]
    for k, (a, b) in enumerate(items):
        x, yy = 54 + (k % 3) * 290, by + 60 + (k // 3) * 50
        o.append(f'<circle cx="{x+5}" cy="{yy-4}" r="4.5" fill="{RED}"/>')
        o.append(text(x + 18, yy, a, 13, INK, weight="600"))
        o.append(text(x + 18, yy + 17, b, 11.5, MUTED))
    o.append(text(W / 2, H - 14, "wattbar starts one thread, and no Windows service", 10.5, MUTED, "middle"))
    save("6-how-it-works.svg", o)


if __name__ == "__main__":
    main()
