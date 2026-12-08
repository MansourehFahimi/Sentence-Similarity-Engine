# Technical Report

Sentence Similarity Engine is a research-oriented C++17 implementation for detecting exact and lightly edited text reuse. Source snapshot: `9cb5228c36874b1a2f9059ab565f985e912ded39`.

```mermaid
flowchart TD
    A["Main and reference documents"] --> B["Segment sentences and normalize tokens"]
    B --> C["Brute-force search"]
    B --> D["Indexed candidate search"]
    C --> E["Word-level edit verifier"]
    D --> E
    E --> F["Rank reference documents and display matching pairs"]
```

The parser preserves display text and normalizes ASCII word tokens. Context helps resolve abbreviations such as St. The matching policy uses the shorter token count to choose a discrete edit budget. It permits insertion, deletion, replacement and adjacent transposition. Common prefix and suffix trimming reduces verifier work. Indexed search aggregates repeated tokens to reduce posting visits.

| Search mode | Candidate generation | Cost |
| --- | --- | --- |
| Brute force | Examine all main/reference sentence pairs | Up to M × R verifier calls for M main and R reference sentences |
| Indexed | Build main-side token postings and accumulate multiset overlap | Expected index construction linear in main tokens under ordinary hash behavior. Query cost includes token lookups, the sum of posting-list lengths scanned, candidate inspection and verification. Dense postings can approach exhaustive candidate counts. |

For a pair of lengths m and n, the dynamic-programming edit recurrence has an O(mn) full-grid upper bound. Affix trimming and banded, budget-limited computation reduce cells visited on typical accepted calls. The parser and ranking/output are shared costs.

## Benchmark results

![Whole-process runtime and indexed speedup](../benchmark/results/plot.webp)

| Workload | Baseline median (ms) | Indexed median (ms) | Speedup |
| --- | ---: | ---: | ---: |
| Sample, 1 document | 2.537 | 3.188 | 0.796× |
| Sample, 5 documents | 3.685 | 2.536 | 1.453× |
| Repetitive, 10 documents | 9.796 | 5.396 | 1.815× |
| Repetitive, 25 documents | 19.909 | 9.568 | 2.081× |
| Synthetic, 10 documents | 5.569 | 3.524 | 1.580× |
| Synthetic, 25 documents | 9.625 | 4.320 | 2.228× |
| Synthetic, 50 documents | 16.901 | 4.370 | 3.868× |

Timing is from one Linux x86-64 run, with 10 measured executions per workload and mode. These small workloads include process startup and should be rerun on the reader's machine. See the [raw measurements](../benchmark/results/raw_runs.csv) and [reproduction instructions](../benchmark/README.md).

Both modes recovered 93 planted positive labels with zero missed or extra document/main-position detections in the synthetic scorer. The label audit accepted all 131 positive and hard-negative labels. The generated-corpus detection precision, recall and F1 were each 1.00 for both modes. The scorer does not enumerate every negative sentence pair, so pair-level accuracy and real-world generalization are unmeasured here.

## Development decisions

The earlier normalized edit similarity and alternate hybrid-policy experiments explored changes to the matching semantics. The release preserves the established verifier and discrete budget. The Stage 07 posting-level early length filter was rejected after its evaluation showed no demonstrated runtime benefit. Earlier benchmark and correctness branches measured older source snapshots. The release measurements above use the selected source.

## Regression coverage

CMake/CTest covers parser, matcher, indexed equivalence, integration, test fixtures and CLI behavior. The Python suite checks the benchmark harness. The included repetitive workloads exercise less-selective posting lists.
