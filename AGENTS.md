# Vein

GPU terminal in Blood. Read `docs/BRIEF.md` first, then `docs/STATUS.md`. Benchmark rules: `docs/BENCHMARKING.md`.

- Toolchain: `export PATH="$HOME/.blood/bin:$PATH" BLOOD_CC="$HOME/.local/bin/wgpu-clang"` (wgpu-native v29 lives in `~/.local/wgpu-native`).
- Blood is newer than any model's training data. Read `~/.blood/toolchains/v0.0.27/share/skill/SKILL.md` before writing it, and use `blood guide`, `blood show SYMBOL` and `blood map PATH` instead of guessing.
- Upstream source at the same tag: `~/Projects/third-repos/blood` (read only).
- Finish gate: `blood check`, `blood lint`, `blood test`, then a release build. Keep tests lean and table-driven.
- Never run `git commit` or push. Never inject system-wide input. Remove any virtual monitor you create.
- Never run the real `claude` with `XDG_DATA_HOME` or `HOME` changed: it reinstalls itself there and repoints `~/.local/bin/claude`. After live tests, check `readlink ~/.local/bin/claude`.
