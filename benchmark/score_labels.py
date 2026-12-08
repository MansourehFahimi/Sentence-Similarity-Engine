#!/usr/bin/env python3
"""Score the real detector against labels.csv (document level).

The console shows only 5 sentence pairs per document, but the printed similarity percentage
is  100 * matches / main_sentences,  so the number of matches found per document can be
recovered exactly. The script compares it with the number of planted copies the labels
promise (exact, edit1 and edit2; hard negatives must NOT match):

  found    = sum over documents of min(reported matches, planted)
  missed   = planted - found
  extra    = matches reported beyond what was planted (false positives, or an accidental match)
  hardneg  = documents whose only extra matches could come from a hard negative

Usage:
  python benchmark/score_labels.py --exe dist/bin/sentence_detector --data data/bench [--mode indexed]
Run it on the synthetic_* folders (the ones with labels.csv). Exit code 1 if anything is missed
or extra, so it can be used as a check. It uses the same program arguments as bench.py.
"""
import argparse
import csv
import json
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from bench import command  # noqa: E402

BLOCK_RE = re.compile(r"^\s*\d+\)\s+(\S+)\s+similarity\s+([0-9]+(?:\.[0-9]+)?)%", re.M)


def reported_matches(stdout_text, main_sentences):
    found = {}
    for m in BLOCK_RE.finditer(stdout_text):
        found[m.group(1)] = round(float(m.group(2)) * main_sentences / 100.0)
    return found


def planted_per_document(labels_path):
    planted, hard = {}, {}
    with open(labels_path, newline="") as f:
        for r in csv.DictReader(f):
            target = hard if r["kind"] == "hardneg" else planted
            target[r["document"]] = target.get(r["document"], 0) + 1
    return planted, hard


def score_dataset(exe, folder, mode, timeout=300):
    folder = Path(folder)
    manifest = json.loads((folder / "manifest.json").read_text(encoding="utf-8"))
    p = subprocess.run(command(exe, folder, mode)[:-1], capture_output=True, timeout=timeout)  # no --timings
    if p.returncode != 0:
        raise RuntimeError(f"{folder.name}: detector exit {p.returncode}: {p.stderr.decode(errors='replace')}")
    found = reported_matches(p.stdout.decode("utf-8", errors="replace"), manifest["main_sentences"])
    planted, hard = planted_per_document(folder / "labels.csv")
    docs = sorted({*found, *planted})
    total_planted = sum(planted.values())
    total_found = missed = extra = extra_in_hard_docs = 0
    problems = []
    for d in docs:
        want, got = planted.get(d, 0), found.get(d, 0)
        total_found += min(want, got)
        if got < want:
            missed += want - got
            problems.append(f"{folder.name}/{d}: planted {want}, program found {got}")
        elif got > want:
            extra += got - want
            if d in hard:
                extra_in_hard_docs += got - want
            problems.append(f"{folder.name}/{d}: planted {want}, program found {got} (extra)")
    return {"dataset": folder.name, "mode": mode, "planted": total_planted, "found": total_found,
            "missed": missed, "extra": extra, "extra_in_docs_with_hardneg": extra_in_hard_docs,
            "documents": len(docs)}, problems


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", required=True)
    ap.add_argument("--data", required=True, help="folder with synthetic_* datasets, or one dataset folder")
    ap.add_argument("--mode", choices=["baseline", "indexed"], default="indexed")
    ap.add_argument("--timeout", type=float, default=300)
    a = ap.parse_args()
    root = Path(a.data)
    folders = [root] if (root / "labels.csv").is_file() else sorted(
        d for d in root.iterdir() if (d / "labels.csv").is_file())
    if not folders:
        sys.exit("no dataset folders with labels.csv found")
    bad = False
    print(f"{'dataset':16}{'mode':9}{'planted':>8}{'found':>7}{'missed':>7}{'extra':>6}{'recall':>8}")
    for f in folders:
        s, problems = score_dataset(a.exe, f, a.mode, a.timeout)
        recall = 100.0 * s["found"] / s["planted"] if s["planted"] else 100.0
        print(f"{s['dataset']:16}{s['mode']:9}{s['planted']:>8}{s['found']:>7}{s['missed']:>7}{s['extra']:>6}{recall:>7.1f}%")
        for line in problems[:10]:
            print("   ", line)
        bad = bad or s["missed"] or s["extra"]
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
