# Check Brute Force on the instructor sample

This standalone program calls `search_brute_force` from `baseline.cpp`. The test driver supplies its own sentence reader and word-level Optimal String Alignment verifier so you can check the baseline before the app and matcher modules are integrated.

Extract the course ZIP locally. The folder you pass to the program must contain `main_doc.txt` and the `documents/` directory. Keep the archive and extracted data outside the repository or under the repo's ignored `data/` directory.

From the repository root on macOS, build the checker and then run it. Replace the quoted sample path with the location of your extracted folder. You can drag the folder from Finder into Terminal to insert its path.

```bash
mkdir -p build-baseline
clang++ -std=c++17 -O2 -Iinclude modules/baseline/baseline.cpp modules/baseline/cmp3005_sample_check.cpp -o build-baseline/cmp3005_sample_check
./build-baseline/cmp3005_sample_check "/path/to/1_STUDENTS_sample_set"
```

The first three lines show sentence, file and comparison counts. Each reference file gets a summary with its match count and similarity percentage. Each `MATCH` row then shows the reference filename, one-based sentence positions, edit count and both sentences.

## Verified sample result

- 30 main sentences and 20 reference files
- 60,360 comparisons
- 20 matches, including 13 exact and 7 with edits

| Reference file | Matches | Similarity |
|---|---:|---:|
| `document18.txt` | 8 | 26.7% |
| `document14.txt` | 5 | 16.7% |
| `document20.txt` | 4 | 13.3% |
| `document3.txt` | 2 | 6.7% |
| `document4.txt` | 1 | 3.3% |
| Other 15 reference files | 0 each | 0.0% |

The run matched the expected per-file counts and all 17 sentence pairs shown in the instructor's `expected_output.txt`. The instructor's file specifies three additional matches for `document18.txt` in its total.
