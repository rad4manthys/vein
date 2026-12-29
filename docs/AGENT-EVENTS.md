# Agent events

How a program in a Vein pane sets that pane's badge. Claude Code started from a pane does this by
itself; anything else (Codex, Cursor, a script) uses one of the two ways below.

| State | Badge | Meaning |
|---|---|---|
| `working` | `● working`, cyan | the agent is busy |
| `needs-you` | `! needs you`, gold, filled | it waits for a person |
| `done` | `✓ done`, green | finished; goes away once the pane has been seen |
| `failed` | `▲ failed`, red | gave up; goes away once seen |
| `idle` | none | running, nothing to show |
| `none` | none | gone; releases the pane |

A tab shows its most urgent pane: needs you, failed, done, working. "Seen" is the pane having the
focus in a focused window.

`Ctrl+Shift+A` (`next_agent`) goes to the next pane that needs you, failed or is done and unseen,
in that order, oldest first, across tabs and windows. The command palette lists every agent.

Desktop notifications (`notify-send`) come for needs you, done and failed, for every pane but the
focused one: title `NAME: state`, body the pane's directory name (cut at 96 characters), nothing
else. One per change.
`agent_notifications = false` turns them off.

## The command

```sh
[ -S "$VEIN_AGENT_SOCKET" ] && "$VEIN_BIN" --agent-event NAME --state STATE [--session ID]
```

`NAME` is the agent (`codex`, `cursor`, ...), `ID` tells its sessions apart. It prints nothing,
always exits 0 and does nothing outside Vein. Test the socket first, as above: a tmux session can
outlive Vein, and `VEIN_BIN` then points at whatever took its process number. A pane's shell is
given:

- `VEIN_BIN`: the running Vein (`/proc/PID/exe`), so a rebuild does not mix versions.
- `VEIN_AGENT_SOCKET`, `VEIN_PANE`: where to send, and the pane's random token.
- `VEIN_SHIM_DIR`: holds the `claude` shim; absent with `agent_hooks = false`.

Ownership: the first session (`NAME` + `ID`) to report owns the pane until it sends `none`, the
shell reports its command ended (`OSC 133 ; D`) or the pane exits; others are ignored, so a nested
agent cannot change the badge. A command that ends while the owner is `working` shows `failed` if
its status was not 0. An event never replaces one whose sender started later.

## Escape code

For anything that can print, also over SSH: `OSC 7501`, for example

```sh
printf '\033]7501;state=blocked\007'     # idle, working, blocked (needs you), done, error, clear
```

It changes only the pane that printed it, and is ignored while a command-line session owns it.
Anything printed can send it, so a pane's reports raise at most one notification in 5 s (badges and
"next agent" follow every one); the output cannot reset that. Hook events are not limited.

## Claude Code

Shell integration puts a `claude` script first on `PATH` after your startup files (bash, zsh, fish).
It runs the real `claude` with `--settings ~/.cache/vein/agent/claude-hooks.json`, which Claude
merges with your own; no Claude settings file is written. It adds nothing with `--settings`, `-p`,
`--print`, a first argument that is one lower-case word (a subcommand, so also a one-word prompt),
or outside a pane. `agent_hooks = false` turns it off; `shell_integration = false` too, except for
`--cmd`. Running `claude` by its full path skips the shim.

| Hook | State |
|---|---|
| `SessionStart`, `Interrupt` | idle |
| `UserPromptSubmit`, `PostToolUse`, `PostToolUseFailure`, `PermissionDenied`, `ElicitationResult` | working |
| `PermissionRequest`, `Elicitation`, `PreToolUse` of `AskUserQuestion`/`ExitPlanMode`, `Notification` of a permission or elicitation prompt | needs you |
| `Stop` | done; working while a background task other than a shell or monitor runs |
| `StopFailure` | failed |
| `SessionEnd` | none |

Open questions:

- No hook fires when a permission is granted. Enter or 1-9 typed into the pane (not pasted, no
  Ctrl, Alt or Super, not auto-repeat) is taken as the approval. If it answered nothing, Claude's
  6 s `Notification` brings `needs you` back. Not for `AskUserQuestion`, `ExitPlanMode` or
  elicitations.
- `PostToolUse`, `PostToolUseFailure` and `PermissionDenied` end `needs you` only if their
  `agent_id` and `tool_name` are the request's; `ElicitationResult` only ends an elicitation.
  `UserPromptSubmit`, `Stop`, `StopFailure`, `Interrupt` and `SessionEnd` always apply.
- The `Notification` names no tool: it keeps the asker already known and raises no second
  notification. If only the `Notification` arrived, any finished tool ends it.
- A killed Vein (SIGTERM, SIGKILL or a crash) leaves its socket file until the next Vein starts.
  Until then `-S` passes, and if the process number was reused, `VEIN_BIN` names that process.
- `PermissionRequest` carries no tool call id, so another call of the same tool by the same agent
  finishing still ends it.

## Socket

One per Vein process, `agent-PID.sock` in the directory described in `vein/README.md`, with the same
owner, mode and peer checks. One frame per connection, at most 512 bytes: version 1, kind 3, token,
start time (monotonic ns), state (0-5: none, idle, working, needs-you, done, failed), end flag,
kind of event (0-7), a 64-bit hash of who asked (`agent_id` and tool name), owner. Unknown tokens and malformed frames are dropped. Prompts, messages, tool input and paths
never leave the hook: it reads the session id, agent id, tool name, notification type and
background task types, sends only the session id and the hash, and stores and logs nothing.
