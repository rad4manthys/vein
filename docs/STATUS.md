# Status

2026-12-29: M1 (foundation and Linux polish): `vein/` app from bterm; vendored `ui`, `vt`,
`terminal` (`vendor/PATCHES.md`); toolchain 0.0.27; Crimson theme, font fallback, colour emoji.

2026-12-29: M2a: fallback stall fixed; `bench/run.sh`; shell starts before GPU setup (248 -> 6 ms);
key to present p50 8.5 -> 0.3 ms.

2026-12-29: M2b built: resident mode (`vein --server`), idle by inotify; n=7 first frame resident
52 ms, standalone 219, Foot 67, Alacritty 176. **Missed:** below-Alacritty standalone first frame;
idle 0.008% of a core, not 0.00. **One crash closes every window of a server.**

2026-12-29: M3a and M3b built: agent badges, "next agent" (`Ctrl+Shift+A`), palette list,
notifications (`docs/M3-AGENTS.md`, `docs/AGENT-EVENTS.md`).
Hook command 4 ms median (15 ms on 6 MB). Accepted after a live test (`docs/testing/`): permission
prompt, background subagent, end of session with Claude 2.1.358. Speed unchanged against M2b.

2026-12-29: Personalization: config `shell`; Settings > Text lists the installed monospace fonts and
reports a missing one; fish 4 marks no longer doubled. Live test and lead's review:
`docs/testing/2026-12-29-fonts-shell-live.md`. Speed unchanged (232 ms standalone, 53 ms resident).
A width change clears a waiting shell prompt before reflow, so no ghost copies stay (`vendor/PATCHES.md`).
`font_weight` and Settings > Text > Weight: live switching checked in a normal and a `--server` window;
opening time unchanged (278 ms to a visible prompt before and after, n=7). Not checked: clicking the control.

2026-12-29: Memory: a 64 MB block reserved by wgpu-native explains 114 MB per window; an optional
patched library (`tools/wgpu-native-low-memory.patch`, root `README.md`) gives 52 MB at equal speed.

2026-12-29: M4 (Code view, `docs/M4-CODE.md`) built and installed: `Ctrl+;` switches a window between
the terminals and the repository's changes; diff in the terminal's own font; live; `Enter` edits in
`$VISUAL`/`$EDITOR`/Neovim in the diff's place. Live window: switch drawn in 2 ms, list in 28 ms on this
repository, 0.1 s with 6,000 changed files; the line being read stays put while the file changes. Files and
states match Git on 30 local repositories. Independent test pass done; its findings are fixed or listed below.
Printing speed, window opening (235 ms against 249, noise) and memory unchanged against the last build.

2026-12-30: M5 (`docs/M5-REVIEW.md`) built and installed: in Code `s` stages the file, `u` unstages,
`c` runs plain `git commit` in the diff's place, and copying from a diff leaves out numbers and signs and
keeps tabs. Fixed
after it: a folder that had stopped being a repository could send those writes to the repository around it. A
test-only driver build that scripts a window is in `target/dev/` (not tracked).

2026-12-30: M6 (`docs/M6-REPOS.md`) built and installed: hook events tell which repositories each
pane's agent works in; Code lists all of them with changes in one list, `[`/`]` between them, and looks two
folders down when it knows of none. Every key acts on the selected file's repository. A `.git` counts only
when Git would accept it (an empty `~/.git` showed up as a broken repository). Hook on a 100 kB command:
3.7 ms median against 2.8 before M6, and 6.6 ms when 512 empty `.git` directories are planted along 32 paths.
Tests `vein` pass, and a real agent session editing two repositories listed both and committed only in the chosen one.

2026-12-30: moved to Blood 0.0.27. Printing speed, window opening, memory and idle use unchanged; cold build
45.9 s against 42.8. Closing a tab's only pane now asks "Close tab?" or "Close window?".

Gate: check ok; tests `vein`, `ui.terminal`, `ui.kit`, Linux fallback pass; `blood lint` exits 1
on upstream warnings only. Upstream `ui` tests (`vendor/PATCHES.md`): 5 fail, 4 of them also on the
untouched tag; the fifth is a font-alias test (M1).

Not verified: real keyboard or mouse input (approving a prompt, the next-agent chord, the window
jump actually moving focus); zsh; X11; macOS and Windows builds (likely broken).

Found: `ui.desktop` notifications are a stub on Linux, so programs' `OSC 9`/`777`/`99`
notifications are dropped; only agent notifications are sent.

Known limits:
- fish with a two-line prompt can gain an empty line above it per narrowing.
- `--ws` single-pane mode uses the system monospace font, not the configured one.
- Colour emoji ignore SGR dim; a VS16 emoji the primary font already has stays monochrome.
- Fallback symbols wider than a cell can touch the next cell.
- Which CJK face draws a shared ideograph can depend on which codepoints came first.
- A mouse-approved prompt stays "needs you" until the tool ends.
- Echo turned off more than 1.5 s after a pane's last output, silently, is seen at the next activity.
- A server with no window still wakes every 2 s (upstream `blood_ui_wait` cap).
- Server windows: shells inherit the GPU driver's descriptors (as later tabs already do); no
  quick-terminal hotkey; no Hyprland `exec` rules; non-UTF-8 environment entries are dropped.

- Code view: `+`/`-` counts can be lower than `git diff --numstat` (a shorter diff, as `--minimal`);
  `core.excludesFile` and `ignore =` for submodules are not read; a repository with a split or sparse index is
  refused.
- Code view, names that are not UTF-8: such a file is listed under a spelling with replacement characters and can
  be neither read, edited nor staged there. A `.gitignore` inside a folder of such a name is not read.
- Code view, copying: a selection of blank cells alone (a tab by itself included) copies nothing.
- Code view over several repositories: one read at a time, so a mount that stops answering stops the reading; a
  repository below a network or FUSE mount is not found by the search.
- An editor belongs to its window: closing the tab it was opened from leaves it running in Code.
- The first window after a monitor is added can take about 106 MB instead of 62 (also before M4; cause unknown).

Not checked for the Code view: a real keyboard (dead keys in the editor), copy and paste in it, several
windows of one server, a real agent working in two repositories.

Next: independent testing of M5 and M6, then the owner's use of them.
