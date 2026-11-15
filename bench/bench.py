#!/usr/bin/env python3
"""Reproducible measurements for a desktop shell running under Hyprland.

    bench.py idle eclipsed --seconds 60       memory, CPU and wake-ups while idle
    bench.py startup eclipsed -- eclipsed     exec -> first layer surface on screen
    bench.py latency --layer '^eclipse-osd$' -- pkill -RTMIN+6 -x eclipsed
                                              command -> a matching layer appears

Every mode works the same way for any shell (Eclipse, Noctalia, ...), so results can be
compared. Memory comes from /proc/<pid>/smaps_rollup and is summed over the named process
and all of its descendants:

    RSS   everything resident, shared libraries counted in full for every user
    PSS   shared pages divided by the number of processes sharing them (the fair number)
    USS   private pages only: what would be freed if the process exited

Only the standard library is used. Nothing here needs root.
"""
import argparse
import json
import os
import re
import shlex
import socket
import subprocess
import sys
import time

TICK = os.sysconf("SC_CLK_TCK")


# ------------------------------------------------------------------ processes
def comm(pid):
    try:
        with open(f"/proc/{pid}/comm") as f:
            return f.read().strip()
    except OSError:
        return ""


def all_pids():
    return [int(p) for p in os.listdir("/proc") if p.isdigit()]


def ppid(pid):
    try:
        with open(f"/proc/{pid}/stat") as f:
            return int(f.read().rsplit(")", 1)[1].split()[1])
    except (OSError, IndexError, ValueError):
        return 0


def tree(name):
    """Every process called `name` owned by us, plus its descendants."""
    me = os.getuid()
    pids = all_pids()
    roots = [p for p in pids if comm(p) == name[:15] and os.stat(f"/proc/{p}").st_uid == me]
    parents = {p: ppid(p) for p in pids}
    out = set(roots)
    grew = True
    while grew:
        grew = False
        for p, pp in parents.items():
            if pp in out and p not in out:
                out.add(p)
                grew = True
    return sorted(out)


def smaps(pid):
    vals = {}
    try:
        with open(f"/proc/{pid}/smaps_rollup") as f:
            for line in f:
                m = re.match(r"(\w+):\s+(\d+) kB", line)
                if m:
                    vals[m.group(1)] = int(m.group(2))
    except OSError:
        pass
    return vals


def cpu_ticks(pid):
    try:
        with open(f"/proc/{pid}/stat") as f:
            f_ = f.read().rsplit(")", 1)[1].split()
        return int(f_[11]) + int(f_[12])  # utime + stime
    except (OSError, IndexError, ValueError):
        return 0


def threads_and_switches(pid):
    n = vol = invol = 0
    try:
        for tid in os.listdir(f"/proc/{pid}/task"):
            n += 1
            with open(f"/proc/{pid}/task/{tid}/status") as f:
                for line in f:
                    if line.startswith("voluntary_ctxt_switches"):
                        vol += int(line.split()[1])
                    elif line.startswith("nonvoluntary_ctxt_switches"):
                        invol += int(line.split()[1])
    except OSError:
        pass
    return n, vol, invol


def memory(pids):
    tot = {"Rss": 0, "Pss": 0, "Pss_Anon": 0, "Pss_File": 0, "Pss_Shmem": 0, "Private_Clean": 0,
           "Private_Dirty": 0, "Swap": 0}
    for p in pids:
        s = smaps(p)
        for k in tot:
            tot[k] += s.get(k, 0)
    tot["Uss"] = tot["Private_Clean"] + tot["Private_Dirty"]
    return tot


# ------------------------------------------------------------------ Hyprland
def hypr(cmd):
    sig = os.environ.get("HYPRLAND_INSTANCE_SIGNATURE")
    if not sig:
        sys.exit("bench: not inside a Hyprland session (HYPRLAND_INSTANCE_SIGNATURE is unset)")
    path = f"{os.environ.get('XDG_RUNTIME_DIR', '/tmp')}/hypr/{sig}/.socket.sock"
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(path)
    s.sendall(cmd.encode())
    out = b""
    while chunk := s.recv(65536):
        out += chunk
    s.close()
    return out.decode(errors="replace")


def layers():
    """[(namespace, pid)] for every mapped layer surface."""
    out = []
    try:
        data = json.loads(hypr("j/layers"))
    except (json.JSONDecodeError, OSError):
        return out
    for mon in data.values():
        for level in mon.get("levels", {}).values():
            for layer in level:
                out.append((layer.get("namespace", ""), layer.get("pid", 0)))
    return out


def environment():
    mons = json.loads(hypr("j/monitors"))
    ver = json.loads(hypr("j/version"))
    return {
        "hyprland": ver.get("version") or ver.get("tag", "?"),
        "kernel": os.uname().release,
        "monitors": [f"{m['name']} {m['width']}x{m['height']}@{m['refreshRate']:.0f} scale {m['scale']}" for m in mons],
    }


# ------------------------------------------------------------------ modes
def mode_idle(a):
    pids = tree(a.name)
    if not pids:
        sys.exit(f"bench: no process called {a.name}")
    t0 = time.monotonic()
    cpu0 = sum(cpu_ticks(p) for p in pids)
    sw0 = [threads_and_switches(p) for p in pids]
    samples = []
    while time.monotonic() - t0 < a.seconds:
        time.sleep(min(5, a.seconds))
        samples.append(memory(tree(a.name)))
    dt = time.monotonic() - t0
    pids = tree(a.name)
    cpu_ms = (sum(cpu_ticks(p) for p in pids) - cpu0) * 1000 / TICK
    sw1 = [threads_and_switches(p) for p in pids]
    mem = samples[-1]
    res = {
        "mode": "idle",
        "name": a.name,
        "processes": [f"{p}:{comm(p)}" for p in pids],
        "threads": sum(s[0] for s in sw1),
        "seconds": round(dt, 1),
        "rss_mb": round(mem["Rss"] / 1024, 1),
        "pss_mb": round(mem["Pss"] / 1024, 1),
        "uss_mb": round(mem["Uss"] / 1024, 1),
        "pss_anon_mb": round(mem["Pss_Anon"] / 1024, 1),
        "pss_file_mb": round(mem["Pss_File"] / 1024, 1),
        "pss_shmem_mb": round(mem["Pss_Shmem"] / 1024, 1),
        "swap_mb": round(mem["Swap"] / 1024, 1),
        "pss_min_max_mb": [round(min(s["Pss"] for s in samples) / 1024, 1), round(max(s["Pss"] for s in samples) / 1024, 1)],
        "cpu_ms": round(cpu_ms),
        "cpu_percent_of_one_core": round(cpu_ms / (dt * 10), 3),
        "wakeups_per_second": round((sum(s[1] for s in sw1) - sum(s[1] for s in sw0)) / dt, 2),
        "environment": environment(),
    }
    print(json.dumps(res, indent=2))


def mode_startup(a):
    if tree(a.name):
        sys.exit(f"bench: {a.name} is already running; stop it first")
    before = set(layers())
    t0 = time.monotonic()
    proc = subprocess.Popen(a.cmd, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                            start_new_session=True)
    first = None
    while time.monotonic() - t0 < a.timeout:
        now = set(layers())
        if now - before:
            first = time.monotonic() - t0
            break
        time.sleep(0.001)
    time.sleep(a.settle)
    pids = tree(a.name)
    mem = memory(pids)
    print(json.dumps({
        "mode": "startup",
        "name": a.name,
        "command": a.cmd,
        "first_surface_ms": None if first is None else round(first * 1000, 1),
        "cpu_ms_after_settle": round(sum(cpu_ticks(p) for p in pids) * 1000 / TICK),
        "settle_seconds": a.settle,
        "pss_mb_after_settle": round(mem["Pss"] / 1024, 1),
        "pid": proc.pid,
    }, indent=2))


def mode_latency(a):
    pat = re.compile(a.layer)
    times = []
    for i in range(a.runs):
        deadline = time.monotonic() + a.timeout
        while any(pat.search(ns) for ns, _ in layers()):  # wait for the previous one to go away
            if time.monotonic() > deadline:
                sys.exit(f"bench: a layer matching {a.layer} never went away")
            time.sleep(0.05)
        time.sleep(a.gap)
        cmd = a.cmd if i % 2 == 0 or not a.alt else shlex.split(a.alt)
        t0 = time.monotonic()
        subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        seen = None
        while time.monotonic() - t0 < a.timeout:
            if any(pat.search(ns) for ns, _ in layers()):
                seen = (time.monotonic() - t0) * 1000
                break
            time.sleep(0.0005)
        if seen is not None:
            times.append(seen)
        if a.after:
            time.sleep(a.hold)
            subprocess.run(a.after, shell=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    times.sort()
    print(json.dumps({
        "mode": "latency",
        "layer": a.layer,
        "command": a.cmd,
        "runs": a.runs,
        "seen": len(times),
        "ms": [round(t, 1) for t in times],
        "median_ms": round(times[len(times) // 2], 1) if times else None,
        "min_ms": round(times[0], 1) if times else None,
        "max_ms": round(times[-1], 1) if times else None,
    }, indent=2))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="mode", required=True)

    i = sub.add_parser("idle", help="memory, CPU and wake-ups of a running shell")
    i.add_argument("name")
    i.add_argument("--seconds", type=float, default=60)
    i.set_defaults(fn=mode_idle)

    s = sub.add_parser("startup", help="time from exec to the first layer surface")
    s.add_argument("name")
    s.add_argument("--timeout", type=float, default=15)
    s.add_argument("--settle", type=float, default=5)
    s.add_argument("cmd", nargs="+")
    s.set_defaults(fn=mode_startup)

    lat = sub.add_parser("latency", help="time from a command to a matching layer surface appearing")
    lat.add_argument("--layer", required=True, help="regex for the layer namespace to wait for")
    lat.add_argument("--runs", type=int, default=5)
    lat.add_argument("--gap", type=float, default=0.5, help="pause before each run")
    lat.add_argument("--timeout", type=float, default=5)
    lat.add_argument("--alt", default="", help="command for every second run (e.g. volume down after up)")
    lat.add_argument("--after", default="", help="shell command run after each sample (e.g. to close a panel)")
    lat.add_argument("--hold", type=float, default=0.3, help="how long to leave the surface up before --after")
    lat.add_argument("cmd", nargs="+")
    lat.set_defaults(fn=mode_latency)

    a = ap.parse_args()
    a.fn(a)


if __name__ == "__main__":
    main()
