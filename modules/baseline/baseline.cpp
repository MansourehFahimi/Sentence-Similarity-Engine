#include "cmp3005_contract.hpp"

DocumentResult search_brute_force(const Document& main, const Document& reference,
                                 const MatchDistance& verify) {
    DocumentResult result{reference.filename, {}};

    for (std::size_t i = 0; i < main.sentences.size(); ++i) {
        std::optional<Match> best;
        for (std::size_t j = 0; j < reference.sentences.size(); ++j) {
            const auto distance = verify(main.sentences[i], reference.sentences[j]);
            if (!distance) {
                continue;
            }

            const Match candidate{i, j, *distance};
            if (!best || better_reference(candidate, *best)) {
                best = candidate;
            }
        }

        if (best) {
            result.matches.push_back(*best);
        }
    }

    return result;
}
