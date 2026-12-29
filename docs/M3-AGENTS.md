# M3: agents

Plan for acceptance criteria 7-9 of `BRIEF.md`. Written 2026-12-29. Built in two slices, each reviewed before the next.

## What the user gets

Several agents run in tabs and splits. Each pane says what its agent is doing, one shortcut goes to the next agent that needs attention, and a desktop notification comes when an agent in an unfocused pane asks or finishes.

## Decisions

1. **Explicit events only.** No state is ever guessed from output or silence.
2. **The user's Claude settings files are never edited.** Hooks are added per launch with `claude --settings FILE`, which merges with the user's own hooks.
3. **A private socket, not escape codes, for Claude.** Hooks have no terminal, and Claude Code's `terminalSequence` allows only OSC 0/1/2/9/99/777 and only from synchronous hooks. Writing to the pane's tty could split one of Claude's own sequences.
4. **OSC 7501 for every other program.** The parser already accepts it. It can only change the badge of the pane that printed it.
5. **No prompt, message or file content leaves the hook.** Events carry a state, not text.

## States

| State | Badge | Meaning |
|---|---|---|
| idle | none | an agent is open and waits for a prompt |
| working | cyan | a turn is running |
| needs you | gold, strongest | a permission, question or form is open |
| done | green until seen | the turn ended |
| failed | red until seen | the turn or the process ended with an error |

Each badge has an icon or word as well as a colour. No spinner: an idle or working Vein must not redraw on a timer.

"Seen" means the pane is focused in an active window. It clears the attention mark of done and failed. "Needs you" stays until an event ends it.

A tab shows the most urgent state of its panes: needs you, failed, done (unseen), working.

## Claude Code mapping

| Hook | State |
|---|---|
| `SessionStart` | idle, and this session owns the pane |
| `UserPromptSubmit` | working |
| `PermissionRequest`; `PreToolUse` of `AskUserQuestion` and `ExitPlanMode`; `Elicitation`; `Notification` of `permission_prompt`, `elicitation_dialog`, `elicitation_url_dialog` | needs you |
| `PostToolUse`, `PostToolUseFailure`, `PermissionDenied`, `ElicitationResult` | working |
| `Stop` | done; still working when `background_tasks` holds anything but `shell` and `monitor` |
| `StopFailure` | failed |
| `Interrupt` | idle |
| `SessionEnd` | none, and the pane has no owner |

- Measured on 2.1.358: auto mode does not fire `PermissionRequest`. Approving a permission fires nothing until the tool ends. Denying fires `Interrupt` (`permission_denied`) at once. An unanswered permission fires `Notification` (`permission_prompt`) after 6 s.
- **Approval by key.** While "needs you" comes from a permission, Enter or a digit 1-9 typed by the user into that pane means working. This is the one state change without an agent event. It does not apply to `AskUserQuestion`, `ExitPlanMode` or elicitations: they report their own answer at once. If the key did not answer the prompt, the 6 s notification may bring "needs you" back.
- **Only the asker clears the ask.** `PostToolUse`, `PostToolUseFailure` and `PermissionDenied` end "needs you" only when their `agent_id` and `tool_name` match the request, so a parallel tool or a subagent cannot hide an open prompt.
- **Owner:** the first session to report owns the pane until its `SessionEnd`, or until the shell reports the command ended (OSC 133 D) or the pane exits. Events of other sessions are ignored, so a `claude -p` that an agent runs does not change its badge.
- A command that ends while its agent was working, without `SessionEnd`, is failed if its exit code is not 0, otherwise none.
- **Order:** an event carries the monotonic time its hook started. An older event never replaces a newer one.

## Pieces

**`vein --agent-event AGENT EVENT`**, the hook command. Runs before any GPU, font or config work. Prints nothing (a `UserPromptSubmit` hook's stdout would reach the model), always exits 0, reads stdin with a limit, gives up after 1 s. Outside Vein it does nothing. Target: under 10 ms per call. Also `--state working|needs-you|done|failed|idle|none` for other agents.

**Socket.** One per Vein process in the private runtime directory, with the same directory and peer checks as the resident server; one bounded, versioned message per event. Each pane's shell gets `VEIN_AGENT_SOCKET` and a random `VEIN_PANE` token; an unknown token is ignored. Sockets of dead processes are removed at start. The hook runs Vein's binary only while the socket exists: a tmux session can outlive Vein, and its process number can then belong to another program. If the socket cannot be made, Vein works without badges and says why once in the log.

**Launch shim.** A `claude` script in Vein's cache, put first on `PATH` by the shell integration after the user's own startup files (bash, zsh, fish), so it also works under a fish function that calls `command claude`. It runs the real `claude` with `--settings` added, and changes nothing when: the user passes `--settings`, `-p` or `--print`; the first argument looks like a subcommand (one lower-case word); the pane variables are missing. It must never call itself. `agent_hooks = false` in the config turns it off.

**Interface.** Badge in the pane's top right corner (Vein has no pane header) and a sign in its tab; most urgent state on the tab; `Ctrl+Shift+A` (`next_agent`) goes to the next one: needs you first, then failed, then unseen done, oldest first, across tabs and windows; the palette lists every agent with its directory and state.

**Notifications.** For needs you, done and failed, when the pane is not focused in an active window. Text: agent, state and directory name only. One per change. `agent_notifications = false` turns them off. "Needs you" from a permission notifies at once, not after Claude's 6 s, and only once per request.

## Slices

- **M3a (built 2026-12-29, reviewed; the approval, asker and socket rules above are its fixes):** event command, socket, shim, state model, badges, `docs/AGENT-EVENTS.md` (format for Codex, Cursor and others).
- **M3b (built, reviewed and tested live 2026-12-29):** shortcut, palette list, notifications.

## Known limits

- In tmux, sessions share the pane they were started from, and a shell that puts its own `claude` first on `PATH` gets no badge.
- A lower-case first word is read as a subcommand, so `claude fix` and unquoted `claude explain this` get no badge. `claude "explain this"` does.
- A badge follows a mouse approval only when the tool ends.

## Tests

Table-driven: hook to state, ownership, ordering, tab priority, next-agent order, shim argument rules (run the script with a fake `claude`), malformed and oversized events. One socket round trip. Then live, by the tester: a real Claude Code session in Vein.
