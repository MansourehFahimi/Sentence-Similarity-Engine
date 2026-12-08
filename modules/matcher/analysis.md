# Sentence Matcher Algorithm and Complexity

> Current operation order updated for experimental Stage 05. The worked full/banded matrix examples describe the underlying algorithm; the common-affix fast path can avoid those cells in production.

`matcher.cpp` implements `match_distance`. The full-matrix reference and tests are in `test_matcher.cpp`.

## 1. What the matcher does

`match_distance(main, reference)` gets two sentences that are already split into lowercase words and answers one of two things:

- **a number:** how many word edits turn one sentence into the other, when they are close enough;
- **"no match"** (`std::nullopt`) when they are too different.

Each of these costs **1** edit:

| Edit | Example |
|---|---|
| Replace a word | `we read old books daily` → `we read new books daily` |
| Insert a word | `we read books every day` → `we read old books every day` |
| Delete a word | `we read old books every day` → `we read books every day` |
| Swap two neighbouring words | `we read old books daily` → `we old read books daily` |

Identical sentences cost **0**. This way of counting is **OSA (Optimal String Alignment)** distance, applied to whole words, not letters. OSA is the restricted form of Damerau–Levenshtein, so overlapping edit sequences can cost more than they would under unrestricted Damerau–Levenshtein.

### How many edits are allowed

The limit `k` depends on the **shorter** sentence (`edit_budget` in the shared contract):

| Words in the shorter sentence | Edits allowed, `k` |
|---|---|
| 1–4 | 0 (must be exactly the same) |
| 5–9 | 1 |
| 10 or more | 2 |

A pair is accepted only if both sentences have words, their lengths differ by at most `k`, and the OSA distance is at most `k`.

## 2. The full-matrix reference (test-only)

`osa_reference` in `test_matcher.cpp` is the slow, easy-to-check answer key. It is never used in production.

Each cell `dp[i][j]` answers: **how many edits turn the first `i` words of A into the first `j` words of B?** Cells are filled from the top-left, and the bottom-right cell is the answer.

- **Edges:** row 0 and column 0 compare against an empty sentence. Turning nothing into 3 words takes 3 insertions, so the edges count 0, 1, 2, 3, …
- **Every other cell** takes the smallest of:
  - the cell **above** + 1 (delete a word from A)
  - the cell to the **left** + 1 (insert a word into A)
  - the cell **diagonally up-left** + 0 if the two words are equal, or + 1 if they differ (keep or replace)
- **Swap rule (what makes it OSA):** if the last two words are crossed, like `read old` vs `old read`, the cell **two steps** diagonally up-left + 1 is also allowed, so a swap costs 1 edit instead of 2.

Worked example: A = `we read old books daily` (rows), B = `we read new books daily` (columns).

|  | "" | we | read | new | books | daily |
|---|---|---|---|---|---|---|
| **""** | 0 | 1 | 2 | 3 | 4 | 5 |
| **we** | 1 | **0** | 1 | 2 | 3 | 4 |
| **read** | 2 | 1 | **0** | 1 | 2 | 3 |
| **old** | 3 | 2 | 1 | **1** | 2 | 3 |
| **books** | 4 | 3 | 2 | 2 | **1** | 2 |
| **daily** | 5 | 4 | 3 | 3 | 2 | **1** |

Along the bold diagonal: `we`=`we` (0), `read`=`read` (0), `old`≠`new` (replacement, **1**), then `books`=`books` and `daily`=`daily` keep it at 1. The distance is **1**.

## 3. The production version (banded)

Look at a cell far from the diagonal, for example row `we` / column `daily`. Getting there means turning 1 word into 5, which already needs 4 insertions. With a budget of 1, that cell can never be part of a match.

**Rule:** a cell whose row and column numbers differ by more than `k` is already over budget. It is never calculated and is treated as "too far" (`k+1`). A path with at most `k` edits cannot have a prefix length difference greater than `k`.

The same example with `k = 1` (`·` = never computed):

|  | "" | we | read | new | books | daily |
|---|---|---|---|---|---|---|
| **""** | 0 | 1 | · | · | · | · |
| **we** | 1 | 0 | 1 | · | · | · |
| **read** | · | 1 | 0 | 1 | · | · |
| **old** | · | · | 1 | 1 | 2 | · |
| **books** | · | · | · | 2 | 1 | 2 |
| **daily** | · | · | · | · | 2 | **1** |

That is 16 cells instead of 36, with the same answer of 1.

`match_distance` works in this order:

1. **Empty sentence?** Answer "no match" (defensive; the parser never sends these).
2. **Look up the budget** `k` with `edit_budget`.
3. **Lengths too different?** If the gap is bigger than `k`, answer "no match" with no table at all.
4. **Common prefix:** scan equal leading tokens. If one sequence is exhausted, return the length gap after the original length check.
5. **Budget and common suffix:** reject a remaining mismatch when the budget is zero; otherwise trim equal trailing tokens from the remaining ranges. The original edit budget is retained (Stage 05).
6. **Fill only the band on the remaining tokens.** Keep three rows: the current one and the two before it, because the swap rule looks two rows back. A helper `cell()` returns "too far" for any column outside that row's band. The three buffers are reused, so cells outside the band can hold stale numbers from older rows; `cell()` makes sure those are never read. Stored values are capped at `k+1`, since anything over budget is equally "too far".

## 4. Historical time and space notes 

These existing bounds describe the banded verifier; independently account for common-affix scans, original versus residual lengths, row allocation and word comparison cost in the selected implementation.

Notation: `m`, `n` = word counts of the two sentences, `L` = maximum words per sentence, `W` = maximum word length in bytes, `k ≤ 2` = edit budget.

| Operation | Full-matrix reference | Banded implementation |
|---|---|---|
| **Cells visited** | `(m+1)(n+1)`, so `O(L²)` | at most `2k+1` per row over `m+1` rows: at most `(2k+1)(m+1)`, so `O((k+1)L)` (at most 5 cells per row when `k = 2`) |
| **Word comparisons per cell** | 1 equality, plus up to 2 more for the swap check | the same: 1, plus up to 2 for the swap check |
| **Cost of one word comparison** | `std::string ==` checks the lengths first, then compares up to `W` bytes, so `O(W)` | same, `O(W)` |
| **Total time** | `O(L²·W)` | `O((k+1)·L·W)` when the table is reached |
| **Length check** | not done (the reference computes everything) | `O(1)`: two sizes and a subtraction, before any table work |
| **Equality check** | not done | The current prefix scan runs for equal or unequal original lengths, stopping at the first differing token or when the shorter sequence is exhausted. The historical equality-only description no longer applies. |
| **Zero-budget check** | not done | `O(1)` |
| **Row-buffer allocation** | one vector per row, `(m+1)` vectors of `(n+1)` ints: `O(L²)` memory | three `std::vector<int>` of `n+1` ints each, created on **every** call that reaches step 6: `3(n+1)` ints, 3 heap allocations, and `O(n)` time to fill them with `k+1` |

**Notes on the production cost:**

- **Band width vs Big-O.** The strip is actually `2k+1` cells wide, not `k+1`; in Big-O those are the same thing, because constants get dropped (`2k+1 ≤ 2(k+1)`).
- **Rejected pairs are cheap.** A length gap over `k` costs `O(1)`. A pair of short sentences (`k = 0`) costs at most the `O(L·W)` equality check and never builds a table.
- **Exact copies never build a table** either. The prefix scan reaches the end of both sequences.
- **The buffers are filled in full, not just inside the band.** This costs `O(n)` per call, which is still within `O(L)` and below `O((k+1)·L·W)`.

## 5. Standalone tests

### 5.1 Build and test

```sh
cmake -S modules/matcher -B build-matcher -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-matcher --config Release
ctest --test-dir build-matcher -C Release --output-on-failure
```

Environment: macOS, Apple clang 17.0.0, CMake 4.5.0. Run on 15 November 2026.

### 5.2 Results

CTest passed `matcher.unit`. The suite covers exact matches, all four edit operations, the 4/5 and 9/10 word thresholds, length differences, empty inputs, and repeated words. The matcher also accepted all 17 sentence pairs printed in the instructor's sample output at their expected edit distances.

### 5.3 Banded vs full reference (generated pairs)

30,000 pairs of random word lists over the words `a b c`, lengths 1–12, with a fixed seed so every run tests the same cases. Four in five are a copy with 0–3 random edits (insert, delete, replace, swap); one in five is an unrelated list. Each pair is checked in **both** argument orders against the accepted distance from the full-matrix reference.

| Budget | Pairs |
|---|---:|
| 0 (1–4 words) | 11,923 |
| 1 (5–9 words) | 12,281 |
| 2 (10+ words) | 5,796 |
| **Accepted** | 15,005 |
| **Mismatches** | **0** |

The tiny alphabet is deliberate: repeated words and accidental swaps happen often, which is where band-edge or stale-buffer mistakes would show.

### 5.4 Memory-safety check

The same tests were also built outside the project with AddressSanitizer, UndefinedBehaviorSanitizer and strict warnings (`-Wall -Wextra -fsanitize=address,undefined`). There were no warnings and no sanitizer reports, and all checks passed with exit code 0. This is extra evidence for the reused-buffer indexing, not part of the CMake build.

## 6. Instructor's sample pairs

All 17 printed pairs are tested. The main and reference text is copied exactly from the file. The test tokenizer lowercases runs of ASCII letters and digits. Every pair has 16 or more words, so every pair has budget `k = 2`.

| # | Document | File line | Words (main / ref) | Type | Sample annotation | Expected | Got |
|---:|---|---:|---|---|---|---:|---:|
| 1 | document18 | 5 | 40 / 40 | exact | — | 0 | 0 |
| 2 | document18 | 7 | 17 / 16 | edited | replaced "should" with "must"; inserted "also" | 2 | 2 |
| 3 | document18 | 9 | 23 / 23 | edited | replaced "should" with "must"; swapped "careful" and "attention" | 2 | 2 |
| 4 | document18 | 11 | 21 / 22 | edited | replaced "necessary" with "essential"; deleted "very" | 2 | 2 |
| 5 | document18 | 13 | 23 / 23 | exact | — | 0 | 0 |
| 6 | document14 | 17 | 27 / 28 | edited | deleted "by" | 1 | 1 |
| 7 | document14 | 19 | 35 / 35 | exact | — | 0 | 0 |
| 8 | document14 | 21 | 40 / 40 | exact | — | 0 | 0 |
| 9 | document14 | 23 | 32 / 33 | edited | deleted "the" | 1 | 1 |
| 10 | document14 | 25 | 23 / 23 | exact | — | 0 | 0 |
| 11 | document20 | 28 | 39 / 39 | exact | — | 0 | 0 |
| 12 | document20 | 30 | 37 / 37 | exact | — | 0 | 0 |
| 13 | document20 | 32 | 21 / 21 | edited | swapped "the" and "arrival"; replaced "country" with "nation" | 2 | 2 |
| 14 | document20 | 34 | 30 / 30 | exact | — | 0 | 0 |
| 15 | document3 | 37 | 28 / 28 | exact | — | 0 | 0 |
| 16 | document3 | 39 | 23 / 23 | edited | replaced "important" with "significant"; swapped "a" and "liberal" | 2 | 2 |
| 17 | document4 | 42 | 24 / 24 | exact | — | 0 | 0 |

**Result: 17 of 17 accepted, and every distance equals the number of edits in the sample annotation.** One extra check pairs two real sentences from different planted pairs (row 2's main sentence with row 9's reference) and is correctly rejected.

## 7. Rejected edge cases

These pairs are rejected **by design** under the shared matching policy. Each one is covered by a passing test.

| Case | Example | Why it is rejected |
|---|---|---|
| Empty token list (either side) | `[]` vs `[]`; 5 words vs `[]` | Empty token lists are rejected |
| Short sentence with any edit | 4 words, one replaced | Shorter side has 1–4 words, so `k = 0` |
| Short side decides the budget | 4 vs 5 words, one insertion | Shorter side is 4 words, so `k = 0`, even though the longer side has 5 |
| Over budget at 5–9 words | 5 or 9 words with two replacements | 2 edits > `k = 1` |
| Over budget at 10+ words | 10 words with three replacements | 3 edits > `k = 2` |
| Length gap too large | 10 vs 13 words | Gap 3 > `k = 2`; rejected before any table work |
| Repeated words, two edits | `a b a b a b` vs `b a b a b a` | OSA distance 2 > `k = 1` for 6 words |
| Unrelated sentences | 10 unrelated words; two different real sample sentences | Distance far above `k` |

**Known limits of the policy (documented, not changed):**

- **Very short sentences must be exact copies.** A one-word edit in a 4-word sentence is never a match. That is the price of keeping common short phrases from matching by accident.
- **Restricted edit sequences.** OSA can give a larger distance than unrestricted Damerau–Levenshtein when operations overlap.
- **Tokenization.** The matcher takes normalized tokens. The standalone tests supply their own tokenizer, and sentence segmentation is handled by the application.
- **Shared budget.** The matcher reads `k` from `edit_budget`. Recheck the index filter if the matching policy changes.

## 8. Integration validation

The instructor's sample output lists 17 sentence pairs and summarizes three additional matches in `document18.txt`. Run the integrated executable on the complete sample to verify the document counts, ranking, and displayed pairs.
