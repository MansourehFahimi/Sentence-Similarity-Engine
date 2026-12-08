#include "cmp3005_contract.hpp"

#include <iostream>

int main(int argc, char* argv[]) {
    const MatchDistance verify = match_distance;
    const Search baseline = [&verify](const Document& main, const Document& reference) {
        return search_brute_force(main, reference, verify);
    };
    const Search indexed = [&verify](const Document& main, const Document& reference) {
        return search_indexed(main, reference, verify);
    };
    return run_detector(argc, argv, baseline, indexed, std::cout, std::cerr);
}
