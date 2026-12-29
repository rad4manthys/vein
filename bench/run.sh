#!/bin/bash
# Benchmarks Alacritty, Kitty, Foot and Vein on a temporary virtual monitor (docs/BENCHMARKING.md).
# Usage: bench/run.sh [--only startup,vtebench,idle] [--terms alacritty,kitty,foot,vein,vein-resident] [--runs N]
# VEIN=path picks the Vein binary (default target/vein). Results go to OUT (default target/bench).
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
export VEIN=${VEIN:-$root/target/vein}
export OUT=${OUT:-$root/target/bench}
monitor=BENCH
mkdir -p "$OUT"
: > "$OUT/pids"
if hyprctl monitors | grep -q "^Monitor $monitor "; then
    echo "run.sh: monitor $monitor already exists; another run is active or left it behind" >&2
    exit 1
fi
cleanup() {
    # Only what this run started: each pid file line is "pid command-marker".
    while read -r pid marker; do
        if grep -qa -- "$marker" "/proc/$pid/cmdline" 2>/dev/null; then kill "$pid" 2>/dev/null || true; fi
    done < "$OUT/pids"
    hyprctl eval 'if vein_bench_rule then vein_bench_rule:set_enabled(false) end' >/dev/null
    hyprctl output remove "$monitor" >/dev/null
}
trap cleanup EXIT
trap 'exit 130' INT TERM
hyprctl output create headless "$monitor" >/dev/null
hyprctl eval "hl.monitor({ output = \"$monitor\", mode = \"1920x1080@180\", position = \"auto-right\", scale = 1 })" >/dev/null
sleep 1
python3 -I "$root/bench/run.py" "$@"
