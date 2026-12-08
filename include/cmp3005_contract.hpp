#pragma once

#include <cstddef>
#include <functional>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

struct Sentence {
    std::string text;
    std::vector<std::string> tokens;
};

struct Document {
    std::string filename;
    std::vector<Sentence> sentences;
};

struct Match {
    std::size_t main_index;
    std::size_t reference_index;
    int edits;
};

struct DocumentResult {
    std::string filename;
    std::vector<Match> matches;
};

using MatchDistance = std::function<std::optional<int>(const Sentence&, const Sentence&)>;
using Search = std::function<DocumentResult(const Document&, const Document&)>;

inline int edit_budget(std::size_t m, std::size_t n) {
    const auto shorter = m < n ? m : n;
    return shorter < 5 ? 0 : (shorter < 10 ? 1 : 2);
}

inline bool better_reference(const Match& candidate, const Match& incumbent) {
    if (candidate.edits != incumbent.edits) {
        return candidate.edits < incumbent.edits;
    }
    return candidate.reference_index < incumbent.reference_index;
}

// Parmida
std::optional<int> match_distance(const Sentence& main, const Sentence& reference);

// Mansoureh
DocumentResult search_brute_force(const Document& main, const Document& reference,
                                 const MatchDistance& verify);

// Sasan
DocumentResult search_indexed(const Document& main, const Document& reference,
                              const MatchDistance& verify);

// Aida
int run_detector(int argc, char* argv[], const Search& baseline, const Search& indexed,
                 std::ostream& out, std::ostream& err);
