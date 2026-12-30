# M5: stage and commit from the Code view

| Key in Code | Does |
|---|---|
| `s` | stage the selected file, all of its changes |
| `u` | unstage it; the file on disk is not touched |
| `c` | commit what is staged |
| `Ctrl+Shift+C` | copy from the diff without line numbers or `+`/`-` |

No discard, no push, no amend, no staging of single hunks. Nothing is written without one of these keys.

## Decisions

- **Reading stays as it is** (Blood's `git` package, no process). Only `s`, `u` and `c` start `git`.
- `git` is found through absolute `PATH` entries only and run by absolute path, in the repository root, with
  the window's client environment, `GIT_LITERAL_PATHSPECS=1` and `-c core.fsmonitor=false`. The path is one
  argument after `--`, never shell text.
- Stage: `git add -A -- PATH`. Unstage: `git restore --staged -- PATH`; before the first commit,
  `git rm --cached -- PATH`. As in a shell, `git add` runs the clean filters the repository configures.
- **Commit runs plain `git commit` in the diff's place**, in the same kind of pane as the editor. The message
  editor, hooks, signing and passphrase prompts then work as they do in a terminal, and leaving the message
  empty cancels. Vein never writes a message.
- `s` and `u` run off the UI thread, one at a time, and rescan at once. A failure (such as `index.lock`) shows
  Git's first error line, made safe to show. A lock file is never removed.
- Refused with a reason: staging a conflict (it would mark it resolved), a name that is not UTF-8, a commit
  with nothing staged or with conflicts, any of the three while the editor or a commit is open.
- The list shows staged, unstaged and partly staged differently, and how many files are staged.

## Acceptance

1. After each action the index and the files equal what the same `git` command gives in a copy: modified, new,
   deleted, partly staged, mode change, symlink, no commits yet, linked worktree, names with spaces, `*`,
   `:(top)`, a leading `-` and a newline.
2. Unstaging never changes a file on disk. No key acts on a file other than the selected one, also when the
   list changes at that moment.
3. Commit: a normal one, a cancelled one, a failing hook (its output can be read), and nothing left running.
4. Copy gives the exact source text over wrapped lines, a tab as a tab when its first cell is selected,
   and leaves hunk headers out.
5. With Code closed nothing changes in speed or memory. Gate of `AGENTS.md`; lean tests.
