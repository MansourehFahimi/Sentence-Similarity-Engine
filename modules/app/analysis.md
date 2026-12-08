# Input and CLI module

> Module reference for the experimental snapshot.

This module builds independently with the shared
header in `include/cmp3005_contract.hpp`. The module supplies
`run_detector(argc, argv, baseline, indexed, out, err)`.

## How the program uses this module

1. Parse optional flags. The default data folder is the current directory and
   the default search mode is indexed. Help prints usage before reading files.
2. Load the main file and top-level regular `.txt` references in filename order.
   Read failures raise errors. Empty references and an empty reference folder
   are valid. A main document with zero usable sentences is rejected.
3. Normalize a leading UTF-8 BOM and line endings, split sentences and create
   lowercase ASCII word tokens. Retain original wording and punctuation with
   whitespace folded for one-line display.
4. Call the selected search callback once for every reference, including empty
   references. Both callbacks receive the same parsed main document. Validate
   returned filenames, sentence indices, nonnegative distances and ordered,
   unique main positions before rendering.
5. Rank references by descending matched-main count and ascending filename.
   Compute each percentage against the full usable main count. Sort display
   pairs by edits, main position and reference position, and show up to five.
6. Return zero on success. Invalid options, input failures and search failures
   produce an error on stderr and a nonzero exit.

The integrated production entry point supplies both real search callbacks. The standalone tests supply fixed results and
check the app independently.

## Files and boundaries

| File | Purpose |
|---|---|
| `app.cpp` | File loading, command-line parsing, common orchestration, output and timings. |
| `parser.cpp` | Shared sentence segmentation, display normalization and tokenization. |
| `app_input.hpp` | App-internal raw-input types and parser declarations. |
| `test_app.cpp` | Synthetic loader, parser and CLI checks using test callbacks. |
| `CMakeLists.txt` | C++17 `cmp_app`, `test_app` and `app.unit` targets. |
| `fixtures/two_sentences/` | Two main sentences and a reference copying the first. |

The starter team header is unchanged. Both modes use the same parsing and
rendering path. Matching policy and candidate selection remain in the search
and verifier modules.

## Sentence rules and limits

The scanner recognizes runs of periods, exclamation marks and question marks, optionally followed by closing quotes/brackets, and then whitespace or EOF. It supports
ASCII single/double quotes, closing curly quotes, parentheses, square brackets
and braces. A final nonempty fragment is retained.

A lone period without a closer stays inside a sentence after one of the 16
listed titles or uppercase initials when more text follows without a blank
line. Title comparison is ASCII case-insensitive. Two normalized newlines
with only whitespace between them count as a blank line. Decimals remain
together because a point between digits has no following whitespace.

The accepted experimental Stage 02 uses contextual cues rather than the earlier fixed list of sentence starters after `St.`. See the actual implementation in `parser.cpp` and the historical Stage 02 report, including its unresolved cases and probe regressions.

The parser borrows a `std::string_view` of input without a BOM or carriage returns; other inputs are normalized into owned storage. `parse_sentences` first collects sentence spans and counts word runs. `append_sentence` reserves the recorded token count and creates lowercase tokens directly in their destination vector. For ordinary single-space text, display text is copied as a single span; otherwise it is built with folded whitespace and reserved span capacity. Views never escape `parse_sentences`: returned
sentences own their text and tokens. File loading is unchanged. Measurements of the earlier optimization,
commands and platform limits are in parser_validation.md.

Only ASCII letters and digits form tokens. Apostrophes, hyphens and Unicode
bytes separate tokens. Non-English words can therefore split or lose tokens.
The listed title rule can join an ambiguous sentence ending in a title or an
uppercase initial. Other abbreviations, such as `etc.`, follow the ordinary
boundary rule. Text without whitespace after punctuation may remain one
sentence. These are limits of the agreed English-text policy.

## Historical complexity notes 

Check the current contextual lookahead/lookback, span storage, allocation behavior, filename sorting and output-byte costs.

Use `B` for all input bytes, `E` for reference-directory entries inspected,
`D` for eligible references, `F` for the longest filename, `N` for main
sentences, `M_d` for sentences in reference d, and `R_d <= N` for selected
matches in that reference. Let `R = sum(R_d)`.

| Step | Time | Additional space |
|---|---|---|
| Read file bytes | Amortized `O(B)` | `O(B)` retained text plus a fixed read buffer |
| Inspect directory and collect names | `O(EF)` | `O(DF)` |
| Sort filenames | `O(DF log(D + 1))` | `O(log(D + 1))` sort stack |
| Split, fold whitespace and tokenize | Amortized `O(B)` | `O(B)` owned text/tokens; normalization copy only for BOM/CR input |
| Validate callback results | `O(R)` | Constant state per result |
| Collect search results | Excludes callback algorithm costs | `O(R + DF + D)` |
| Rank documents | `O(DF log(D + 1))` | `O(log(D + 1))` sort stack |
| Sort selected pairs for display | `O(sum(R_d log(R_d + 1)))` | `O(max(R_d))` for the per-document copy |
| Write blocks | `O(D(F + 1) + P)` | One formatted block at a time |

`P` counts the displayed sentence bytes, including repeated output of long
sentences. It can exceed `B` when one main sentence is printed against many
references. File-system calls are treated as constant-cost operations and
string comparisons can examine up to `F` filename characters.

The parser scans normalized text and sentence spans a constant number of
times. Its fixed title list has bounded comparison length. Whitespace
lookahead and abbreviation lookback scan disjoint local spans, so parsing
remains linear in input bytes. Strings grow amortized linearly.

Excluding the search algorithms, the app costs
`O(B + EF + DF log(D + 1) + R + sum(R_d log(R_d + 1)) + P)` time.
Its retained data costs `O(B + DF + D + R)` space, plus a temporary pair copy
and one output block. Since every usable sentence and token contains at
least one input byte, their record counts are bounded by `B`.
The search callbacks' own time and working memory must be added to these
bounds. Both raw and parsed text are currently retained during a run.

## Historical design evolution

The first parser copy reduction (d8db0e7) and the later input-performance change (b5184c6) are distinct pre-Phase A optimizations. The current span-based parser retains the latter architecture. Stage 02 later modified the St. heuristic rather than the allocation strategy. See the full development history and the historical input performance report.

## Timing format

With `--timings`, one line goes to stderr.

```text
parsing_ms=0.123 ms read_ms=0.020 ms split_ms=0.040 ms tokenize_ms=0.055 ms search_ms=0.456 ms rendering_ms=0.078 ms
```

Values are milliseconds with three decimal places using `steady_clock`.
Parsing covers input I/O, directory ordering, normalization and tokenization. The read component includes directory discovery and sorting; split includes normalization and span discovery/counting; tokenize includes token and display-text construction. The numbers above illustrate the format only.
Search covers all reference callbacks and result validation, so any index
construction inside the indexed callback is included. Rendering covers
document and pair sorting, formatting and writes to the supplied output
stream. External wall time also includes argument parsing, startup, cleanup
and timing output. Timings do not change stdout.

## Standalone build and validation

Run from the active repository checkout.

```sh
export PATH="/Applications/CLion.app/Contents/bin/cmake/mac/aarch64/bin:$PATH"
cmake -S modules/app -B build-app -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-app --config Release
ctest --test-dir build-app -C Release --output-on-failure --no-tests=error
```

The fixture callback returns one selected match for two main sentences.

```text
1) document1.txt   similarity 50.0%
   "The library opens at nine."
   "The library opens at nine."
```

Tests cover byte-preserving reads, multiple buffer lengths, filename ordering,
spaced paths, empty references and folders, invalid paths, missing and
unreadable files, zero usable main sentences, every listed title, initials,
decimals, final fragments, punctuation runs, quotes/brackets, BOM, CRLF and
lone CR, whitespace folding, apostrophes, hyphens, repeated tokens, default
and explicit search modes, help, invalid arguments, stderr timings, tied
document scores, pair ordering, the five-pair cap, deterministic reruns and
invalid callback indices. Release checks use explicit failure returns.
The St. Louis and St. Paul regression cases also execute the real Baseline and
Indexed CLI modes, with both two-sentence fixtures required to report `50.0%`.

POSIX permission tests explicitly skip if the process can bypass file
permissions. The shared parser produced
30 main sentences and all 20 reference results. The three additional
`document18.txt` matches were inspected against their source text.
