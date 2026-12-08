# Brute-force baseline

> Existing analysis note.

For each main sentence, the baseline visits each sentence in the reference document and calls the supplied verifier. It keeps the accepted pair with the fewest edits and breaks ties by the earlier reference position. It appends at most one match per main position, in main-document order. The scan continues after an exact match so the baseline always measures exhaustive traversal.

Let `N` be the number of main sentences, `M_d` the number of sentences in reference document `d`, and `V` an upper bound on the time per verification. There are exactly `N × M_d` calls for one reference and `N × sum(M_d)` over all references. Per reference, the search takes `O(N + N × M_d × (1 + V))`, plus the cost of copying the reference filename. The `O(N)` term covers the outer loop even when the reference is empty. The implemented banded verifier has an upper bound of `O((k+1)LW)` using the plan's edit budget, maximum sentence length in tokens and maximum token length in bytes.

The traversal keeps one best match and uses constant auxiliary space, excluding verifier workspace and the returned result. The result stores the filename and up to `N` match records. File reading, scoring and rendering are performed by the app module.

See [SAMPLE_CHECK.md](SAMPLE_CHECK.md) for instructions to run the baseline against the instructor’s sample.
