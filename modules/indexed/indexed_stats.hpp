#pragma once

#include <cstdint>
#include <string>

// Diagnostics for the indexed search. Not part of the shared contract: the
// benchmark and the tests use them to show how much work the index avoided.
struct IndexedStats {
    std::uint64_t postings_built = 0;      // (sentence, token) postings stored
    std::uint64_t postings_visited = 0;    // postings traversed while querying
    std::uint64_t candidates_touched = 0;  // reference sentences sharing >= 1 token
    std::uint64_t candidates_verified = 0; // pairs that passed the filter (verify calls)
};

void indexed_stats_reset();
IndexedStats indexed_stats_get();

// 64-bit FNV-1a over the bytes of a token (exposed so tests can check it).
std::uint64_t fnv1a_64(const std::string& token);
