# Indexed Search Algorithm and Complexity

>  In particular, distinguish token occurrences from distinct token ids, and include index-build, hash-collision and cache-check costs in the team's own analysis.

Symbols: `N` main sentences, `M` sentences in the current reference document, `L` max tokens per sentence, `W` max token length in bytes, `k <= 2` edit cap, `D` reference documents, `M_d` sentences in document `d`.

## Algorithm (`search_indexed`)

The inverted index is built over the **main document** (the same for every reference file), once, and reused for all reference files. A first version built an index of each reference document instead; measuring it on the assembled program showed it was slower than brute force (about 0.7x on 200 documents), because it allocated a large hash table per reference file. See "Design history" below.

Main index (built once, rebuilt only if the main document's tokens change): `token -> [(main sentence, frequency in that sentence)]`. Tokens are mapped to dense ids through a small open-addressing table (linear probing, load at most 0.5) keyed by a 64-bit FNV-1a hash. The table stores the full hash and still compares the token text, so a hash collision can never produce a wrong hit.

For each reference document, for each reference sentence:

1. Count occurrences of words absent from the entire main vocabulary. If that count exceeds `edit_budget(n,n)`, reject the sentence before visiting any postings. Count known token occurrences and retain distinct token ids in first-occurrence order. Reset the partial counts if the reference sentence is rejected.
2. For each distinct known token id, traverse its posting list once. The contribution is the smaller of the reference token frequency and the posting's main-sentence frequency. This is the current Stage 06 multiset aggregation; the earlier occurrence-by-occurrence traversal is historical.
3. For each main sentence touched (overlap > 0): skip if `max(m,n) - min(m,n) > k` or `overlap + k < max(m,n)`; otherwise call `verify`.
4. Keep the best result per main sentence with `better_reference` (fewer edits, then smaller reference index). At the end, output at most one match per main position, in main order.

## Candidate filter correctness

A word edit (insert, delete, replace, adjacent swap) damages at most one occurrence in the longer sentence's multiset; a swap damages none. So a pair within `k` edits shares at least `max(m,n) - k` occurrences. For nonempty sentences, the shared edit budget is set by the length of the shorter sentence: 0 below 5 tokens, 1 for 5–9 tokens, and 2 for 10 or more. The overlap bound is therefore at least 1, so at least one posting reaches every accepted pair. The bound is necessary, not sufficient: word order is decided by the verifier (see the test with the same words in a different order).

The absent-word prefilter is also lossless under this policy. Every absent occurrence must be removed or replaced to reach any main sentence; either operation costs one edit, and an adjacent swap removes none. The pair budget uses the shorter sentence, so it never exceeds `edit_budget(n,n)`. Repeated absent words count separately. Rejection happens before visiting postings; any partial known-token occurrence counters are reset. Original reference indices are retained.

## Historical cost notes 

The table and aggregate formulas below predate the final frequency aggregation and are not a completed worst-case analysis. The implementation also uses vocabulary-sized `seen` and main-sentence-sized working arrays per reference call. Account for their initialization, the build-time maps, flat-table insertion, collision probes, cache comparison and result storage. Distinguish bytes from token counts.

`T_d` = tokens in reference document `d`, `T_main` = tokens in the main document, `P_t` = postings of token `t` (number of main sentences containing it).

| Step | Cost |
|---|---|
| Hash one token | `O(W)` |
| Build the main index (once per run) | `O(T_main * W)` expected; memory `O(T_main)` |
| Check that the cached main index is still valid (per call) | `O(T_main * W)` token comparisons (copy of the main tokens is kept) |
| Look up one reference token | Historical expected-case estimate; verify the byte cost of full token equality and the probe count. A hash match does not guarantee string equality. |
| Absent-word prepass per reference sentence | At most `O(L * W)` expected, often stops after `k+1` absent occurrences; reusable `O(L)` token-id buffer |
| Overlap accumulation for one distinct known token in a surviving reference sentence | `O(P_t)` |
| Candidate filtering | `O(C)`, `C` = touched (main, reference) pairs, `O(1)` each |
| Verification | `V` calls, each `O((k+1) * L * W)` with the shared banded OSA verifier |

Per reference document: `O(T_main*W + T_d*W + sum over tokens in surviving reference sentences of P_t + C + V*(k+1)*L*W)`.
Whole program: sum over the `D` reference documents, plus one main-index build. The per-call main-index check is the only term that repeats the main document's size for every reference file.

The prefilter reduces posting visits on unrelated text, but does not change the worst-case asymptotic bound. If all words are known, its extra pass and buffer writes may add overhead. Each surviving token is hashed once; cached ids are reused for posting traversal.

Hash-table costs are expected-case. A worst-case collision chain would make a lookup linear in the number of distinct main tokens; full token equality preserves correctness even when hash values collide.

## Worst-case scenario to investigate

If every reference sentence shares many words with every main sentence (very repetitive text, template sentences), then `C` approaches `N * M` for the document, `V` approaches `N * M`, and the index does the brute-force verifier work plus the cost of looking up every word and walking its postings (up to `N` per common word). This extra work can make indexed search slower than brute force. The benchmark includes a repetitive corpus to measure this case.

## Standalone tests

```sh
cmake -S modules/indexed -B build-indexed -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-indexed --config Release
ctest --test-dir build-indexed -C Release --output-on-failure
```

- One changed word reaches the verifier; an unrelated sentence does not (1 verifier call).
- Low overlap (3 of 6 shared, need 5) is rejected without calling the verifier.
- Same words in a different order reaches the verifier and is rejected by it.
- Repeated words are counted as a multiset.
- Changed rare token (11 tokens, one replaced) is still found.
- Exact match beats an earlier edited one; equal distance picks the earlier reference; duplicate reference sentences give one result.
- Duplicate main sentences keep both positions; empty reference and tokenless main sentence give no matches and no verifier calls.
- 200 random rounds: indexed result equals brute force (same verifier) for all selected tuples `(main, reference, edits)`.
- Pruning check: 100 reference sentences, 2 queries, 2 verifier calls (brute force would use 200).
- Absent-word prefilter: repeated unknown words, accepted two-edit boundary, shorter-side budget boundaries, and original reference positions after rejected sentences.
- 300 additional seeded random rounds with words absent from the main vocabulary, compared with the independent full-matrix OSA oracle for every selected tuple.
- FNV-1a known test vectors.
- The cached main index is reused across several reference files and rebuilt when one main word changes (60 random rounds compared with brute force).
- A word repeated in the reference sentence is counted as a multiset against the main sentence's frequency.

Use the assembled executable to validate its console output on the full sample and measure both modes. See the [benchmark guide](../../benchmark/README.md).

## Design history and measurements

The first source checkpoint cd7c226 uses a reference-side index and FNV-1a through string-keyed maps. The b0d0171 rewrite already contains both the reusable main-side index and the flat token lookup table. The intermediate design description below is historical; no separate source checkpoint for it is asserted. The original main fd3b480 precedes the absent-word prefilter (fc1760e), input processing changes (b5184c6) and the Phase A frequency aggregation (73f2aba). The full development chronology distinguishes these checkpoints.

Measured on the assembled program (Windows 11, g++ 15.2 Release, median of 10 runs, interim results in `benchmark/results/interim-1/`):

| Version | Search phase vs brute force, 200 synthetic documents |
|---|---|
| Index built per reference document (`unordered_map` of strings) | 0.47x (index slower: 174 ms vs 83 ms) |
| Index built once over the main document | 1.5x faster |
| Same, with a flat open-addressing token table | 1.9x faster (46 ms vs 87 ms) |

Whole-process time improves less (1.1x to 1.3x) because parsing the input is a large fixed cost shared by both modes (about 90 ms of about 180 ms at 200 documents). Brute force is also cheap here because the verifier rejects most pairs by length alone before any table work. The index pays off more as the main document and the number of documents grow, and the repetitive corpus (many candidates) is its weak case.

Equivalence was re-checked after each change: standalone tests (200 random rounds compared with brute force, plus cache reuse and rebuild tests), the assembled program's integration tests, and identical console output of both modes on the official sample and on every benchmark dataset.
## Prefilter measurements

The matching policy, parser, hash function, ranking and output format are unchanged. Measurements and reproducible validation are recorded in the experiment results. The earlier Windows timings above describe the earlier implementation; compare old and new timings only within the same measurement environment.
