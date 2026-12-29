# Vein M4 independent test, 2026-12-29

Tester: independent pass (Haiku). Build copy: `/tmp/claude-1000/s/221927854212/scratchpad/m4test/vein`,
sha256 `b3f7baaa10ddb91f68cb6dbd09f803739814e2bcac7d461fe3b52727010bb521` (same as the source build).
Scripts, configs, logs and screenshots: `/tmp/claude-1000/s/221927854212/scratchpad/m4test/`
(`a1.py`, `a13.py`, `a4.py`, `a5.py`, `a6.py`, `b1.py`, `b2s.py`, `c.py`; logs in `logs/`, pictures in `shots/`).

Method: headless monitor `VEINQA` (`hyprctl output create headless`, placed at 6000x0, removed at the end). Window rule
(`qa_*`, class `^vein-qa-...$`, silent to VEINQA, no initial focus) registered before each window. Keyboard focus stayed on
Alacritty (pid 2500) and DP-1 throughout. No keyboard or mouse input was injected. Own `VEIN_RUNTIME_DIR` per run (0700).
Every config has `agent_notifications = false` and `confirm_close = false` (the close confirmation blocks window close
without keys). Screenshots were inspected by eye; the early shots in A5 and B2 were taken within 1 s, because the
notice disappears after about 3 s.

## Results

Totals: 37 rows, 32 PASS (9 of them with notes), 4 FAIL (F1 to F4), 1 NOT TESTED (exit 3 close needs keys).

| Check | Result | Evidence |
|---|---|---|
| A1.1 standalone `shell = "fish"` starts fish | PASS | `logs/a1_summary.json`; `shots/a1_a1fish_win.png` (fish welcome) |
| A1.1 standalone `shell = "/usr/bin/fish"` | PASS | `logs/a1_summary.json`; `shots/a1_a1abs_win.png` |
| A1.1 standalone shell unset gives bash | PASS | `logs/a1_summary.json` (child `/usr/bin/bash`); `shots/a1_a1unset_win.png` |
| A1.1 server + client window: fish, unset gives bash | PASS | `shots/a1_a1sfish_win.png`, `shots/a1_a1sunset_win.png`; in server mode the pane shell is a child of the client process (not of the server) |
| A1.2 `$SHELL` in pane is `/usr/bin/bash` with fish configured | PASS | pane environ read from `/proc/PID/environ` (SHELL=/usr/bin/bash). Note: the harness environment already had this value |
| A1.3 `--cmd 'echo $0; sleep 5'` ignores the setting | PASS | `logs/a3_dollar0.txt` = `/usr/bin/bash`, child exe bash (setting was fish) |
| A1.4 bare name looked up in client PATH (server mode) | PASS | `logs/myshell_ran_pathc.txt` written; pane is bash via the script |
| A1.4 name only in server PATH falls back | PASS | `logs/myshell_ran_paths.txt` absent; pane bash; `shots/a4_server_only_win.png` shows no notice (it had gone); the log has the notice |
| A1.5 bad values always give a usable shell | PASS | every case gave bash, or fish for `"  fish  "` (`logs/a5_summary.json`) |
| A1.5 on-screen notice naming the value: `"nope"` | PASS | `shots/a5_nope_early_win.png`, `shots/a5t_0.3_win.png` |
| A1.5 notice: `"./fish"`, `"/etc"`, `"/etc/passwd"`, `"fish -l"` | PASS | `shots/a5_dotslash_early_win.png`, `shots/a5_etcdir_early_win.png`, `shots/a5_etcpasswd_early_win.png`, `shots/a5_fishl_early_win.png` |
| A1.5 notice: 5000-character name | PASS (note) | `shots/a5_long5000_early_win.png`: notice wraps and fits; value cut with an ellipsis in the middle |
| A1.5 notice: quotes and control characters | PASS (note) | `shots/a5_quotes_early_win.png`: `fi"sh [31m<b>&amp;`; control bytes are dropped, the text `[31m` remains |
| A1.5 `shell = 42` (number) | FAIL | F1; `shots/a5_number_early_win.png` shows no notice; log empty |
| A1.5 `""` and `"  fish  "` | PASS | no notice for `""` (`shots/a5_empty_early_win.png`); `"  fish  "` is trimmed to fish, no notice |
| A1.6 changing `shell` affects only the next window (standalone) | PASS | `logs/a6_summary.json`: running window stays bash, new window fish |
| A1.6 changing `shell` in a running server's config affects next client window | FAIL | F2 |
| B1 changing font_family and font_size in a running window | FAIL | F3; `shots/b1_before_win.png`, `shots/b1_after_win.png` |
| B2 `"Nope Mono"`: one notice, readable, not repeated | PASS | `shots/b2_t0_8_win.png` (notice), `shots/b2_t5_win.png` and `shots/b2_t15_win.png` (no notice) |
| B2 unrelated config change does not bring the notice back | PASS | `shots/b2_unrelated_1s_win.png` (no notice; font size changed, see F3) |
| B2 another missing name reports that name | PASS | `shots/b2_other_1s_win.png` ("Other Missing Mono") |
| B2 fixing the font is silent | PASS | `shots/b2_fixed_1s_win.png` (no notice) |
| B2 same in server mode | PASS | `shots/b2s_server_toast_0_8_win.png`, `shots/b2s_server_t7_win.png` (gone at 7 s), `shots/b2s_server_unrelated_win.png` (no notice) |
| B3 300-character font name | PASS | `shots/b3_long_1s_win.png`: quoted, wraps, ends with an ellipsis, names the font |
| B3 quotes, `<`, `&`, control characters in font name | PASS (note) | `shots/b3_quotes_1s_win.png`: `Font "No"pe <b>&amp;  [31m Mono" ...`; control bytes dropped |
| B4 settings-text 120x40 (CaskaydiaCove Mono and Nope Mono) | PASS | `shots/demo_CaskaydiaCoveNerdFontMono_120x40.png`, `shots/demo_NopeMono_120x40.png` |
| B4 settings-text 80x24 | PASS (note) | `shots/demo_CaskaydiaCoveNerdFontMono_80x24.png`, `shots/demo_NopeMono_80x24.png`: no overlap; the font list is cut at the bottom under a fade; the notice sits over the background at top right |
| B4 settings-text 52x18 | PASS (note) | `shots/demo_CaskaydiaCoveNerdFontMono_52x18.png`, `shots/demo_NopeMono_52x18.png`: the sample is cut with ellipses; the font list is cut under a fade; tabs become icons; no overlap |
| B4 settings-text 40x12 | FAIL | F4; `shots/demo_CaskaydiaCoveNerdFontMono_40x12.png`, `shots/demo_NopeMono_40x12.png` |
| C1 window opens and closes | PASS | a13 run: each window closed by close request; client process exited (`logs/win-a1sfish.log`, `logs/win-a1sunset.log`) |
| C2 `--standalone --cmd 'exit 0'` rc | PASS | rc 0 |
| C2 server-mode client `--cmd 'exit 0'` rc | PASS | rc 0, server stays up |
| C2 `--cmd 'exit 3'` (standalone and server) | NOT TESTED (rc) | the window stays open and shows `[process exited with status 3]` and `[press Enter, Space, or Ctrl+Shift+W to close]` (`shots/c2x_exit3_win.png`). The process does not exit, so rc 3 needs a key to close. Matches the design in `vein/main_tests.blood` lines 298-312 |
| C3 `--server-stop` | PASS | rc 0, server process gone |
| C4 1,000,000-line print | PASS | `shots/c4_million_win.png`: `1000000` then `END-MARK`, window alive |
| C5 broken TOML keeps old settings | PASS | `shots/c5_before_win.png` and `shots/c5_broken_win.png` (cursor size and window size unchanged); notice "TOML parse error at 3:13: expected a value"; process alive; later valid `font_size = 22` applied (`shots/c5_valid22_win.png`) |
| C6 idle CPU of one standalone window, 10 s | PASS | 0.1 % CPU; PSS 121 MB (see notes) |

## Failures and reproduction

F1 `shell = 42` gives no on-screen notice (minor).
1. Config `agent_notifications = false` plus `shell = 42`.
2. `vein --standalone --config CFG --cols 70 --rows 16`, screenshot within 1 s.
3. Observed: bash, no notice, no log line. Expected: a notice that names the value (`42`), like the string cases.

F2 Changing `shell` in a running server's config does not affect the next client window (behaviour to confirm).
1. Start `vein --server --config S` with `S` = `shell = "fish"`, and a client with an empty config.
2. Open `vein --config C --cols 70 --rows 16` with `VEIN_RUNTIME_DIR` of the server.
3. Observed: bash. Also, editing `S` from unset to `shell = "fish"` while the server runs, then opening a client: bash (`logs/a6_summary.json`, key `srv_c2_after_server_cfg_edit`).
4. Client config `shell = "fish"` gives fish. So in server mode the shell comes from the client config only. If that is intended, the check text is wrong; if not, this is a bug.

F3 A font change on a running window applies, but the grid is not refitted (the window keeps its pixel size, so the text wraps and is clipped).
1. `vein --standalone --config C --cols 70 --rows 16` with `font_family = "JetBrainsMono Nerd Font Mono"`, `font_size = 14.67`.
2. Edit C: `font_family = "CaskaydiaCove Nerd Font Mono"`, `font_size = 16`. Wait 3 s.
3. Observed: the new face and size apply (`shots/b1_after_win.png`); window size stays 656x405; the right prompt `8:39` wraps and `9` is cut off at the right edge. Same with font size 15 (`shots/b2_unrelated_1s_win.png`, `3.14.10` cut to `3.0`).
4. Lead's review of M3 accepted the fixed window size, so the defect may be the clipping, not the size. Decide whether the grid should follow the new cell size.

F4 `settings-text` at 40x12 hides the font and size controls (minor to medium).
1. `vein --demo --headless-mode settings-text --screenshot OUT.png --cols 40 --rows 12 --config C` with `font_family = "CaskaydiaCove Nerd Font Mono"`, `font_size = 16`.
2. Observed: only the tab icons, the sample (cut with ellipses) and the start of the "Font" label. No font list, size or spacing controls are visible, and no scroll cue. Scrolling was not tested (no keys).

## Incidents (my own)

- First server-mode runs read the wrong PID (the client, not the server) for the shell tree; fixed in `a13.py`. No effect on the product.
- The first window runs were not closed by the close request, because `confirm_close` defaults to true and shows a dialog. Test configs now set `confirm_close = false`. Leftover test windows were stopped by their own PIDs.
- My first process cleanup matched its own tool shell (its command line contains the test folder), and that shell was killed (exit 144). No owner process was touched. The tool was restarted.
- Window rules: 40 rules named `qa_*` (match `^vein-qa-...$`) remain registered in Hyprland. There is no removal function: `hyprctl eval` returns only `ok`, and no unregister function was found. No window of those classes exists, so they do nothing. They clear on the next Hyprland reload or restart. I did not reload the owner's session.

## Not tested

- Keyboard input of any kind: closing windows with Enter, Space or Ctrl+Shift+W (the rc of `--cmd 'exit 3'`), settings scrolling in B4 40x12 and 52x18, font list navigation.
- Focus: no test window ever took focus.
- Fallback notice for the server-PATH case (only the shell choice was checked on screen; the notice was gone from the screenshot).
- Notifications: `agent_notifications = false` everywhere; no notification was checked.

## Cleanup proof

- Processes: no process with the test folder in its exe, command line or environment remains (scan by `/proc`, exit list empty). All 64 PIDs recorded in `pids.txt` are gone.
- The owner's Vein window (class `vein`, pid 1436937) and its shells were not touched.
- Monitors (`hyprctl -j monitors`): `DP-1` (1920,0, focused) and `DP-3` (0,360). `VEINQA` removed (`hyprctl output remove VEINQA`, returned `ok`).
- Focus: `activewindow` is Alacritty, pid 2500, address 0x55fdf4d5ec30, as at the start.
- Files: everything I wrote is inside `/tmp/claude-1000/s/221927854212/scratchpad/m4test/`. Nothing in `~/.config`, `~/.bashrc`, `~/.local` or the project folder was written.

## Lead's review

- **F1:** by design. A value of the wrong type counts in the Settings warning total, as for every other key.
- **F2:** invalid test. `--config` makes the client run standalone, so A1 (server), A1.4, A1.6 and the B2 server rows never reached the server. Repeated with clients without `--config`: the server's config picks the shell, a bare name is looked up in the client's `PATH`, a server-only name falls back with a message, a changed config applies to the next window, and a missing font is reported once (also after a reload). `--cmd` and `--server-stop` return 0.
- **F3:** not a Vein defect. The grid was refitted; the leftover came from the owner's bash prompt, which drew its right part at the column of the old width.
- **F4:** accepted. At 40x12 the page scrolls.
- Startup on the same build (n=7): first visible frame 232 ms standalone, 53 ms resident (227 and 52 before); PSS 56 and 62 MB.
- Not tested: mouse or keyboard use of the font list, and a font installed while Vein runs.
- Prompt resize (build `d60917a5`): bash and fish (fish through a server) with a right-aligned prompt, widths 816 to 430 px, a burst of five resizes, font sizes 17 and 11: no ghost copies; fish sometimes gains an empty line. Before the fix each narrowing left one ghost. Not seen live: splits, hidden tabs, typed text (typed text passed over a PTY).
- Gate on the final tree: vt 478, vein 178, terminal 277, kit 66, Linux fallback 1, all pass. First frame 234 ms and 53 ms (n=5). Idle PSS 53 to 60 MB, with single runs of any build, old ones too, at 87 to 103.
