#!/usr/bin/env python3
"""Build benchmark datasets (Python 3 only; the detector itself needs no Python).

Each dataset is an isolated folder:  <out>/<series>_<n>/main_doc.txt, documents/, manifest.json
Series:
  sample      nested subsets (1,5,10,15,20 references) of the course sample set
  synthetic   seeded corpora (default 25,50,100,200 references): sentences from the sample
              pool, planted exact/edited copies of main sentences, hard negatives
  repetitive  template sentences that share most words, so index pruning is weak
Expected labels go to labels.csv next to the manifest, never inside documents/.
"""
import argparse
import csv
import json
import random
import re
import shutil
import sys
from pathlib import Path


ABBREVIATION_END = re.compile(
    r"(?:^|[\s(\[\"'])(?:Mr|Mrs|Ms|Dr|Prof|Gov|Gen|Capt|Col|Rev|Hon|Sen|Rep|St|Jr|Sr)\.$"
    r"|(?:^|[\s(\[\"'])(?:[A-Z]\.)+$")


def split_sentences(text):
    """Split after . ! ? plus whitespace, but not after titles ("St.", "Mr.") or initials ("J. K.").

    A plain regex split cut real sentences such as "...at St. Petersburg, and..." into the
    fragments "...at St." and "Petersburg, and...". The fragments then ended up in the generated
    documents as if they were sentences. Merging them back matches the team's parser rule
    (plan 3.2) and keeps every pool sentence a whole sentence.
    """
    pieces = [s.strip() for s in re.split(r"(?<=[.!?])\s+", text.replace("\r", "")) if s.strip()]
    merged = []
    for piece in pieces:
        if merged and ABBREVIATION_END.search(merged[-1]):
            merged[-1] += " " + piece
        else:
            merged.append(piece)
    return merged


def natural_key(p):
    return int(re.sub(r"\D", "", p.stem) or 0)


def write_dataset(root, name, main_text, docs, manifest, labels=None):
    d = Path(root) / name
    if d.exists():
        shutil.rmtree(d)
    (d / "documents").mkdir(parents=True)
    (d / "main_doc.txt").write_text(main_text, encoding="utf-8")
    for fname, text in docs:
        (d / "documents" / fname).write_text(text, encoding="utf-8")
    manifest = dict(manifest, folder=name, n_docs=len(docs),
                    main_bytes=len(main_text.encode()),
                    doc_bytes=sum(len(t.encode()) for _, t in docs))
    (d / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    if labels is not None:
        with open(d / "labels.csv", "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["document", "main_sentence_1based", "kind", "distance"])
            w.writerows(labels)
    return d


def build_sample_subsets(sample, out, sizes):
    main = (sample / "main_doc.txt").read_text(encoding="utf-8")
    files = sorted((sample / "documents").glob("document*.txt"), key=natural_key)
    for n in sizes:
        chosen = files[:n]
        docs = [(p.name, p.read_text(encoding="utf-8")) for p in chosen]
        write_dataset(out, f"sample_{n}", main, docs,
                      {"series": "sample", "files": [p.name for p in chosen],
                       "main_sentences": len(split_sentences(main))})


END_RE = re.compile(r"[.!?]+[\"')\]}”’]*$")


def split_end(words):
    """Separate the sentence-ending punctuation from the last word, so edits cannot destroy it."""
    w = list(words)
    m = END_RE.search(w[-1])
    end = ""
    if m:
        end = w[-1][m.start():]
        w[-1] = w[-1][:m.start()]
        if not w[-1]:
            w.pop()
    return w, end


def edit_words(rng, words, edits, vocab):
    """Apply word-level edits but always keep the terminal punctuation at the end.

    Without this, replacing or deleting the last word (or swapping the last two) removes or
    moves the full stop, so the edited sentence merges with its neighbour and can never match.
    """
    w, end = split_end(words)
    for _ in range(edits):
        p = rng.randrange(len(w))
        kind = rng.choice(["del", "ins", "rep", "swap"])
        if kind == "del" and len(w) > 6:
            del w[p]
        elif kind == "ins":
            w.insert(p, rng.choice(vocab))
        elif kind == "swap" and p + 1 < len(w) and w[p] != w[p + 1]:
            w[p], w[p + 1] = w[p + 1], w[p]
        else:
            w[p] = rng.choice(vocab)
    w[-1] += end
    return " ".join(w)


def tokens(text):
    return re.findall(r"[a-z0-9]+", text.lower())


def edit_budget(m, n):
    shorter = min(m, n)
    return 0 if shorter < 5 else (1 if shorter < 10 else 2)


def osa(a, b):
    """Full-matrix optimal string alignment distance over token lists (generator-side check only)."""
    dp = [[0] * (len(b) + 1) for _ in range(len(a) + 1)]
    for i in range(len(a) + 1):
        dp[i][0] = i
    for j in range(len(b) + 1):
        dp[0][j] = j
    for i in range(1, len(a) + 1):
        for j in range(1, len(b) + 1):
            dp[i][j] = min(dp[i - 1][j] + 1, dp[i][j - 1] + 1, dp[i - 1][j - 1] + (a[i - 1] != b[j - 1]))
            if i > 1 and j > 1 and a[i - 1] == b[j - 2] and a[i - 2] == b[j - 1]:
                dp[i][j] = min(dp[i][j], dp[i - 2][j - 2] + 1)
    return dp[-1][-1]


def is_match(a_text, b_text):
    a, b = tokens(a_text), tokens(b_text)
    k = edit_budget(len(a), len(b))
    return abs(len(a) - len(b)) <= k and osa(a, b) <= k


def real_distance(original, candidate):
    """Word-level OSA distance if the pair is a match under the budget rule, else None."""
    a, b = tokens(original), tokens(candidate)
    k = edit_budget(len(a), len(b))
    if abs(len(a) - len(b)) > k:
        return None
    d = osa(a, b)
    return d if d <= k else None


def make_planted(rng, text, intended, vocab):
    """Copy of `text` whose real distance is exactly `intended` (1 or 2), re-drawn until it is.

    Returns (sentence, kind, distance). If no draw works (very short or odd sentence) it falls
    back to an exact copy, labelled 'exact', so the label always describes the real content.
    """
    words = text.split()
    for _ in range(40):
        candidate = edit_words(rng, words, intended, vocab)
        if real_distance(text, candidate) == intended:
            return candidate, f"edit{intended}", intended
    return text, "exact", 0


def make_hard_negative(rng, words, vocab):
    """Look-alike of a sentence that is guaranteed NOT to match under the team's rule."""
    original = " ".join(words)
    for _ in range(20):
        candidate = edit_words(rng, words, 5, vocab)
        if not is_match(original, candidate):
            return candidate
    w, end = split_end(words)
    for n, p in enumerate(rng.sample(range(len(w)), 6)):
        w[p] = f"zzq{n}"  # unique tokens: no swap or shift can align them, so 6 real edits
    w[-1] += end
    return " ".join(w)


def build_synthetic(sample, out, sizes, seed, sents_per_doc):
    rng = random.Random(seed)
    main_sents = split_sentences((sample / "main_doc.txt").read_text(encoding="utf-8"))
    files = sorted((sample / "documents").glob("document*.txt"), key=natural_key)
    planted_docs = {"document3.txt", "document4.txt", "document14.txt", "document18.txt", "document20.txt"}
    pool = []
    for p in files:
        if p.name not in planted_docs:
            pool += split_sentences(p.read_text(encoding="utf-8"))
    vocab = sorted({w.lower() for s in pool for w in re.findall(r"[A-Za-z]{4,}", s)})
    long_idx = [i for i, s in enumerate(main_sents) if len(s.split()) >= 12]
    for n in sizes:
        rng = random.Random(f"{seed}-{n}")
        docs, labels = [], []
        for k in range(1, n + 1):
            sents = rng.sample(pool, sents_per_doc)
            n_plant = rng.choice([0, 0, 1, 2, 3])
            want_hardneg = rng.random() < 0.5
            slots = rng.sample(range(len(sents)), n_plant + (1 if want_hardneg else 0))
            used = rng.sample(range(len(main_sents)), n_plant)  # each main sentence at most once per document
            for mi in used:
                slot = slots.pop()
                words = main_sents[mi].split()
                kind = rng.choice(["exact", "edit1", "edit2"])
                if kind == "exact" or len(words) < 6:
                    text, kind, dist = main_sents[mi], "exact", 0
                else:
                    text, kind, dist = make_planted(rng, main_sents[mi], 2 if kind == "edit2" else 1, vocab)
                sents[slot] = text
                labels.append((f"document{k}.txt", mi + 1, kind, dist))
            if want_hardneg:
                mi = rng.choice([i for i in long_idx if i not in used])
                words = main_sents[mi].split()
                neg = make_hard_negative(rng, words, vocab)
                sents[slots.pop()] = neg
                labels.append((f"document{k}.txt", mi + 1, "hardneg", osa(tokens(main_sents[mi]), tokens(neg))))
            # Each synthetic sentence has a known boundary. A blank line
            # preserves it even after an abbreviation such as "St.".
            docs.append((f"document{k}.txt", "\n\n".join(sents)))
        write_dataset(out, f"synthetic_{n}", "\n\n".join(main_sents),
                      docs, {"series": "synthetic", "seed": seed, "sentences_per_doc": sents_per_doc,
                             "main_sentences": len(main_sents)}, labels)


REP_A = ["budget", "report", "policy", "review", "treaty", "census"]
REP_B = ["navy", "army", "post office", "treasury", "senate", "railroad"]
REP_C = ["spring", "summer", "autumn", "winter", "january", "march"]


def rep_sentence(rng):
    return (f"The committee shall review the {rng.choice(REP_A)} of the {rng.choice(REP_B)} and "
            f"report to the council on the matter before {rng.choice(REP_C)} each year.")


def build_repetitive(out, sizes, seed, sents_per_doc, main_n=30):
    rng = random.Random(seed)
    main = [rep_sentence(rng) for _ in range(main_n)]
    for n in sizes:
        rng = random.Random(f"{seed}-rep-{n}")
        docs = [(f"document{k}.txt", " ".join(rep_sentence(rng) for _ in range(sents_per_doc)))
                for k in range(1, n + 1)]
        write_dataset(out, f"repetitive_{n}", " ".join(main), docs,
                      {"series": "repetitive", "seed": seed, "sentences_per_doc": sents_per_doc,
                       "main_sentences": main_n})


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--sample", required=True, help="extracted 1_STUDENTS_sample_set folder")
    ap.add_argument("--out", default="data/bench", help="output folder (git-ignored under data/)")
    ap.add_argument("--seed", type=int, default=2026)
    ap.add_argument("--sample-sizes", type=int, nargs="+", default=[1, 5, 10, 15, 20])
    ap.add_argument("--synthetic-sizes", type=int, nargs="+", default=[25, 50, 100, 200])
    ap.add_argument("--repetitive-sizes", type=int, nargs="+", default=[10, 25, 50])
    ap.add_argument("--sents-per-doc", type=int, default=170)
    a = ap.parse_args()
    sample, out = Path(a.sample), Path(a.out)
    if not (sample / "main_doc.txt").is_file() or not (sample / "documents").is_dir():
        sys.exit(f"error: {sample} is not a sample set folder (needs main_doc.txt and documents/)")
    out.mkdir(parents=True, exist_ok=True)
    build_sample_subsets(sample, out, a.sample_sizes)
    build_synthetic(sample, out, a.synthetic_sizes, a.seed, a.sents_per_doc)
    build_repetitive(out, a.repetitive_sizes, a.seed, a.sents_per_doc)
    print(f"datasets written to {out} (seed {a.seed})")


if __name__ == "__main__":
    main()
