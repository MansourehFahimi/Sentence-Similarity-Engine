// Indexed sentence search (Sasan).
//
// The expensive part of comparing every main sentence with every reference sentence is the
// number of pairs. This module avoids most of them with an inverted index built over the MAIN
// document:   token -> [(main sentence, frequency in that main sentence), ...]
// The main document is the same for every reference file, so the index is built once and
// reused. Each reference sentence is then streamed through it: every word of the reference
// sentence is looked up, and the shared-word count (multiset overlap) is accumulated for the
// main sentences that contain it. Only pairs that share enough words reach the verifier.
//
// Why the filter is safe: with at most k word edits (insert, delete, replace, adjacent swap)
// two sentences of lengths m and n still share at least max(m, n) - k word occurrences,
// because one edit damages at most one occurrence of the longer sentence. Pairs below that
// bound can never match.
//
// Count known reference token occurrences, then traverse each distinct token's
// posting list once. Each posting contributes min(main_frequency, reference_frequency),
// exactly the same multiset overlap as processing every occurrence separately.

#include "cmp3005_contract.hpp"
#include "indexed_stats.hpp"

#include <algorithm>
#include <cstdint>
#include <unordered_map>

namespace {

IndexedStats g_stats;

struct TokenHash {
    std::size_t operator()(const std::string& token) const noexcept {
        return static_cast<std::size_t>(fnv1a_64(token));
    }
};

struct Posting {
    std::size_t sentence;  // main sentence index
    std::uint32_t freq;    // occurrences of the token in that main sentence
};

constexpr std::uint32_t kNoToken = 0xFFFFFFFFu;

// Inverted index over the main document, rebuilt only when the main document changes.
// token -> dense id goes through a small open-addressing table (linear probing, load <= 0.5).
// It stores the full 64-bit hash and still compares the token text on a hash match, so a
// hash collision can never produce a wrong hit. It is flat and fits in cache, which makes the
// common case (a reference word that is not in the main document) one or two probes.
struct MainIndex {
    struct Slot {
        std::uint64_t hash = 0;
        std::uint32_t id = kNoToken;
    };
    std::vector<std::vector<std::string>> snapshot;  // copy of the main tokens, used to detect a change
    std::vector<std::string> words;                  // token text by id
    std::vector<std::vector<Posting>> postings;      // indexed by token id
    std::vector<Slot> slots;
    std::size_t mask = 0;

    std::uint32_t find(const std::string& token) const {
        const std::uint64_t h = fnv1a_64(token);
        for (std::size_t i = static_cast<std::size_t>(h) & mask;; i = (i + 1) & mask) {
            const Slot& s = slots[i];
            if (s.id == kNoToken) return kNoToken;
            if (s.hash == h && words[s.id] == token) return s.id;
        }
    }
};

MainIndex g_index;
bool g_index_valid = false;

bool same_tokens(const Document& main, const MainIndex& index) {
    if (index.snapshot.size() != main.sentences.size()) return false;
    for (std::size_t i = 0; i < main.sentences.size(); ++i)
        if (index.snapshot[i] != main.sentences[i].tokens) return false;
    return true;
}

void build_main_index(const Document& main, MainIndex& index) {
    index.snapshot.clear();
    index.words.clear();
    index.postings.clear();
    std::unordered_map<std::string, std::uint32_t, TokenHash> ids;  // used only while building
    std::unordered_map<std::string, std::uint32_t, TokenHash> freq;
    for (std::size_t i = 0; i < main.sentences.size(); ++i) {
        const auto& tokens = main.sentences[i].tokens;
        index.snapshot.push_back(tokens);
        freq.clear();
        for (const auto& t : tokens) ++freq[t];
        for (const auto& entry : freq) {
            auto it = ids.find(entry.first);
            if (it == ids.end()) {
                it = ids.emplace(entry.first, static_cast<std::uint32_t>(index.postings.size())).first;
                index.words.push_back(entry.first);
                index.postings.emplace_back();
            }
            index.postings[it->second].push_back({i, entry.second});
            ++g_stats.postings_built;
        }
    }
    std::size_t capacity = 16;
    while (capacity < 2 * index.words.size()) capacity <<= 1;
    index.slots.assign(capacity, MainIndex::Slot{});
    index.mask = capacity - 1;
    for (std::uint32_t id = 0; id < index.words.size(); ++id) {
        const std::uint64_t h = fnv1a_64(index.words[id]);
        std::size_t i = static_cast<std::size_t>(h) & index.mask;
        while (index.slots[i].id != kNoToken) i = (i + 1) & index.mask;
        index.slots[i].hash = h;
        index.slots[i].id = id;
    }
}

}  // namespace

std::uint64_t fnv1a_64(const std::string& token) {
    std::uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : token) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

void indexed_stats_reset() { g_stats = IndexedStats{}; }

IndexedStats indexed_stats_get() { return g_stats; }

DocumentResult search_indexed(const Document& main, const Document& reference,
                              const MatchDistance& verify) {
    DocumentResult result;
    result.filename = reference.filename;
    if (reference.sentences.empty() || main.sentences.empty()) return result;

    if (!g_index_valid || !same_tokens(main, g_index)) {
        build_main_index(main, g_index);
        g_index_valid = true;
    }
    const MainIndex& index = g_index;

    const std::size_t main_count = main.sentences.size();
    std::vector<std::uint32_t> overlap(main_count, 0);   // shared words with the current reference sentence
    std::vector<std::size_t> touched;                    // main sentences with overlap > 0
    std::vector<std::uint32_t> seen(index.postings.size(), 0);  // occurrences in the current reference sentence
    std::vector<Match> best(main_count);
    std::vector<char> has_best(main_count, 0);
    std::vector<std::uint32_t> token_ids;  // distinct known ids, in first-occurrence order

    for (std::size_t ri = 0; ri < reference.sentences.size(); ++ri) {
        const auto& r_tokens = reference.sentences[ri].tokens;
        if (r_tokens.empty()) continue;

        // A reference word absent from the entire main vocabulary must be
        // deleted or replaced in every possible match. Each such occurrence
        // costs at least one edit; a swap cannot remove it. The pair's budget
        // is at most the reference-only budget because it uses the shorter
        // sentence. Reject before touching postings, and retain known ids so
        // the surviving sentence's words are not hashed a second time.
        // Aggregate multiplicities while looking up ids; rejected sentences
        // must reset their partial counts without visiting any postings.
        token_ids.clear();
        std::size_t absent = 0;
        const auto max_budget = static_cast<std::size_t>(
            edit_budget(r_tokens.size(), r_tokens.size()));
        for (const auto& token : r_tokens) {
            const std::uint32_t id = index.find(token);
            if (id == kNoToken) {
                if (++absent > max_budget) break;
            } else {
                if (seen[id]++ == 0) token_ids.push_back(id);
            }
        }
        if (absent > max_budget) {
            for (const std::uint32_t id : token_ids) seen[id] = 0;
            continue;
        }

        for (const std::uint32_t id : token_ids) {
            const std::uint32_t c = seen[id];
            seen[id] = 0;
            for (const Posting& p : index.postings[id]) {
                ++g_stats.postings_visited;
                if (overlap[p.sentence] == 0) {
                    touched.push_back(p.sentence);
                    ++g_stats.candidates_touched;
                }
                overlap[p.sentence] += std::min(c, p.freq);
            }
        }

        const std::size_t n = r_tokens.size();
        for (std::size_t mi : touched) {
            const std::size_t m = main.sentences[mi].tokens.size();
            const std::size_t longer = std::max(m, n);
            const std::size_t shorter = std::min(m, n);
            const std::size_t k = static_cast<std::size_t>(edit_budget(m, n));
            const std::size_t shared = overlap[mi];
            overlap[mi] = 0;
            if (longer - shorter > k) continue;
            if (shared + k < longer) continue;

            ++g_stats.candidates_verified;
            const std::optional<int> d = verify(main.sentences[mi], reference.sentences[ri]);
            if (!d) continue;
            const Match cand{mi, ri, *d};
            if (!has_best[mi] || better_reference(cand, best[mi])) {
                best[mi] = cand;
                has_best[mi] = 1;
            }
        }
        touched.clear();
    }

    for (std::size_t mi = 0; mi < main_count; ++mi)
        if (has_best[mi]) result.matches.push_back(best[mi]);
    return result;
}
