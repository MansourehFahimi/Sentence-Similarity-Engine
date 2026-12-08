#!/usr/bin/env python3
"""MOCK of sentence_detector for testing the benchmark harness only.

Accepts the documented flags, prints fixed output, and sleeps in proportion to the
number of documents (baseline slower than indexed). Its numbers are NOT measurements.
Environment MOCK_FAIL=baseline|indexed makes that mode exit 3; MOCK_DIFF=1 makes the
modes print different output.
"""
import os
import sys
import time
from pathlib import Path


def main():
    args = sys.argv[1:]
    data, mode, timings = ".", "indexed", False
    i = 0
    while i < len(args):
        a = args[i]
        if a == "--data-dir":
            i += 1
            data = args[i]
        elif a == "--mode":
            i += 1
            mode = args[i]
        elif a == "--timings":
            timings = True
        else:
            print(f"unknown flag {a}", file=sys.stderr)
            return 2
        i += 1
    if mode not in ("baseline", "indexed"):
        print("bad mode", file=sys.stderr)
        return 2
    docs = list(Path(data, "documents").glob("*.txt"))
    if not Path(data, "main_doc.txt").is_file():
        print("missing main_doc.txt", file=sys.stderr)
        return 2
    if os.environ.get("MOCK_FAIL") == mode:
        print("mock failure", file=sys.stderr)
        return 3
    per_doc = 0.004 if mode == "baseline" else 0.001
    t0 = time.perf_counter()
    time.sleep(per_doc * len(docs))
    search = (time.perf_counter() - t0) * 1000
    tag = mode if os.environ.get("MOCK_DIFF") else "same"
    print(f"1) document1.txt   similarity 10.0% ({tag})")
    if timings:
        print(f"parse: 1.0 ms\nsearch: {search:.3f} ms\nrender: 0.5 ms", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
