# Benchmarking

    blood build vein.main -o target/vein     # with AGENTS.md's PATH and BLOOD_CC
    bench/run.sh                             # about 1 min 45 s; VEIN=path, OUT=dir
    bench/run.sh --only startup --runs 15    # or idle, vtebench; --terms a,b

`vein` runs with `--standalone`. `vein-resident` is a client of a `vein --server` that the runner
starts with a private `VEIN_RUNTIME_DIR` under `OUT`; its windows are the server's, so a window rule
on a private app id (`BLOOD_UI_APP_ID`) stands in for the `exec` rule. Its idle CPU is the server's
with one window, its PSS server plus client. "Request to present" is measured inside the server.
A binary without resident mode is run without either (for before/after with one script).

Needs Hyprland, `grim`, vtebench built in `~/Projects/third-repos/vtebench`. The runner makes the
virtual monitor `BENCH` (1920x1080@180), removes it in an EXIT trap, kills only its own PIDs, and
prints no comparison unless every terminal reports a 40x120 grid. Run nothing else meanwhile.
Never use synthetic system-wide input (ydotool, uinput): it once left a real keyboard with a stuck key.

## What each number is

- **Shell:** from `date` in the launch script (just before `exec`) to `$EPOCHREALTIME` as the first
  thing the terminal's command does. The command is `bash script`, not an interactive login shell.
- **Window mapped:** Hyprland's `openwindow` event, read between captures.
- **First visible frame:** the script fills the screen pure green; `grim` polls 2x2 px at the monitor
  centre until it is green. This sees composited pixels with content, unlike "mapped". It misses the
  display's scanout, and its resolution is one capture, ~16 ms. Window animations are off (`no_anim`).
- **PSS / idle CPU:** terminal process only (not its shell, not GPU memory), 2 s after start; CPU is
  the threads' `schedstat` over 3 s, so it misses GPU work. One sample each.
- **vtebench:** `--max-secs 1`; how fast output is read, not drawing or latency.

## Equal footing

All four: JetBrainsMono Nerd Font Mono 11 pt, 10000 lines of history, no blink, 9x20 px cells.
`bench/vein.toml` removes Vein's default 12% line spacing and padding to get that cell (and keeps its
tab bar, so its window is 1082x856). Alacritty 0.17 ignored `window.dimensions`: winit maps at its
800x600 default before the font loads, Hyprland adopts that as the floating size and its configure
overrides the later resize (88x30). The runner gives Alacritty a Hyprland `size = "1080 800"` rule.

## Results, 2026-12-29 (Ryzen 7 5700X, RTX 3070, Hyprland 0.57.2)

Alacritty 0.17.0, Kitty 0.51.1, Foot 1.29.0. Medians, lower is better; `M1` is Vein before M2a,
measured by the same script and config. vtebench in ms per sample; rows marked * look PTY-limited.

| | Alacritty | Kitty | Foot | Vein M1 | Vein |
|---|---|---|---|---|---|
| launch to shell, ms (n=7) | 141 | 254 | 25 | 248 | **6** |
| first visible frame, ms (n=7) | 175 | 274 | 71 | 301 | 237 |
| window mapped, ms (n=7) | 158 | 133 | 54 | 285 | 237 |
| PSS, MB | 45 | 65 | 9 | 75 | 67 |
| idle CPU, % of a core | 0.00 | 0.00 | 0.00 | 0.07 | 0.05 |
| cursor_motion | 8 | 9 | 6 | 3.5 | 3.5 |
| dense_cells | 26 | 22 | 24 | 15 | 15 |
| light_cells | 10 | 4 | 6 | 2 | 2 |
| medium_cells | 11 | 11 | 17 | 4 | 4 |
| scrolling_fullscreen | 11 | 9 | 7 | 6.5 | 7 |
| sync_medium_cells | 12 | 21 | 16.5 | 4 | 4 |
| unicode | 9 | 212 | 45 | 591.5 (n=2) | 4 (n=49) |
| other scrolling_* * | 165-171 | 169-182 | 166-173 | 162-168 | 167-170 |

The two Vein columns are separate consecutive runs; Alacritty, Kitty and Foot are from the second.
The old baseline's dense_cells loss (15 vs 14) was Alacritty on an 88x30 grid.

## M2b, 2026-12-29: before and after with the same script

Three alternating rounds of 7 runs each (n=21), medians; `before` is the M2a build.

| | Alacritty | Kitty | Foot | before | standalone | resident |
|---|---|---|---|---|---|---|
| launch to shell, ms | 154 | 278 | 28 | 6 | 6 | 23 |
| first visible frame, ms | 191 | 296 | 65 | 327 | **289** | **73** |
| its range over the rounds | 189-191 | 290-306 | 64-65 | 244-331 | 273-291 | 73-73 |
| idle CPU, % of a core (3 runs) | 0.005 | 0.004 | 0.002 | 0.039 | **0.008** | **0.008** |
| PSS, MB | 43 | 62 | 9 | 62 | 56 | 63 |

(Alacritty, Kitty and Foot from the `after` rounds.) Resident request to present inside the server:
median 52 ms (37-56, n=24). This window is 8 ms over Foot's, the closest thing to "what Hyprland
needs". Both Vein numbers move by tens of ms with what ran on the GPU just before: the same
standalone binary has given 205 to 310 ms in different sittings. vtebench, before and after: equal
within one sample step on every row. Key to present (n=300, twice): p50 242-243 us before and after,
p99 649-693 before, 617-671 after.

Idle over 5 s by thread: NVIDIA's `[vkps] Update` thread wakes 4 times a second (about 40% of the
CPU left); Vein's own threads switch a few times with no periodic timer.

## Published build, 2026-12-29

The tables in the root `README.md` come from this build, with the stock wgpu-native. PSS was 114 MB
standalone and 117 MB resident in five runs in a row, against 53-63 MB earlier the same day. Not a
regression of one build: six builds of that day gave 119-164 MB one after another.

Cause: wgpu's default `MemoryHints::Performance` makes the allocator reserve a 64 MB host block, and
wgpu-native has no way to set the hint. With room in the card's 256 MB BAR1 window the block is mapped
from `/dev/nvidia0` and PSS does not count it; once that window is full (three Vein windows here) it
falls back to system memory (`/dev/nvidiactl`) and does. Transparent huge pages and malloc arenas were
ruled out: 2 MB at most.

## Low-memory wgpu-native, 2026-12-29

`tools/wgpu-native-low-memory.patch` sets `MemoryHints::MemoryUsage` (4 MB host and 8 MB device blocks
to start). Stock and patched were built from the same v29.0.1.1 source with the same toolchain and run
in alternation with the same Vein binary.

| | stock | patched |
|---|---|---|
| PSS, new window, own config, MB | 129 | 65 |
| PSS after heavy output, MB | 145 | 81-84 |
| PSS, each of four windows, MB | 120 | 56-64 |
| card memory per window, MB | 150-160 | 56 |
| first visible frame, ms (n=9, twice) | 316, 312 | 301, 296 |
| the same, resident | 84, 87 | 86, 84 |
| key to present p50, us (six runs of 300) | 258-311 | 256-279 |
| key to present p99, us | 661-983 | 649-739 |

vtebench: equal within the spread of two runs on all twelve rows. Headless screenshots of four views
are byte-identical. An earlier set of seven latency runs had three patched ones at p50 340-471 us; the
six above did not repeat that. Once, two of four patched windows held 18 MB more private memory
(98 MB); not reproduced. A 16 MB host block (`Manual`) gave the same PSS and latency as 4 MB.
With `bench/run.sh --only idle` (three runs): 52 MB standalone, 58 MB resident. Not measured: frame
pacing while scrolling, and hours of use.

## Latency

`VEIN_LATENCY=300 vein --cmd cat` (live window) injects `x`/Backspace inside the process and prints
p50/p99 from handing the key to the app until `present` returns for the frame with the echo. It does
not cover compositor input delivery, compositing or scanout. n=300: M2a-before-fix p50 8.5 ms, p99
9.3 ms; now p50 0.25-0.31 ms, p99 0.67-0.76 ms. The 8.5 ms was a redraw on the key itself, which
then held the echo back for the 8 ms minimum frame interval. Fifo, Mailbox and Immediate (surface
supports all three; `BLOOD_UI_PRESENT_MODE`) measured the same before and after: this trace cannot
see the difference on screen. Mailbox is used, Fifo where unsupported.

## Startup profile

`BLOOD_UI_STARTUP_TRACE=1`, ms since process load. M2a, medians of 7: window 6, Vulkan instance 70,
adapter 75, device 150, fonts 161, pipelines 173, first present 191. Now, standalone (3 runs):
window 6, instance 66-71, warm adapter, device and pipelines 158-181 (their own thread), first
present 190-200. The surface needs the instance, so that stays serial; only fonts and the window
overlap the device. Loading only Vulkan saved ~18 ms. Skipping the lavapipe ICD through
`VK_LOADER_DRIVERS_DISABLE` would save ~15 ms more; not done (breaks machines with no GPU driver).
The first launch after creating a monitor can take ~1 s in instance creation; keep one monitor.

A server window (medians, fast GPU state): surface and fonts 4, pipelines 1, window setup and shell
10, swapchain 6 to 28 (driver), first present 6-9. Re-querying the surface's capabilities cost
another 11-21 ms until the first window's answer was reused.

## Font fallback

Headless render of 1260 distinct CJK codepoints against ASCII of the same shape
(`vein --cmd "cat FILE; sleep 0.2" --screenshot OUT.png`, wall time, n=9): M1 842 vs 379 ms,
now 370 vs 351 ms.

Desktop shells may react to the virtual monitor: Caelestia runs `ddcutil` at 100% of a core for a few seconds
each time one is added or removed, which made window opening read 300 ms instead of 235. Between runs, wait
until it has ended (`pgrep -x ddcutil`).
