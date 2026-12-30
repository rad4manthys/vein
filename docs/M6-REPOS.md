# M6: every repository an agent works on, in one Code view

The owner starts one agent in a parent folder (`~`), and it edits two or more repositories. Code only looks at
the pane's own directory, so it says "No repository here".

## What the user gets

- Code shows, in one list, every repository with changes that the focused pane's agent worked in, plus the
  pane's own repository. Each has a heading: name, branch, `+`/`-`, staged count. Last worked in comes first,
  but the order is fixed while Code is open, so rows do not jump under the cursor.
- `j`/`k` run through all files; `[` and `]` jump to the previous and next repository. `Space` keeps scrolling.
- `s`, `u`, `c` and `Enter` act on the repository of the selected file only. One commit never spans two.
- With a single repository the list looks as it does today.
- With no repository known, the changed ones up to two folders below the pane's directory are listed (hidden
  folders skipped, links not followed, bounded in number and time), under "Found below this folder".
- Repositories without changes are left out of the list, and appear when they get some.

## How repositories are found

From the agent's hook events, never by guessing from printed text:

- `file_path` / `notebook_path` of a finished tool, and the event's `cwd`.
- For a shell tool, the paths written in the command: absolute, `~/`, `$HOME/`, and relative ones, following each
  `cd` and `git -C`.
  Many agents edit through the shell: in one real session 444 shell calls against 5 file writes.
- Subagents' events count for the pane they run in.

The hook finds the enclosing repository itself (walking up to a `.git`) and sends only its root. Commands, file
names and contents never leave it. Roots live in memory, per pane, until the pane closes, so the work can be
reviewed after the agent has exited; at most 16, the oldest dropped. A path that is only read counts too: harmless, since only repositories
with changes are shown.

## Limits and acceptance

1. The hook stays within 1 ms of today's median, also with a 100 kB command; at most 32 candidates looked at.
2. An event may name any path, so a root is only ever read, with M4's rules. Vein never starts `git` for it
   unless the user presses `s`, `u` or `c`.
3. Two repositories edited by one agent started in a folder without a repository: both appear, by file tools, by
   shell and by a subagent. A second pane's agent does not leak into the first.
4. Worktrees and nested repositories appear as themselves. A removed repository goes away without an error.
5. Refresh: the 0.1% budget covers all repositories together; the selected one goes first.

## As built (where it differs or says more)

- **Headings** appear when more than one repository is listed, or the one listed is not the pane's own.
- **Search below the folder** runs when nothing the pane or its agent is known to have has anything to show (also
  when the pane's own repository is clean), once each time Code is opened. It looks at two levels, at most 4,000
  entries and 250 ms, and keeps the 16 repositories used last. It enters local filesystems only (by
  `/proc/self/mountinfo`): network, FUSE and automounts are skipped, and nothing is searched from a folder on one.
- **Order.** Nothing listed changes place while Code is open. A repository named meanwhile goes to the end; one
  the search had found stays where it is. "Found below this folder" never stands above a repository an agent
  named: its line is then left blank. Two ways into one worktree (a symlink) are listed once, under the name Git
  gives it.
- **Gone.** An entry named by an agent or found stands for that root only, and leaves the list when that is no
  longer a repository. The pane's own entry follows `cwd`; when the root around it changes it counts as another
  repository, and keys still waiting for the old root are dropped with a notice.
- **Selection.** It never crosses into another repository by itself. Within one it keeps its place as files come
  and go. When its repository has no file left (clean, after the agent's commit or `c`; gone; unreadable; another
  root), nothing is selected: `j` and `k` go to the files after and before where it was, `]` and `[` to the
  repositories there, or a click chooses. `s`, `u` and `c` are refused meanwhile. With a single repository it is
  as before: its next change is selected.
- **Pane.** Focusing another pane while Code is open makes a new list, as opening does.
- **Refresh.** A repository an agent names or works in is read at once. Otherwise: alone, the pace is M4's; with
  others, the selected file's repository is read every 2,000 times its scan cost (at most every 10 s) and each of
  the other `n` every `2,000 × n` times its own (at most every 5 minutes), from the start: they do not work up
  to it as the selected one does. Together that is 0.1% of a core while
  the selected one scans within 5 ms and no other costs more than `150 / n` ms; past those ceilings it is more.
- **One read runs at a time.** A read that never returns (a dead network mount named by an agent) stops all
  reading in Code until Vein is restarted.

