#!/usr/bin/env python3
"""Audit labels.csv against the generated documents (generator-side check, not the detector).

For every label the script re-reads the document, finds the closest sentence to the labelled
main sentence and recomputes the real word-level OSA distance under the team's budget rule:
  exact   -> distance 0
  edit1   -> distance 1
  edit2   -> distance 2
  hardneg -> the closest sentence must NOT be a match
Usage: python benchmark/check_labels.py data/bench [more folders...]
Exit code 1 if any label disagrees with its document.
"""
import csv
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from make_datasets import is_match, osa, split_sentences, tokens  # noqa: E402

EXPECTED = {"exact": 0, "edit1": 1, "edit2": 2}


def closest(main_sentence, doc_sentences):
    mt = tokens(main_sentence)
    best = None
    for s in doc_sentences:
        st = tokens(s)
        if abs(len(st) - len(mt)) > 6:
            continue
        d = osa(mt, st)
        if best is None or d < best[0]:
            best = (d, s)
    return best


def audit(dataset):
    dataset = Path(dataset)
    main = split_sentences((dataset / "main_doc.txt").read_text(encoding="utf-8"))
    problems, total = [], 0
    with open(dataset / "labels.csv", newline="") as f:
        labels = list(csv.DictReader(f))
    real_for = {(r["document"], r["main_sentence_1based"]) for r in labels if r["kind"] != "hardneg"}
    cache = {}
    for r in labels:
        total += 1
        doc, idx, kind = r["document"], int(r["main_sentence_1based"]), r["kind"]
        sents = cache.setdefault(doc, split_sentences((dataset / "documents" / doc).read_text(encoding="utf-8")))
        found = closest(main[idx - 1], sents)
        where = f"{dataset.name}/{doc} main sentence {idx}"
        if kind == "hardneg":
            if (doc, r["main_sentence_1based"]) in real_for:
                continue
            if found and is_match(main[idx - 1], found[1]):
                problems.append(f"{where}: labelled hardneg but it matches (distance {found[0]})")
        elif found is None or not is_match(main[idx - 1], found[1]):
            problems.append(f"{where}: labelled {kind} but no sentence matches under the budget rule"
                            + (f" (closest distance {found[0]})" if found else ""))
        elif found[0] != EXPECTED[kind]:
            problems.append(f"{where}: labelled {kind} but real distance is {found[0]}")
        if "distance" in r and r["distance"] != "" and kind != "hardneg" and found and found[0] != int(r["distance"]):
            problems.append(f"{where}: distance column says {r['distance']} but real distance is {found[0]}")
    return total, problems


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    folders = []
    for a in sys.argv[1:]:
        p = Path(a)
        folders += [p] if (p / "labels.csv").is_file() else sorted(d for d in p.iterdir() if (d / "labels.csv").is_file())
    if not folders:
        sys.exit("no dataset folders with labels.csv found")
    bad_total = labels_total = 0
    for d in folders:
        n, problems = audit(d)
        labels_total += n
        bad_total += len(problems)
        for line in problems:
            print("PROBLEM", line)
        print(f"{d.name}: {n} labels, {len(problems)} problems")
    print(f"TOTAL: {labels_total} labels, {bad_total} problems")
    sys.exit(1 if bad_total else 0)


if __name__ == "__main__":
    main()
