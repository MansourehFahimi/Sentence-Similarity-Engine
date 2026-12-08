#!/usr/bin/env python3
"""Benchmark baseline vs indexed on the same binary.

Usage:
  python benchmark/bench.py --exe "dist/bin/sentence_detector" --data data/bench --out benchmark/results/run1

--exe is a command line (split like a shell), so a mock can be "python benchmark/mock_detector.py".
For every dataset folder under --data (needs main_doc.txt, documents/, manifest.json) it:
  1. runs both modes once and requires exit code 0 and identical stdout (equivalence),
  2. does one warm-up run per mode,
  3. does --runs measured runs per mode, alternating which mode goes first,
     stdout sent to the null device, stderr (from --timings) captured.
Any nonzero exit code or timeout aborts the benchmark with an error.
Outputs: raw_runs.csv, summary.csv, plot.png, environment.json in --out.
"""
import argparse
import csv
import json
import os
import platform
import re
import shlex
import statistics
import subprocess
import sys
import time
from pathlib import Path

MODES = ["baseline", "indexed"]
PHASE_RE = re.compile(r"([A-Za-z][A-Za-z_ ]*?)\s*[:=]\s*([0-9]+(?:\.[0-9]+)?)\s*ms")


class BenchError(RuntimeError):
    pass


def split_exe(exe):
    """Turn the --exe text into an argument list that also works on Windows.

    - If the whole text names an existing file it is used as ONE argument, so paths with spaces
      ("C:/my dir/detector.exe") work without quoting, and a relative path such as
      "build/sentence_detector.exe" (forward slashes) is made absolute. Windows cannot start a
      relative path with forward slashes directly (WinError 2).
    - Otherwise the text is split like a shell command line ("python benchmark/mock_detector.py"),
      and the first word is made absolute if it is an existing file.
    Limit: an unquoted path with spaces followed by extra arguments is ambiguous; quote the path.
    """
    if os.path.isfile(exe):
        return [os.path.abspath(exe)]
    parts = shlex.split(exe, posix=(os.name != "nt"))
    if os.name == "nt":
        parts = [p[1:-1] if len(p) > 1 and p[0] == p[-1] == '"' else p for p in parts]
    if parts and os.path.isfile(parts[0]):
        parts[0] = os.path.abspath(parts[0])
    return parts


def command(exe, data_dir, mode):
    return split_exe(exe) + ["--data-dir", str(data_dir), "--mode", mode, "--timings"]


def run_once(exe, data_dir, mode, timeout, capture_stdout=False):
    cmd = command(exe, data_dir, mode)
    t0 = time.perf_counter()
    try:
        p = subprocess.run(cmd, stdout=subprocess.PIPE if capture_stdout else subprocess.DEVNULL,
                           stderr=subprocess.PIPE, timeout=timeout)
    except subprocess.TimeoutExpired:
        raise BenchError(f"timeout after {timeout}s: {' '.join(cmd)}")
    except OSError as e:
        raise BenchError(f"cannot start {cmd[0]}: {e}")
    wall = (time.perf_counter() - t0) * 1000.0
    if p.returncode != 0:
        raise BenchError(f"exit code {p.returncode} for {' '.join(cmd)}\n{p.stderr.decode(errors='replace')}")
    phases = {m.group(1).strip().lower().replace(" ", "_"): float(m.group(2))
              for m in PHASE_RE.finditer(p.stderr.decode(errors="replace"))}
    return wall, phases, (p.stdout if capture_stdout else None)


def find_datasets(root):
    found = []
    for d in sorted(Path(root).iterdir()):
        mf = d / "manifest.json"
        if mf.is_file() and (d / "main_doc.txt").is_file() and (d / "documents").is_dir():
            found.append((d, json.loads(mf.read_text(encoding="utf-8"))))
    if not found:
        raise BenchError(f"no dataset folders with manifest.json found in {root}")
    return sorted(found, key=lambda x: (x[1].get("series", ""), x[1].get("n_docs", 0)))


def quartiles(values):
    v = sorted(values)
    if len(v) < 2:
        return v[0], v[0]
    q = statistics.quantiles(v, n=4, method="inclusive")
    return q[0], q[2]


def run_benchmark(exe, data, out, runs, timeout, log=print, note=""):
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    raw = []
    for d, man in find_datasets(data):
        log(f"[{man.get('series')}] {d.name}: equivalence check")
        outputs = {}
        for m in MODES:
            _, _, so = run_once(exe, d, m, timeout, capture_stdout=True)
            outputs[m] = so
        if outputs["baseline"] != outputs["indexed"]:
            raise BenchError(f"{d.name}: baseline and indexed outputs differ; refusing to time")
        for m in MODES:
            run_once(exe, d, m, timeout)
        for i in range(runs):
            for m in (MODES if i % 2 == 0 else MODES[::-1]):
                wall, phases, _ = run_once(exe, d, m, timeout)
                raw.append({"series": man.get("series"), "folder": d.name, "n_docs": man["n_docs"],
                            "mode": m, "run": i + 1, "wall_ms": round(wall, 3), **phases})
        log(f"[{man.get('series')}] {d.name}: {runs} runs per mode done")
    write_outputs(raw, out, exe, runs, note)
    return raw


def summarize(raw):
    groups = {}
    for r in raw:
        groups.setdefault((r["series"], r["folder"], r["n_docs"]), {}).setdefault(r["mode"], []).append(r["wall_ms"])
    rows = []
    for (series, folder, n), by_mode in groups.items():
        med = {}
        for m in MODES:
            v = by_mode[m]
            q1, q3 = quartiles(v)
            med[m] = statistics.median(v)
            rows.append({"series": series, "folder": folder, "n_docs": n, "mode": m, "runs": len(v),
                         "median_ms": round(med[m], 3), "q1_ms": round(q1, 3), "q3_ms": round(q3, 3),
                         "min_ms": round(min(v), 3), "max_ms": round(max(v), 3), "speedup": ""})
        rows[-1]["speedup"] = round(med["baseline"] / med["indexed"], 3) if med["indexed"] > 0 else ""
    return rows


def write_outputs(raw, out, exe, runs, note=""):
    keys = []
    for r in raw:
        for k in r:
            if k not in keys:
                keys.append(k)
    with open(out / "raw_runs.csv", "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=keys, restval="")
        w.writeheader()
        w.writerows(raw)
    rows = summarize(raw)
    with open(out / "summary.csv", "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=["series", "folder", "n_docs", "mode", "runs", "median_ms", "q1_ms",
                                          "q3_ms", "min_ms", "max_ms", "speedup"])
        w.writeheader()
        w.writerows(rows)
    (out / "environment.json").write_text(json.dumps({
        "exe": exe, "runs_per_mode": runs, "os": platform.platform(), "cpu": platform.processor(),
        "python": sys.version.split()[0], "note": note, "date": time.strftime("%Y-%m-%d %H:%M:%S")}, indent=2))
    plot(rows, out / "plot.png")


def plot(rows, path):
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        print("matplotlib not installed; skipping plot", file=sys.stderr)
        return
    series = sorted({r["series"] for r in rows})
    fig, axes = plt.subplots(1, len(series), figsize=(5 * len(series), 4), squeeze=False)
    for ax, s in zip(axes[0], series):
        for m, color in zip(MODES, ["tab:red", "tab:blue"]):
            pts = sorted((r["n_docs"], r["median_ms"], r["q1_ms"], r["q3_ms"]) for r in rows
                         if r["series"] == s and r["mode"] == m)
            x = [p[0] for p in pts]
            ax.errorbar(x, [p[1] for p in pts],
                        yerr=[[p[1] - p[2] for p in pts], [p[3] - p[1] for p in pts]],
                        marker="o", label=m, color=color, capsize=3)
        ax.set_title(s)
        ax.set_xlabel("number of reference documents")
        ax.set_ylabel("process time, median (ms), bars = IQR")
        ax.grid(alpha=0.3)
        ax.legend()
    fig.tight_layout()
    fig.savefig(path, dpi=150)
    plt.close(fig)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", required=True)
    ap.add_argument("--data", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--runs", type=int, default=10)
    ap.add_argument("--timeout", type=float, default=300)
    ap.add_argument("--note", default="", help="free text saved in environment.json (commit, CPU, compiler, build config)")
    a = ap.parse_args()
    if a.runs < 1:
        sys.exit("error: --runs must be at least 1")
    try:
        run_benchmark(a.exe, a.data, a.out, a.runs, a.timeout, note=a.note)
    except BenchError as e:
        sys.exit(f"benchmark failed: {e}")
    print(f"results in {a.out}")


if __name__ == "__main__":
    main()
