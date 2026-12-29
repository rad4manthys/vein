# Vein: a GPU terminal for agents and code

Name chosen by the owner on 2026-12-29. Written in Blood, Linux/Wayland first. Personal tool, pre-alpha language: not for production secrets.

## Outcome

The owner replaces Alacritty + tmux for daily agent work with one window that is faster than the old setup, matches the desktop, and says which agent needs attention.

## Decisions

- Own application on top of Blood's MIT packages (`vt`, `ui`, `ui.terminal`, `pty`), started from `apps/bterm` at tag v0.0.26. Keep the MIT notice. Do not write a VT parser from scratch: the stock one already beats Alacritty on most of vtebench.
- Toolchain pinned to Blood 0.0.26. Packages we patch are vendored at that tag, with every local change listed in `vendor/PATCHES.md`.
- Agent state comes only from explicit events (hooks, OSC sequences, process exit). Never infer "finished" from silence.
- "Fastest" is a benchmark result against named terminals and versions, never a slogan.

## Acceptance criteria

**Speed** (120x40, same font, same machine, against Alacritty 0.17.0, Kitty 0.51.1, Foot 1.29.0)
1. vtebench median equal to or better than the best of the three in every benchmark that is not limited by the kernel PTY.
2. Launch to running shell: at most Foot's (~29 ms at baseline).
3. Launch to first visible frame: at most Alacritty's. New window from a resident process: under 30 ms.
4. Key press to present: at most one frame at 180 Hz, measured in-process. Idle CPU 0%.

**Pretty**
5. Crimson theme matching `~/.config/alacritty/crimson-makima.toml`: background #181818, red #dc143c, cyan #68c8c0 cursor and selection. Never a light theme by default.
6. CJK, emoji, Nerd Font glyphs and all toolbar icons render, with no missing-glyph boxes.

**Agents**
7. Each pane running an agent shows one state: working, needs you, done, failed.
8. One shortcut jumps to the next agent that needs attention. Desktop notification when an unfocused agent finishes or asks.
9. Claude Code first, through its hooks; the event format is documented so Codex and Cursor can follow.

**Code**
10. Ctrl+backtick switches between Agents and Code without losing focus, scroll or input in either.
11. Code view lists changed files of the pane's repository and shows a syntax-highlighted diff. Editing opens `$EDITOR` in a pane.

## Out of scope for v1

Built-in editor, LSP, automatic agent-to-agent turns, canvas view, macOS/Windows polish, remote sync, auto-commit.

## Milestones

M1 foundation and Linux polish (5, 6) -> M2 speed (1-4) -> M3 agents (7-9) -> M4 code view (10, 11) -> independent test pass, then the owner's own test.
