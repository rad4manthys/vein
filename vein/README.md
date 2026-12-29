# `vein`

The terminal: `vein.main`, derived from Blood's `apps/bterm` at v0.0.26 (MIT, see `../LICENSE`).
Internal prefixes (`bt_`, `dm_`, ...) are kept from upstream.

Run from the repository root:

```sh
export PATH="$HOME/.blood/bin:$PATH" BLOOD_CC="$PWD/tools/wgpu-clang"
blood build vein.main -o /tmp/vein
/tmp/vein
/tmp/vein --demo --headless-mode splits --screenshot /tmp/vein.png   # terminal|splits|palette|settings[-text]|agents[-palette|-jump]
```

Installed for daily use: `~/.local/bin/vein` (a copy, so builds in `target/` never touch it), plus
`assets/vein.desktop` with an absolute `Exec` (the desktop session's `PATH` lacks `~/.local/bin`) and
`assets/vein.svg`. To update, replace the file instead of writing into it; open windows keep running:
`install -m 755 NEW ~/.local/bin/vein.new && mv -T ~/.local/bin/vein.new ~/.local/bin/vein`.

Config: `~/.config/vein/config.toml`. Defaults: theme `Crimson`, font `JetBrainsMono Nerd Font Mono`.
The file is reloaded when it changes (inotify). `VEIN_TRACE=1` prints frame pacing in single-pane
runs, and on a server the time from each request to its first presented frame.
`shell = "fish"` (a name in `PATH` or an absolute path, no arguments) sets the shell of new
interactive panes; unset is `$SHELL`. `$SHELL` inside the pane and `--cmd` are unaffected.
`font_weight` (`"thin"` to `"black"`, or 100 to 900) sets normal text's weight, also in Settings > Text.

## Resident mode

```sh
vein --server        # no window; keeps the GPU device, pipelines and fonts warm (takes --config)
vein                 # opens its window in the server when one runs, else standalone
vein --standalone    # never contacts a server
vein --server-stop   # closes the server and every window it has
```

A normal `vein` does **not** become a server: that would make every window share one crash, and
would change what `vein` does for anyone who did not ask. **In a server one crash takes down every
window.** A sample systemd user unit is in `docs/vein-server.service` (nothing installs it).

- Passed to the server: cols, rows, directory, `--cmd`, `--dark`/`--light` and the client's
  environment (UTF-8 entries only), so the shell is the launching terminal's, not the server's.
  Config, keys and `TERM`-style variables vein sets itself are the server's.
- The client exits when its window closes, with the `--cmd` exit code (as standalone, a failing
  command keeps the window open until a key). `--server-stop` while a command runs gives 0, like
  closing its window.
- Killing the client closes its window and hangs up its shell. Quit closes only that client's
  windows. The server has no quick-terminal hotkey.
- Server windows are not children of the launching process: Hyprland `exec` rules do not apply to
  them; use `windowrule`s.
- The client runs standalone for `--demo`, `--ws`, `--screenshot`, `--config`, `VEIN_LATENCY`, a
  failed connect, a request it could not send whole, or an explicit `Refused` (for example a
  different `WAYLAND_DISPLAY`).
- A `--cmd` is never run twice. Once its request is sent, no answer within 3 s, a malformed one or a
  cut connection prints a message and exits 1; the command may or may not have run. An interactive
  shell falls back to standalone instead.

### Socket

`$XDG_RUNTIME_DIR/vein/sock` (`VEIN_RUNTIME_DIR` replaces the base, for tests). The base must be
yours and not writable by others; `vein/` must be yours, mode 0700, not a symlink; the socket is
0600. Without `vein/sock` the client starts standalone. There is no `/tmp`
fallback and no abstract socket. Both ends check the peer's uid (`SO_PEERCRED`). `vein/lock` is
held with `flock` while the server lives, and only its holder removes a stale socket. Environment
values are never logged.

Frames are a u32 LE length, u16 version (1), u8 kind, payload; strings are a u32 length and UTF-8
without NUL. Client: `Open` (cols 1-1000, rows 1-500, theme, cwd, cmd, environment) or `Stop`.
Server: `Accepted`, `Exit(code)`, `Refused(reason)`, `Stopping`. Limits: request 1 MiB, reply 512 B,
cwd 4 KiB (absolute), cmd 64 KiB, 4096 environment entries of 128 KiB, 2 s to send a request,
16 unfinished and 64 open connections. Anything else is refused and the connection closed.

## Agent badges

A pane running Claude Code shows working, needs you, done or failed; its tab shows the most urgent
one. It works from real hook events added to that launch only, so your Claude settings are not
touched. `agent_hooks = false` turns that off. Other agents: `docs/AGENT-EVENTS.md`.

`Ctrl+Shift+A` goes to the next agent that needs you, and the palette lists all of them. A desktop
notification (through `notify-send`; agent, state and directory name only) comes when a pane you
are not looking at asks, finishes or fails; `agent_notifications = false` turns it off. For another
window Vein asks the compositor with xdg-activation: Hyprland focuses it when
`misc:focus_on_activate` is on and otherwise only marks it urgent. X11 has no window jump.

Every Vein with a window, standalone too, listens on `agent-PID.sock` in the directory below (it
creates `vein/` for that), and removes the sockets of dead processes. If it cannot, Vein works
without badges and says why once in the log.

## Password prompts

Echo-off is read after a pane's output or input, then 50, 150, 350, 750 and 1550 ms later, and not
again until the pane is active. A program that turns echo off more than 1.5 s after its last output,
printing nothing, is noticed only at the next activity.
