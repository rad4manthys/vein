# Vein

A GPU terminal for people who run coding agents all day. Written in [Blood](https://github.com/anomalyco/blood), for Linux and Wayland.

![Vein with split panes, agent badges and the command palette](docs/screenshots/m3-palette.png)

> **Early days.** Vein is a personal tool, first built on 2026-12-29 in a pre-alpha language. It is tested on one machine (Arch, Hyprland, NVIDIA). X11, macOS and Windows are untested here and probably broken.

## What it does

- **Shows what each agent is doing.** A pane running Claude Code is marked working, needs you, done or failed. `Ctrl+Shift+A` jumps to the next one that needs you, and you can get a desktop notification. It uses real hook events and never edits your Claude settings. Other agents can send the [same events](docs/AGENT-EVENTS.md).
- **Shows the code your agents change.** `Ctrl+;` switches the window between your terminals and the changed files of the current Git repository and of the others your agent worked in, with a syntax-coloured diff that updates while an agent works. `Enter` opens the file in `$VISUAL`, `$EDITOR` or Neovim, in the diff's place. `s`, `u` and `c` stage, unstage and commit, and copying from the diff leaves the line numbers out. Looking only reads the repository; nothing is written, and none of its hooks or filters run, until you press one of those three keys.
- **Prints text fast.** See the numbers below.
- **Tabs, splits, search and a command palette**, without tmux.
- **Settings you can click:** themes, any installed monospace font with its size and weight, and opacity. They are saved to a small TOML file that reloads when it changes.
- **CJK, colour emoji and Nerd Font icons** work without setup when the fonts are installed.
- **Optional background mode** (`vein --server`) that opens windows almost three times as fast.

![The code view: changed files on the left, the diff on the right](docs/screenshots/m4-code.png)

![Text settings: font family, size, weight and spacing](docs/screenshots/settings-text.png)

## Benchmarks against my own setup

The question was simple: is this better than what I was using? So most of the numbers compare whole setups, with my real config files. Foot and Kitty are there for reference.

| | Before | Now |
|---|---|---|
| Terminal | Alacritty 0.17.0 | Vein 0.1.0 |
| Shell | fish 4.10.0 | bash 5.3 with Starship |
| Search tools | `grep`, `find`, `jq` | `bgrep`, `bfd`, `bjq` ([bloodbag](https://github.com/ItIsCuthNotCup/bloodbag)) |

Machine: Ryzen 7 5700X, RTX 3070 (driver 620.85.02), Arch Linux (kernel 7.3.11), Hyprland 0.57.2. Also measured: Foot 1.29.0 and Kitty 0.51.1. All results are from 2026-12-29. **Lower is better in every table**, and the best result is in bold.

### In short

- **Printing text:** Vein wins or ties every test. It takes 36 to 80% less time than Alacritty in the seven that are not tied.
- **Searching:** the new setup is 1.6 to 15 times as fast. Most of that comes from the search tools, not from the terminal.
- **Opening a window:** normal Vein is **slower** than Alacritty. Background mode is about twice as fast as Alacritty.
- **Memory:** Vein uses **more** than Alacritty (52 MB against 42) and far more than Foot. That needs [one small library change](#optional-use-less-memory). Without it, a window can take 114 MB.

### Opening a window

From launch until the prompt can be read on screen, with my real shell and config (median of 7):

| Setup | Time |
|---|---|
| Foot + fish | **79 ms** |
| Vein + bash, background mode | 95 ms |
| Alacritty + fish (before) | 212 ms |
| Vein + bash (now) | 266 ms |

The terminals alone, with the same font and a 120x40 grid (median of 9):

| | Alacritty | Kitty | Foot | Vein | Vein, background mode |
|---|---|---|---|---|---|
| Launch to running shell | 144 ms | 270 ms | 25 ms | **7 ms** | 27 ms |
| Launch to first visible frame | 177 ms | 291 ms | 70 ms | 255 ms | **58 ms** |

Vein starts the shell before the graphics card is ready, so the shell is already waiting when the window appears. Most of the 255 ms is Vulkan and driver start-up.

In background mode every window lives in one process, so **one crash closes all of them**. That is why it is off by default.

### Printing text

[vtebench](https://github.com/alacritty/vtebench), 120x40, median ms per sample:

| Test | Alacritty | Kitty | Foot | Vein |
|---|---|---|---|---|
| cursor_motion | 8 | 9 | 6 | **3** |
| dense_cells | 25 | 22 | 22 | **15** |
| light_cells | 10 | 4 | 6 | **2** |
| medium_cells | 11 | 11 | 17 | **4** |
| scrolling_fullscreen | 11 | 20 | **7** | **7** |
| sync_medium_cells | 12 | 20 | 16 | **4** |
| unicode | 9 | 223 | 36 | **4** |
| scrolling | 164.5 | 168 | 171 | 168 |
| scrolling_bottom_region | 166 | 167 | 171.5 | 166.5 |
| scrolling_bottom_small_region | 169 | 179 | 168.5 | 169.5 |
| scrolling_top_region | 169.5 | 176.5 | 169 | 168 |
| scrolling_top_small_region | 167 | 175.5 | 169 | 167.5 |

The last five are a tie. They look limited by the kernel's terminal layer, not by the terminal.

vtebench measures how fast a terminal reads output. It does not measure drawing or typing delay.

### Searching

From starting the command until the terminal has processed the last line (median of 8). Text searches ran on the Blood source code (7,700 files) and on a folder with 51,000 project files. The JSON files were generated.

| Search | Before: Alacritty | Now: Vein | Times as fast |
|---|---|---|---|
| Rare word, 7,700 files | `grep` 188 ms | `bgrep` **20 ms** | 9 |
| Regex, 7,700 files | `grep` 325 ms | `bgrep` **21 ms** | 15 |
| Common word, 162,000 results | `grep` 807 ms | `bgrep` **198 ms** | 4 |
| Files by type, 7,700 files | `find` 35 ms | `bfd` **9 ms** | 3.7 |
| Pretty-print 3 MB of JSON | `jq` 732 ms | `bjq` **230 ms** | 3 |
| Filter 32 MB of JSON | `jq` 885 ms | `bjq` **559 ms** | 1.6 |

<details>
<summary>Every tool in both terminals, including ripgrep and fd</summary>

| Search | Tool | Alacritty | Vein |
|---|---|---|---|
| Rare word, 7,700 files | bgrep | 20.1 | 20.2 |
| | rg | 24.0 | 24.0 |
| | grep | 188.4 | 188.5 |
| Regex, 7,700 files | bgrep | 21.7 | 20.9 |
| | rg | 24.5 | 24.0 |
| | grep | 325.1 | 324.0 |
| Common word, 162,000 results | bgrep | 247.6 | 198.4 |
| | rg | 244.7 | 201.1 |
| | grep | 806.8 | 819.6 |
| Rare word, 51,000 files | bgrep | 74.0 | 73.5 |
| | rg | 91.4 | 90.7 |
| Files by type, 7,700 files | bfd | 10.6 | 9.4 |
| | fd | 21.6 | 22.0 |
| | find | 34.8 | 35.0 |
| List all, 51,000 files | bfd | 71.6 | 51.6 |
| | fd | 110.1 | 104.7 |
| Pretty-print 3 MB of JSON | bjq | 273.8 | 229.8 |
| | jq | 732.4 | 741.7 |
| Filter 32 MB of JSON | bjq | 571.7 | 558.7 |
| | jq | 884.5 | 866.5 |

All times in ms.

</details>

- **The terminal matters only when a fast tool prints a lot.** There, Vein finishes 5 to 28% sooner. For a few lines of output, or with a slow tool, both terminals take the same time.
- **`rg` would have given most of the gain over `grep`.** `bgrep` takes 11 to 19% less time than `rg` on small results and ties on the huge one.
- **`bjq` slows down when it colours its output.** With `-M` (no colour), the 32 MB filter takes 46 ms instead of 559 ms.

### Memory and idle use

| | Alacritty | Kitty | Foot | Vein | Vein, background mode |
|---|---|---|---|---|---|
| Memory (PSS), Vein with the low-memory library | 42 MB | 62 MB | **9 MB** | 52 MB | 58 MB |
| Memory (PSS), Vein with the normal library | | | | 114 MB | 117 MB |
| Idle CPU, % of one core | 0.00 | 0.00 | 0.00 | 0.01 | 0.01 |

The difference is one 64 MB block. Vein draws through wgpu-native, which reserves that block to send data to the graphics card and gives programs no way to ask for less. On this card, about three windows fit the block into a small shared area on the card, where it does not count as RAM. Every window after that puts it in normal RAM. The low-memory library starts with a 4 MB block instead.

With my own font and window size, a new window went from 129 MB to 65 MB. Printing, opening and typing speed stayed the same ([measurements](docs/BENCHMARKING.md#low-memory-wgpu-native-2026-12-29)). The other tables on this page were measured with the normal library.

### How far to trust this

- It is one machine and one person's setup, measured by the author of the terminal.
- Files were already in memory, so a first search after a reboot is slower.
- "Before" and "now" also differ in shell, font and window size, because they are real setups. The 120x40 tables use the same font and grid for all terminals.
- The tools returned the same results, except that `grep` also searches hidden files (93 more lines out of 162,285).
- The terminal-only tables can be repeated with `bench/run.sh`, which needs Hyprland, `grim` and vtebench. The prompt and search timings came from one-off scripts that are not in this repository.

Method and earlier results: [docs/BENCHMARKING.md](docs/BENCHMARKING.md).

## Build

You need Linux with Wayland, a Vulkan driver, `clang`, and the development files for wayland-client, xkbcommon, xcb, HarfBuzz, Fontconfig, FreeType and D-Bus.

1. Install [Blood](https://blood-lang.org). This project pins version 0.0.27.
2. Download `wgpu-linux-x86_64-release.zip` from [wgpu-native v29.0.1.1](https://github.com/gfx-rs/wgpu-native/releases/tag/v29.0.1.1) and unpack it into `~/.local/wgpu-native`, so that `include/` and `lib/` sit directly inside.
3. Build and run:

```sh
git clone https://github.com/rad4manthys/vein && cd vein
export PATH="$HOME/.blood/bin:$PATH" BLOOD_CC="$PWD/tools/wgpu-clang"
blood build vein.main -o target/vein
target/vein
```

### Optional: use less memory

This builds wgpu-native with one line changed, so that it reserves 4 MB instead of 64 MB. It needs Rust and libclang, and takes under a minute here. Run it from Vein's folder, then open a new window:

```sh
vein=$PWD
git clone --depth 1 --branch v29.0.1.1 --recurse-submodules https://github.com/gfx-rs/wgpu-native /tmp/wgpu-native
cd /tmp/wgpu-native
git apply "$vein/tools/wgpu-native-low-memory.patch"
cargo build --release --locked
lib=~/.local/wgpu-native/lib
cp -n $lib/libwgpu_native.so $lib/libwgpu_native.so.stock
install -m 755 target/release/libwgpu_native.so $lib/new.so && mv $lib/new.so $lib/libwgpu_native.so
```

To undo it (replacing the file with `mv` keeps open windows safe):

```sh
cd ~/.local/wgpu-native/lib && cp libwgpu_native.so.stock new.so && mv new.so libwgpu_native.so
```

## Use

- `Ctrl+;` opens the code view. There, `j`/`k` choose a file, `[`/`]` jump between repositories, `n`/`p` jump between changes, `Enter` edits and `Ctrl+Shift+F` searches. `s` stages the file, `u` unstages it and `c` commits with your own `git commit`; `Ctrl+Shift+C` copies the selected lines without numbers or signs.
- `Ctrl+Shift+T` opens a tab, `Ctrl+Shift+O` splits right, `Ctrl+Shift+E` splits down and `Ctrl+Shift+F` searches. The palette and Settings > Shortcuts list the rest.
- The config file is `~/.config/vein/config.toml`. Most options can also be changed in the settings window.
- `vein --server` starts background mode and `vein --server-stop` ends it, along with its windows.

Options, background mode and agent badges in detail: [vein/README.md](vein/README.md). Current state and known limits: [docs/STATUS.md](docs/STATUS.md).

## Credits and licence

MIT, see [LICENSE](LICENSE). Vein is derived from `apps/bterm` in [Blood](https://github.com/anomalyco/blood) v0.0.26 by Anomaly (updated to v0.0.27), and includes modified copies of its `ui`, `vt` and `terminal` packages. The changes are listed in [vendor/PATCHES.md](vendor/PATCHES.md) and third-party notices are in [vendor/THIRD-PARTY-NOTICES.md](vendor/THIRD-PARTY-NOTICES.md).
