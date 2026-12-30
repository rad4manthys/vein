# M4: the Code view

Brief: criteria 10 and 11 of `BRIEF.md`. The owner also wants a selected file to be **editable** with
live changes, and separate full views instead of a permanent split.

## What the user gets

1. `Ctrl+;` switches the window between **Agents** (the terminals) and **Code**. Each side keeps
   its focus, scroll, selection and input. Terminals keep running while Code is shown.
2. Code shows the Git repository of the pane that had the focus, from its directory.
3. **Left:** changed files with status, `+` and `-` counts, and whether they are staged. Groups:
   conflicts, changed, untracked.
4. **Right:** the selected file against `HEAD`, syntax coloured, with old and new line numbers.
5. It is live: an agent's edit appears by itself, keeping the selected file and the scroll position.
6. `Enter` opens the file in the user's editor **in place of the diff**, at the line being read. Leaving
   the editor returns to the updated diff.

| Key | Does |
|---|---|
| `Up`/`Down`, `j`/`k` | select a file |
| `n`/`p` | next and previous change in the diff |
| `PageUp`/`PageDown`, `Space`, wheel | scroll the diff |
| `Enter`, `e` | edit; a double click on a file too |
| `Ctrl+Shift+F`, `Ctrl+Shift+C` | find and copy, as in a terminal |

Plain keys work only in Code and never reach a terminal. The view switch is an ordinary action: in the
palette, in Settings > Shortcuts and rebindable. While the editor runs it gets every key except Vein's
own chords.

Empty states say what is going on: no repository here, nothing changed, reading, could not read (why).

## Decisions

- **Reading Git:** Blood's `git` package (pure Blood, read only). No `git` process, so a hostile
  repository's filters, hooks, `textconv` or `fsmonitor` never run. M4 never writes to a repository.
- **The diff is a pane without a shell:** rows become terminal text fed to a `PaneState` with its own
  scrollback. Font, weight, selection, copy, find and drawing come for free. Rendered again on a new
  width, theme or diff, keeping the line at the top.
- **File text is untrusted.** Before it reaches the pane every C0, DEL and C1 control becomes a visible
  symbol (the final CR only when line endings are mixed or changed), tabs become spaces, invalid UTF-8 becomes U+FFFD, and bidirectional controls and zero-width
  characters are shown as `<U+202E>`. The same for paths in the list. An escape sequence inside a file must never be
  interpreted.
- **Opening files:** never follow a symlink (show its target as the content), never open anything but a
  regular file (no FIFO or device), never leave the repository root.
- **Editor:** `$VISUAL`, `$EDITOR`, then `nvim`, `vim`, `vi`, `nano`. The variable may hold arguments, so
  run it as Git does: `sh -c '<editor> "$@"' <editor> +LINE /absolute/path`. The path is always an
  argument, never part of the shell text. `+LINE` only for editors known to take it.
- **Live updates:** no watch on the tree. While Code is visible and the window focused, scan again after
  `max(1 s, 50 x the last scan)`. Each scan that finds nothing new doubles the wait. Neither goes past the
  ceiling, `clamp(1000 x the last scan, 1 s, 10 s)`, which keeps within 0.1% of a core. A change, output in any pane of the window, an agent event, or a key in Code goes back to the
  short wait. Scan at once on switching, on leaving the editor and when the window gets the focus back.
  Hidden Code does nothing at all.
- **Threads:** scanning, diffing and colouring run on a task. The UI thread never touches the
  repository. A result for a file no longer selected is dropped.

## Limits

| What | Limit | Beyond it |
|---|---|---|
| files listed | 5,000 | "and N more" |
| file size, each side | 2 MiB coloured, 8 MiB plain | a note instead of a diff |
| diff rows | 20,000 | a note at the end |
| row length | 2,000 characters | cut, with a mark |
| binary | NUL in the first 8 KiB | "binary file", with both sizes |

## Contract between data and view

`vein/code_types.blood`, `namespace vein`. The names below are fixed; adapt only what the language needs.

```
priv enum CodeKind { Modified, Added, Deleted, Untracked, Conflict, TypeChanged }
priv struct CodeFile {
    path: str,            // relative to the root, for opening
    label: str,           // the same made safe to show
    kind: CodeKind, staged: bool, unstaged: bool,
    added: u32, removed: u32,
    counted: bool,        // false: counts unknown (binary, too large, or not read yet)
}
priv struct CodeSnapshot {
    root: str, branch: str,          // branch name, or a short commit when detached
    files: Vec<CodeFile>,            // conflicts, changed, untracked; by path in each
    more: u64,                       // files beyond the limit
    took_ns: u64,
}
priv enum CodeRowKind { Hunk, Context, Added, Removed, Note }
priv struct CodeRow {
    kind: CodeRowKind, old_no: u32, new_no: u32,   // 0: none
    text: str,                       // already safe, without a newline
    span_from: u32, span_to: u32,    // into CodeDiff.spans, byte offsets in `text`
}
priv struct CodeDiff { path: str, rows: Vec<CodeRow>, spans: Vec<syntax.Span> }

priv fn code_scan(cwd: str) -> Result<CodeSnapshot, CodeError>
priv fn code_diff(root: str, file: CodeFile) -> Result<CodeDiff, CodeError>
priv enum CodeError { NoRepository, Failed(str) }
```

The view turns `CodeRow`s into terminal text; the data side knows nothing about colours or width.

## Slices

- **A, data:** `code_types.blood`, `code_git.blood`, their tests. No UI.
- **B, view:** switch, list, diff pane, keys, live updates, headless modes `code`, `code-empty`,
  `code-norepo`. Starts on made-up data, then takes A.
- **C, editor** in place of the diff.
- Then an independent test pass, then the owner.

Later, after the owner has used it: stage and unstage, commit from the view, changes since the branch
started (not only since `HEAD`), side by side.

## Acceptance

1. Same files, states and counts as `git status --porcelain=v1 -uall` and `git diff HEAD --numstat
   --no-renames` on the fixtures and on at least five real local repositories (read only). Differences
   are explained by name, not hidden.
2. Fixtures: staged and unstaged in one file, deleted, new, untracked in folders, ignored, conflict,
   mode change, symlink, submodule, no commits yet, detached, linked worktree, no final newline, CRLF,
   binary, spaces, Unicode and a newline in names, a name starting with `-` or `+`.
3. Hostile fixtures: a file and a file name holding OSC 52, a title change, `CSI 2J` and bidirectional
   controls; a FIFO; a symlink to `/etc/passwd`; a `.git/config` with an `fsmonitor` and a filter
   command that would create a marker file. Nothing is interpreted, followed or run; nothing hangs.
4. Switching keeps focus, scroll, selection and half-typed input on both sides, in splits, tabs, several
   windows and `--server` mode.
5. **Speed.** Switch to Code: one frame, with the list following in at most 50 ms on this repository.
   Startup, idle CPU, vtebench and memory before Code is first opened: unchanged. Code open and nothing
   changing: at most 0.1% of a core on this repository.
6. Gate of `AGENTS.md`; tests lean and table-driven.
