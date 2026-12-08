# Sentence Similarity Engine

A research-oriented C++17 engine for sentence-level text reuse detection. The program identifies exact and lightly edited sentence matches between a main document and a collection of reference documents. It provides two search modes — exhaustive brute force and indexed search — using the same matching rule.

[![MIT License](https://img.shields.io/badge/license-MIT-blue)](LICENSE)

[Technical report](docs/TECHNICAL_REPORT.md) · [Benchmark reproduction](benchmark/README.md) · [Contributors](CONTRIBUTORS.md)

## How it works

1. Read `main_doc.txt` and the regular `.txt` files inside `documents/`.
2. Split documents into sentences and normalize words for comparison, retaining the original text for display.
3. Compare sentence pairs exhaustively or use an inverted index to filter candidates before verification.
4. Rank reference documents by the percentage of main sentences matched and display up to five matching pairs per document.

| Component | Responsibility |
|---|---|
| [Input and CLI](modules/app/) | File loading, context-aware sentence splitting, tokenization and output |
| [Brute force](modules/baseline/) | Exhaustive comparison of main and reference sentences |
| [Indexed search](modules/indexed/) | Inverted index, FNV-1a hashing, candidate filtering and repeated-word aggregation |
| [Matcher](modules/matcher/) | Word-level Optimal String Alignment (OSA), common-affix removal and banded dynamic programming |

## Input structure

```text
data/
├── main_doc.txt
└── documents/
    ├── document1.txt
    ├── document2.txt
    └── ...
```

The program reads these files without interactive input.

## Build and test

A C++17 compiler, CMake 3.21 or newer and the standard library are required.

From the repository root, run the following commands.

```sh
cmake -S . -B build -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure --no-tests=error
cmake --install build --config Release --prefix dist
```

With Visual Studio 2022 on Windows, configure from Developer PowerShell.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DBUILD_TESTING=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure --no-tests=error
cmake --install build --config Release --prefix dist
```

The current algorithm source passed 12/12 CTest cases on Windows, macOS and Linux in recorded CI runs. The Linux validation with the official sample enabled passed 13/13. See the validation evidence for scope and limitations.

## Run

```sh
./dist/bin/sentence_detector --data-dir "/path/to/data folder" --mode baseline
./dist/bin/sentence_detector --data-dir "/path/to/data folder" --mode indexed --timings
./dist/bin/sentence_detector --help
```

On Windows, use `dist/bin/sentence_detector.exe`. With no flags, the program
reads from its current working directory and uses indexed search.

The committed fixture can be used immediately.

```sh
./dist/bin/sentence_detector --data-dir modules/app/fixtures/two_sentences
```

```text
1) document1.txt   similarity 50.0%
   "The library opens at nine."
   "The library opens at nine."
```

Missing or unreadable input and a main file with zero usable sentences
produce an error on stderr and a nonzero exit. An empty reference file
scores zero. An empty reference directory produces no result blocks.

## Matching and output

ASCII letter/digit runs become lowercase tokens. Sentence parsing follows
the team's punctuation, title and initial rules. Original words and
punctuation are preserved for display with folded whitespace.

Both algorithms use the same production word-level Optimal String Alignment
verifier. The edit budget is 0 for a shorter sentence of 1–4 words, 1 for
5–9 words and 2 for 10 or more words. Each reference contributes at most one
selected match per main position. Lower distance wins, then the earlier
reference position.

Coverage is `100 × matched main positions / usable main sentences`.
References rank by descending match count and ascending filename. The five
display pairs rank by edits, main position and reference position.

`--timings` sends parsing, read, split, tokenize, search and rendering milliseconds to stderr.
Search includes index construction and verification. The unit suffixes are
compatible with the benchmark harness.

## Integration checks and course sample

The portfolio snapshot passed 12 CTest and 16 Python harness tests on Linux.

Default CTest covers module unit tests, full baseline/indexed match-tuple
equivalence, held-out exact and edited examples, repeated main/reference
sentences, budget boundaries, six exhaustive visits, a five-pair display
cap, zero scores, both real executable modes, default input and help.
The held-out synthetic labels have zero false positives and zero false
negatives for the tested fixture.

Keep newly extracted course data and generated datasets outside version control.
When the official sample is available, enable its additional integration
test with the directory containing `main_doc.txt`, `documents/` and
`expected_output.txt`.

```sh
cmake -S . -B build -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release -DCMP3005_SAMPLE_DIR="/path/to/official sample"
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure --no-tests=error
```

This registers `detector.sample`. It checks 30 main sentences, 20 reference
files, the expected per-document counts, all 17 printed oracle pairs,
full cross-mode match tuples and console equivalence. It prints all
`document18.txt` match positions for manual inspection of the three
undisplayed oracle examples. The official sample passed in the recorded validation of the current algorithm source. The five
positive counts were 8, 5, 4, 2 and 1, with 15 zero-score documents. All 13
exact and 7 edited matches agreed across both modes. The three additional
`document18.txt` matches were inspected as exact copies at main/reference
positions 24/46, 27/37 and 29/79 (one-based).

## Benchmarks and documentation

- [Technical report](docs/TECHNICAL_REPORT.md)
- [Benchmark guide](benchmark/README.md)
- Module notes: [Input and CLI](modules/app/analysis.md), [Brute force](modules/baseline/analysis.md), [Indexed search](modules/indexed/analysis.md), [Matcher](modules/matcher/analysis.md).
