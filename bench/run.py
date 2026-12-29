"""Measurements behind bench/run.sh, which owns the virtual monitor. Not meant to be run alone."""
import argparse, json, os, select, signal, socket, statistics, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BENCH = os.path.join(ROOT, "bench")
OUT, VEIN = os.environ["OUT"], os.environ["VEIN"]
VTEBENCH = os.path.expanduser("~/Projects/third-repos/vtebench")
GRID = "40 120"
TERMS = {
    "alacritty": f"alacritty --config-file {BENCH}/alacritty.toml -e bash {{inner}}",
    "kitty": f"kitty --config {BENCH}/kitty.conf bash {{inner}}",
    "foot": f"foot -c {BENCH}/foot.ini bash {{inner}}",
    "vein": f"{VEIN} --standalone --config {BENCH}/vein.toml --cols 120 --rows 40 --cmd 'exec bash {{inner}}'",
    # A client of the resident server started below, which holds the config.
    "vein-resident": f"env VEIN_RUNTIME_DIR={OUT}/runtime {VEIN} --cols 120 --rows 40 --cmd 'exec bash {{inner}}'",
}
if b"--standalone" not in subprocess.run([VEIN, "--help"], capture_output=True).stdout:
    TERMS["vein"] = TERMS["vein"].replace(" --standalone", "")
    del TERMS["vein-resident"]
# Alacritty 0.17 on Wayland ignores window.dimensions here: winit maps the window at its 800x600
# default before the font is loaded, Hyprland takes that as the floating size, and the later
# resize request loses to the compositor's configure. So the compositor is told the size instead:
# 120x40 of its own 9x20 cells. The recorded grid is what proves it.
RULES = {"alacritty": ', size = "1080 800"'}
# The command each terminal runs. $EPOCHREALTIME first: it is the "shell is running" stamp.
STARTUP = r"""t=$EPOCHREALTIME; echo "$t" > {d}/t1
for i in {{1..40}}; do s=$(stty size); [ "$s" != "$l" ] && printf '\033[48;2;0;255;0m\033[2J\033[H'; l=$s; sleep 0.05; done
sleep 20"""
WAIT_GRID = r"""for i in {{1..20}}; do [ "$(stty size)" = "40 120" ] && break; sleep 0.1; done
stty size > {d}/size
"""
IDLE = WAIT_GRID + "sleep 20"
VTE = WAIT_GRID + """cd {vte} && ./target/release/vtebench --silent --max-secs 1 --dat {dat}
touch {d}/done
sleep 20"""


def hypr(*args):
    return subprocess.run(["hyprctl", *args], check=True, capture_output=True, text=True).stdout


def read(path):
    try:
        with open(path) as f:
            return f.read().strip()
    except OSError:  # gone, or a process that just exited
        return ""


def wait_for(what, path, timeout):
    end = time.time() + timeout
    while time.time() < end:
        if read(path):
            return read(path)
        time.sleep(0.01)
    raise RuntimeError(f"timed out waiting for {what}")


class Run:
    """One terminal window on the virtual monitor."""

    def __init__(self, term, script, tag):
        self.term = term
        self.d = os.path.join(OUT, "tmp", f"{term}-{tag}")
        os.makedirs(self.d, exist_ok=True)
        for name in ("t0", "t1", "pid", "size", "done"):
            if os.path.exists(os.path.join(self.d, name)):
                os.remove(os.path.join(self.d, name))
        inner, launch = f"{self.d}/inner.sh", f"{self.d}/launch.sh"
        with open(inner, "w") as f:
            f.write(script.format(d=self.d, vte=VTEBENCH, dat=f"{OUT}/{term}.dat") + "\n")
        with open(launch, "w") as f:
            f.write(f"#!/bin/sh\necho $$ > {self.d}/pid\ndate +%s.%N > {self.d}/t0\n"
                    f"exec {TERMS[term].format(inner=inner)} 2>{self.d}/stderr\n")
        os.chmod(launch, 0o755)
        self.pid = None

    def start(self):
        ws = monitor()["activeWorkspace"]["name"]
        rule = f'{{ workspace = "{ws} silent", float = true, no_initial_focus = true, no_anim = true{RULES.get(self.term, "")} }}'
        hypr("dispatch", f'hl.dsp.exec_cmd("{self.d}/launch.sh", {rule})')
        self.pid = int(wait_for(f"{self.term} to start", f"{self.d}/pid", 5))
        with open(f"{OUT}/pids", "a") as f:
            f.write(f"{self.pid} {os.path.basename(VEIN) if self.term.startswith('vein') else self.term}\n")
        return self

    def alive(self):
        return read(f"/proc/{self.pid}/stat").split(") ")[-1][:1] not in ("", "Z")

    def stop(self):
        if self.pid and self.alive():
            os.kill(self.pid, signal.SIGTERM)
            for _ in range(200):
                if not self.alive():
                    break
                time.sleep(0.01)
            else:
                os.kill(self.pid, signal.SIGKILL)
        time.sleep(0.15)


class Server:
    """`vein --server` for the vein-resident entry. Its windows get what the others' exec rules give
    them through a window rule on an app id of its own, so no other Vein window can match."""

    proc = None

    @classmethod
    def start(cls):
        app_id = f"vein-bench-{os.getpid()}"
        ws = monitor()["activeWorkspace"]["name"]
        hypr("eval", f'vein_bench_rule = hl.window_rule({{ name = "vein-bench", match = {{ class = "^{app_id}$" }}, '
             f'workspace = "{ws} silent", float = true, no_initial_focus = true, no_anim = true }})')
        os.makedirs(f"{OUT}/runtime", mode=0o700, exist_ok=True)
        os.chmod(f"{OUT}/runtime", 0o700)
        with open(f"{OUT}/server.log", "w") as log:
            cls.proc = subprocess.Popen([VEIN, "--server", "--config", f"{BENCH}/vein.toml"], stderr=log,
                                        env={**os.environ, "VEIN_RUNTIME_DIR": f"{OUT}/runtime",
                                             "VEIN_TRACE": "1", "BLOOD_UI_APP_ID": app_id})
        with open(f"{OUT}/pids", "a") as f:
            f.write(f"{cls.proc.pid} {os.path.basename(VEIN)}\n")
        time.sleep(1.5)
        if cls.proc.poll() is not None:
            raise RuntimeError(f"the server did not start: {read(OUT + '/server.log')}")

    @classmethod
    def stop(cls):
        if cls.proc:
            cls.proc.terminate()
            cls.proc.wait(5)
            hypr("eval", "vein_bench_rule:set_enabled(false)")

    @classmethod
    def window(cls):
        return next((c["size"] for c in json.loads(hypr("clients", "-j")) if c["pid"] == cls.proc.pid), None)

    @classmethod
    def present_ms(cls):
        return [float(l.split()[-2]) for l in read(f"{OUT}/server.log").splitlines() if "request to present" in l]


def monitor():
    return next(m for m in json.loads(hypr("monitors", "-j")) if m["name"] == "BENCH")


def green_at(x, y):
    ppm = subprocess.run(["grim", "-g", f"{x},{y} 2x2", "-t", "ppm", "-"], check=True, capture_output=True).stdout
    r, g, b = ppm[-3:]
    return g > 150 and g > r + 60 and g > b + 60


def startup_once(term, i):
    m = monitor()
    x, y = m["x"] + m["width"] // 2, m["y"] + m["height"] // 2
    events = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    events.connect(f"{os.environ['XDG_RUNTIME_DIR']}/hypr/{os.environ['HYPRLAND_INSTANCE_SIGNATURE']}/.socket2.sock")
    if green_at(x, y):
        raise RuntimeError("the probe point is green before launch")
    run = Run(term, STARTUP, f"start{i}")
    try:
        run.start()
        mapped = visible = None
        captures = []
        end = time.time() + 5
        while visible is None and time.time() < end:
            a = time.time()
            seen = green_at(x, y)
            b = time.time()
            captures.append(b - a)
            if mapped is None and select.select([events], [], [], 0)[0]:
                if b"openwindow>>" in events.recv(65536):
                    mapped = time.time()
            if seen:
                visible = b
        if term == "vein-resident" and Server.window() is None:
            raise RuntimeError(f"the server did not open the window: {read(run.d + '/stderr')[-500:]}")
        if visible is None:
            raise RuntimeError(f"{term}: no green frame within 5 s: {read(run.d + '/stderr')[-500:]}")
        t0 = float(wait_for("t0", f"{run.d}/t0", 1).replace(",", "."))
        t1 = float(wait_for("t1", f"{run.d}/t1", 1).replace(",", "."))
        return {"shell": (t1 - t0) * 1000, "mapped": (mapped - t0) * 1000 if mapped else None,
                "visible": (visible - t0) * 1000, "capture": statistics.median(captures) * 1000}
    finally:
        run.stop()
        events.close()


def cpu_ns(pid):
    total = 0
    for tid in os.listdir(f"/proc/{pid}/task"):
        total += int((read(f"/proc/{pid}/task/{tid}/schedstat") or "0").split()[0])
    return total


def pss_kb(pid):
    return next(int(l.split()[1]) for l in read(f"/proc/{pid}/smaps_rollup").splitlines() if l.startswith("Pss:"))


def idle_once(term):
    run = Run(term, IDLE, "idle")
    try:
        run.start()
        size = wait_for(f"{term} grid", f"{run.d}/size", 6)
        time.sleep(2.0)
        # A client only waits: the window and the shell's terminal are the server's.
        pid = Server.proc.pid if term == "vein-resident" else run.pid
        a, c0 = time.time(), cpu_ns(pid)
        time.sleep(3.0)
        cpu = (cpu_ns(pid) - c0) / ((time.time() - a) * 1e9) * 100
        window = next((c["size"] for c in json.loads(hypr("clients", "-j")) if c["pid"] == pid), None)
        pss = pss_kb(pid) + (pss_kb(run.pid) if pid != run.pid else 0)
        return {"grid": size, "pss_mb": pss / 1024, "idle_cpu": cpu, "window": window}
    finally:
        run.stop()


def vtebench_once(term):
    run = Run(term, VTE, "vte")
    try:
        run.start()
        size = wait_for(f"{term} grid", f"{run.d}/size", 6)
        end = time.time() + 90
        while not os.path.exists(f"{run.d}/done"):
            if time.time() > end or not run.alive():
                raise RuntimeError(f"{term}: vtebench did not finish: {read(run.d + '/stderr')[-500:]}")
            time.sleep(0.2)
        return size
    finally:
        run.stop()


def median(values):
    values = [v for v in values if v is not None]
    return f"{statistics.median(values):.0f} ({len(values)})" if values else "-"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", default="startup,idle,vtebench")
    ap.add_argument("--terms", default=",".join(TERMS))
    ap.add_argument("--runs", type=int, default=7)
    args = ap.parse_args()
    terms, parts = [t for t in args.terms.split(",") if t in TERMS], args.only.split(",")
    began = time.time()
    if "vein-resident" in terms:
        Server.start()
    grids, result = {}, {t: {} for t in terms}
    if "idle" in parts:
        for t in terms:
            result[t]["idle"] = idle_once(t)
            grids.setdefault(t, set()).add(result[t]["idle"]["grid"])
    if "startup" in parts:
        for i in range(args.runs):  # interleaved, so drift hits every terminal alike
            for t in terms:
                result[t].setdefault("startup", []).append(startup_once(t, i))
    if "vtebench" in parts:
        for t in terms:
            if os.path.exists(f"{OUT}/{t}.dat"):
                os.remove(f"{OUT}/{t}.dat")
            grids.setdefault(t, set()).add(vtebench_once(t))
    traced = Server.present_ms() if Server.proc else []
    Server.stop()
    with open(f"{OUT}/results.json", "w") as f:
        json.dump(result, f, indent=1)

    print(f"elapsed {time.time() - began:.0f} s; virtual monitor 1920x1080@180")
    for t in terms:
        window = result[t].get("idle", {}).get("window")
        print(f"grid {t}: {', '.join(sorted(grids.get(t, {'not checked'})))} (rows cols); window px {window}")
    bad = {t: g for t, g in grids.items() if g != {GRID}}
    if bad:
        sys.exit(f"run.py: refusing to compare: grids other than {GRID}: {bad}")

    def row(name, cell):
        print(f"{name:34}" + "".join(f"{cell(result[t]):>14}" for t in terms))

    print(f"\n{'median (n)':34}" + "".join(f"{t:>14}" for t in terms))
    if "startup" in parts:
        for key, name in (("shell", "launch to shell, ms"), ("mapped", "launch to window mapped, ms"),
                          ("visible", "launch to first visible frame, ms")):
            row(name, lambda r: median([s[key] for s in r["startup"]]))
        row("  grim capture period, ms", lambda r: median([s["capture"] for s in r["startup"]]))
        if traced:
            print(f"vein-resident, request to present inside the server: median {statistics.median(traced):.1f} ms, "
                  f"min {min(traced):.1f}, max {max(traced):.1f} (n={len(traced)}, all its windows)")
    if "idle" in parts:
        row("PSS after 2 s idle, MB (n=1)", lambda r: f"{r['idle']['pss_mb']:.0f}")
        row("idle CPU over 3 s, % of one core", lambda r: f"{r['idle']['idle_cpu']:.2f}")
    if "vtebench" in parts:
        print()
        subprocess.run([sys.executable, "-I", f"{BENCH}/table.py", OUT, *terms], check=True)


main()
