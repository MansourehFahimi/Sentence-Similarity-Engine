// Standalone tests for search_indexed. Test doubles live here only.
#include "cmp3005_contract.hpp"
#include "indexed_stats.hpp"

#include <algorithm>
#include <iostream>
#include <map>
#include <random>
#include <sstream>

static int g_failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " #cond "\n"; \
        }                                                                        \
    } while (0)

static Sentence S(const std::string& text) {
    Sentence s;
    s.text = text;
    std::istringstream in(text);
    for (std::string w; in >> w;) s.tokens.push_back(w);
    return s;
}

static Document Doc(const std::string& name, const std::vector<std::string>& texts) {
    Document d;
    d.filename = name;
    for (const auto& t : texts) d.sentences.push_back(S(t));
    return d;
}

// Full-matrix OSA used only as an independent oracle in tests.
static int osa_full(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    const std::size_t m = a.size(), n = b.size();
    std::vector<std::vector<int>> dp(m + 1, std::vector<int>(n + 1, 0));
    for (std::size_t i = 0; i <= m; ++i) dp[i][0] = static_cast<int>(i);
    for (std::size_t j = 0; j <= n; ++j) dp[0][j] = static_cast<int>(j);
    for (std::size_t i = 1; i <= m; ++i)
        for (std::size_t j = 1; j <= n; ++j) {
            int cost = a[i - 1] == b[j - 1] ? 0 : 1;
            dp[i][j] = std::min({dp[i - 1][j] + 1, dp[i][j - 1] + 1, dp[i - 1][j - 1] + cost});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1])
                dp[i][j] = std::min(dp[i][j], dp[i - 2][j - 2] + 1);
        }
    return dp[m][n];
}

// Verifier obeying the production policy (budget + length gate + OSA).
static std::optional<int> policy_verify(const Sentence& a, const Sentence& b) {
    if (a.tokens.empty() || b.tokens.empty()) return std::nullopt;
    const int k = edit_budget(a.tokens.size(), b.tokens.size());
    const std::size_t lo = std::min(a.tokens.size(), b.tokens.size());
    const std::size_t hi = std::max(a.tokens.size(), b.tokens.size());
    if (hi - lo > static_cast<std::size_t>(k)) return std::nullopt;
    const int d = osa_full(a.tokens, b.tokens);
    return d <= k ? std::optional<int>(d) : std::nullopt;
}

// Brute force with the same verifier: oracle for equivalence tests.
static DocumentResult brute(const Document& main, const Document& ref, const MatchDistance& v) {
    DocumentResult r;
    r.filename = ref.filename;
    for (std::size_t mi = 0; mi < main.sentences.size(); ++mi) {
        bool have = false;
        Match best{mi, 0, 0};
        for (std::size_t ri = 0; ri < ref.sentences.size(); ++ri) {
            auto d = v(main.sentences[mi], ref.sentences[ri]);
            if (!d) continue;
            Match c{mi, ri, *d};
            if (!have || better_reference(c, best)) { best = c; have = true; }
        }
        if (have) r.matches.push_back(best);
    }
    return r;
}

static bool same(const DocumentResult& a, const DocumentResult& b) {
    if (a.filename != b.filename || a.matches.size() != b.matches.size()) return false;
    for (std::size_t i = 0; i < a.matches.size(); ++i)
        if (a.matches[i].main_index != b.matches[i].main_index ||
            a.matches[i].reference_index != b.matches[i].reference_index ||
            a.matches[i].edits != b.matches[i].edits) return false;
    return true;
}

static void test_fnv() {
    CHECK(fnv1a_64("") == 0xcbf29ce484222325ULL);
    CHECK(fnv1a_64("a") == 0xaf63dc4c8601ec8cULL);
    CHECK(fnv1a_64("foobar") == 0x85944171f73967e8ULL);
}

static void test_edited_reaches_verifier_unrelated_filtered() {
    Document main = Doc("main", {"we read old books every day"});
    Document ref = Doc("r.txt", {"we read new books every day", "the cat sat on the mat"});
    int calls = 0;
    std::vector<std::size_t> seen;
    MatchDistance v = [&](const Sentence& a, const Sentence& b) {
        ++calls;
        for (std::size_t i = 0; i < ref.sentences.size(); ++i)
            if (&ref.sentences[i] == &b) seen.push_back(i);
        return policy_verify(a, b);
    };
    indexed_stats_reset();
    DocumentResult r = search_indexed(main, ref, v);
    CHECK(r.filename == "r.txt");
    CHECK(calls == 1);
    CHECK(seen.size() == 1 && seen[0] == 0);
    CHECK(r.matches.size() == 1);
    CHECK(r.matches[0].main_index == 0 && r.matches[0].reference_index == 0 && r.matches[0].edits == 1);
    IndexedStats st = indexed_stats_get();
    CHECK(st.candidates_verified == 1);
    CHECK(st.candidates_touched == 1);
}

static void test_low_overlap_rejected_without_calling_verifier() {
    Document main = Doc("main", {"we read old books every day"});
    Document ref = Doc("r.txt", {"we read about books and history"});  // shares 3 of 6, need 5
    int calls = 0;
    MatchDistance v = [&](const Sentence&, const Sentence&) { ++calls; return std::optional<int>(0); };
    DocumentResult r = search_indexed(main, ref, v);
    CHECK(calls == 0);
    CHECK(r.matches.empty());
}

static void test_same_words_wrong_order_goes_to_verifier_and_is_rejected() {
    Document main = Doc("main", {"we read old books every day"});
    Document ref = Doc("r.txt", {"every day we read old books"});
    int calls = 0;
    MatchDistance v = [&](const Sentence& a, const Sentence& b) { ++calls; return policy_verify(a, b); };
    DocumentResult r = search_indexed(main, ref, v);
    CHECK(calls == 1);
    CHECK(r.matches.empty());
}

static void test_repeated_words_use_multiset_overlap() {
    // Main repeats "the" 5 times; reference has it once. Plain set overlap would be 2 of 6,
    // multiset overlap is 2 as well, so the pair must be filtered (need >= 5).
    Document main = Doc("main", {"the the the the the end"});
    Document ref = Doc("r.txt", {"the cat sat on the end"});
    int calls = 0;
    MatchDistance v = [&](const Sentence&, const Sentence&) { ++calls; return std::optional<int>(1); };
    DocumentResult r = search_indexed(main, ref, v);
    CHECK(calls == 0);
    CHECK(r.matches.empty());

    // Repeated words that are all present: identical multiset reaches the verifier and matches.
    Document main2 = Doc("main", {"to be or not to be"});
    Document ref2 = Doc("r.txt", {"to be or not to be"});
    DocumentResult r2 = search_indexed(main2, ref2, policy_verify);
    CHECK(r2.matches.size() == 1 && r2.matches[0].edits == 0);
}

static void test_changed_rare_token_still_found() {
    Document main = Doc("main", {"alpha beta gamma delta epsilon zeta eta theta iota kappa lambda"});
    Document ref = Doc("r.txt", {"alpha beta gamma delta epsilon zeta eta theta iota kappa mu"});
    DocumentResult r = search_indexed(main, ref, policy_verify);
    CHECK(r.matches.size() == 1 && r.matches[0].edits == 1);
}

static void test_ties_prefer_earlier_reference_and_exact_beats_edit() {
    Document main = Doc("main", {"one two three four five six"});
    // index 0: edited (1), index 1: exact (0), index 2: exact duplicate (0)
    Document ref = Doc("r.txt", {"one two three four five seven", "one two three four five six",
                                  "one two three four five six"});
    DocumentResult r = search_indexed(main, ref, policy_verify);
    CHECK(r.matches.size() == 1);
    CHECK(r.matches[0].reference_index == 1 && r.matches[0].edits == 0);

    // equal distance, two edited candidates: earlier index wins regardless of traversal order
    Document ref2 = Doc("r.txt", {"one two three four five aaa", "one two three four five bbb"});
    DocumentResult r2 = search_indexed(main, ref2, policy_verify);
    CHECK(r2.matches.size() == 1 && r2.matches[0].reference_index == 0 && r2.matches[0].edits == 1);
}

static void test_duplicate_main_sentences_keep_both_positions() {
    Document main = Doc("main", {"one two three four five six", "unrelated words only here today", "one two three four five six"});
    Document ref = Doc("r.txt", {"one two three four five six"});
    DocumentResult r = search_indexed(main, ref, policy_verify);
    CHECK(r.matches.size() == 2);
    CHECK(r.matches[0].main_index == 0 && r.matches[1].main_index == 2);
}

static void test_empty_reference_and_empty_main_tokens() {
    Document main = Doc("main", {"one two three four five six"});
    Document empty = Doc("empty.txt", {});
    int calls = 0;
    MatchDistance v = [&](const Sentence&, const Sentence&) { ++calls; return std::optional<int>(0); };
    DocumentResult r = search_indexed(main, empty, v);
    CHECK(r.filename == "empty.txt" && r.matches.empty() && calls == 0);

    Document tokenless = Doc("main", {""});
    Document ref = Doc("r.txt", {"one two three"});
    DocumentResult r2 = search_indexed(tokenless, ref, v);
    CHECK(r2.matches.empty() && calls == 0);
}

static void test_verifier_rejection_of_high_overlap() {
    Document main = Doc("main", {"one two three four five six"});
    Document ref = Doc("r.txt", {"one two three four five six"});
    int calls = 0;
    MatchDistance v = [&](const Sentence&, const Sentence&) { ++calls; return std::optional<int>(); };
    DocumentResult r = search_indexed(main, ref, v);
    CHECK(calls == 1 && r.matches.empty());
}

static std::string random_sentence(std::mt19937& g, const std::vector<std::string>& vocab, int len) {
    std::string s;
    for (int i = 0; i < len; ++i) {
        if (i) s += ' ';
        s += vocab[g() % vocab.size()];
    }
    return s;
}

static std::string mutate(std::mt19937& g, const std::string& text, const std::vector<std::string>& vocab, int edits) {
    Sentence s = S(text);
    auto t = s.tokens;
    for (int e = 0; e < edits && !t.empty(); ++e) {
        std::size_t p = g() % t.size();
        switch (g() % 4) {
            case 0: t.erase(t.begin() + p); break;
            case 1: t.insert(t.begin() + p, vocab[g() % vocab.size()]); break;
            case 2: t[p] = vocab[g() % vocab.size()]; break;
            default: if (p + 1 < t.size()) std::swap(t[p], t[p + 1]);
        }
    }
    std::string out;
    for (std::size_t i = 0; i < t.size(); ++i) out += (i ? " " : "") + t[i];
    return out;
}

static void test_random_equivalence_with_brute_force() {
    std::mt19937 g(12345);
    std::vector<std::string> vocab;
    for (int i = 0; i < 25; ++i) vocab.push_back("w" + std::to_string(i));
    for (int round = 0; round < 200; ++round) {
        std::vector<std::string> ref_texts, main_texts;
        for (int i = 0; i < 12; ++i) ref_texts.push_back(random_sentence(g, vocab, 1 + g() % 14));
        for (int i = 0; i < 8; ++i) {
            if (g() % 2) main_texts.push_back(mutate(g, ref_texts[g() % ref_texts.size()], vocab, g() % 4));
            else main_texts.push_back(random_sentence(g, vocab, 1 + g() % 14));
        }
        Document main = Doc("main", main_texts), ref = Doc("ref.txt", ref_texts);
        CHECK(same(search_indexed(main, ref, policy_verify), brute(main, ref, policy_verify)));
    }
}

static void test_fewer_verifier_calls_than_brute_force() {
    std::vector<std::string> ref_texts;
    for (int i = 0; i < 100; ++i) ref_texts.push_back("a" + std::to_string(i) + " b" + std::to_string(i) +
                                                      " c" + std::to_string(i) + " d" + std::to_string(i) +
                                                      " e" + std::to_string(i) + " f" + std::to_string(i));
    Document ref = Doc("ref.txt", ref_texts);
    Document main = Doc("main", {ref_texts[40], ref_texts[7]});
    indexed_stats_reset();
    DocumentResult r = search_indexed(main, ref, policy_verify);
    CHECK(r.matches.size() == 2);
    CHECK(indexed_stats_get().candidates_verified == 2);  // brute force would call 200 times
}

static void test_main_index_is_reused_and_rebuilt_correctly() {
    std::mt19937 g(777);
    std::vector<std::string> vocab;
    for (int i = 0; i < 20; ++i) vocab.push_back("w" + std::to_string(i));
    for (int round = 0; round < 60; ++round) {
        std::vector<std::string> main_texts;
        for (int i = 0; i < 6; ++i) main_texts.push_back(random_sentence(g, vocab, 6 + g() % 8));
        Document main = Doc("main", main_texts);
        // Several reference files against the same main document (cache reused between calls).
        for (int r = 0; r < 4; ++r) {
            std::vector<std::string> ref_texts;
            for (int i = 0; i < 10; ++i) {
                if (g() % 3 == 0) ref_texts.push_back(mutate(g, main_texts[g() % main_texts.size()], vocab, g() % 3));
                else ref_texts.push_back(random_sentence(g, vocab, 1 + g() % 14));
            }
            Document ref = Doc("ref" + std::to_string(r) + ".txt", ref_texts);
            CHECK(same(search_indexed(main, ref, policy_verify), brute(main, ref, policy_verify)));
        }
        // Change ONE word in ONE main sentence, same sentence count: the cached index must be rebuilt.
        std::vector<std::string> changed = main_texts;
        changed[g() % changed.size()] += " extraword";
        Document main2 = Doc("main", changed);
        std::vector<std::string> ref_texts;
        for (const auto& t : changed) ref_texts.push_back(t);
        Document ref = Doc("ref.txt", ref_texts);
        CHECK(same(search_indexed(main2, ref, policy_verify), brute(main2, ref, policy_verify)));
        CHECK(search_indexed(main2, ref, policy_verify).matches.size() >= 1);
    }
}

static void test_reference_sentence_with_repeated_token_counts_multiset() {
    // main has "a" twice; reference has "a" three times: overlap for "a" must be min(2,3) = 2.
    Document main = Doc("main", {"a a b c d e"});
    Document ref = Doc("r.txt", {"a a a b c d"});  // shared: a,a,b,c,d = 5 of 6, k = 1, needs 5
    int calls = 0;
    MatchDistance v = [&](const Sentence&, const Sentence&) { ++calls; return std::optional<int>(1); };
    DocumentResult r = search_indexed(main, ref, v);
    CHECK(calls == 1 && r.matches.size() == 1);
    // reference has "a" once while main has it twice: overlap 1 for "a" -> 4 of 6, below 5: filtered.
    Document ref2 = Doc("r2.txt", {"a b c d e f"});
    calls = 0;
    DocumentResult r2 = search_indexed(main, ref2, v);
    CHECK(calls == 1);  // shares a,b,c,d,e = 5 of 6: allowed
    Document ref3 = Doc("r3.txt", {"a b c d f g"});  // shares a,b,c,d = 4 of 6: filtered
    calls = 0;
    DocumentResult r3 = search_indexed(main, ref3, v);
    CHECK(calls == 0 && r3.matches.empty());
}

static void test_absent_word_prefilter_preserves_matches_and_positions() {
    const Document main = Doc("main", {"a b c d e f g h i j"});
    const Document impossible = Doc("r.txt", {"a b c d e f g absent1 absent2 absent3"});
    indexed_stats_reset();
    CHECK(search_indexed(main, impossible, policy_verify).matches.empty());
    CHECK(indexed_stats_get().postings_visited == 0);
    CHECK(indexed_stats_get().candidates_touched == 0);

    // Two absent occurrences of the same word are allowed at budget two.
    const Document two_absent = Doc("two.txt", {"new new c d e f g h i j"});
    const auto two_result = search_indexed(main, two_absent, policy_verify);
    CHECK(two_result.matches.size() == 1);
    if (!two_result.matches.empty()) CHECK(two_result.matches[0].edits == 2);

    // A rejected sentence must not change the original reference positions
    // or leave overlap/occurrence state behind for the next sentence.
    const Document reference = Doc("r.txt", {
        "a b c d e f g absent1 absent2 absent3",
        "new new c d e f g h i j",
        "b a c d e f g h i j"
    });
    const auto result = search_indexed(main, reference, policy_verify);
    CHECK(same(result, brute(main, reference, policy_verify)));
    CHECK(result.matches.size() == 1);
    CHECK(result.matches[0].reference_index == 2 && result.matches[0].edits == 1);

    // A repeated absent token counts once per occurrence, not once per word.
    const Document shorter = Doc("main", {"a b c d e f"});
    const Document repeated = Doc("repeat.txt", {"a b c d new new"});
    indexed_stats_reset();
    CHECK(search_indexed(shorter, repeated, policy_verify).matches.empty());
    CHECK(indexed_stats_get().postings_visited == 0);

    // The reference-only budget is an upper bound; the verifier still uses
    // the shorter side when a pair crosses a budget boundary.
    const Document boundary_main = Doc("main", {"a b c d", "a b c d e"});
    const Document boundary_ref = Doc("boundary.txt", {"a b c d new", "a b c d"});
    CHECK(same(search_indexed(boundary_main, boundary_ref, policy_verify),
               brute(boundary_main, boundary_ref, policy_verify)));
}

static void test_absent_words_random_equivalence() {
    std::mt19937 g(20261119);
    const std::vector<std::string> main_vocab = {"a", "b", "c", "d", "e", "f"};
    const std::vector<std::string> reference_vocab = {
        "a", "b", "c", "d", "e", "f", "new1", "new2", "new3"
    };
    for (int round = 0; round < 300; ++round) {
        std::vector<std::string> main_texts, reference_texts;
        for (int i = 0; i < 5; ++i)
            main_texts.push_back(random_sentence(g, main_vocab, 1 + g() % 18));
        for (int i = 0; i < 10; ++i) {
            if (i % 2 == 0)
                reference_texts.push_back(mutate(g, main_texts[g() % main_texts.size()],
                                                reference_vocab, g() % 4));
            else
                reference_texts.push_back(random_sentence(g, reference_vocab, 1 + g() % 18));
        }
        const Document main = Doc("main", main_texts);
        const Document reference = Doc("reference.txt", reference_texts);
        CHECK(same(search_indexed(main, reference, policy_verify),
                   brute(main, reference, policy_verify)));
    }
}

// Distinct-id aggregation must preserve multiset overlap and reset partial counts.
static void test_aggregated_posting_counts_and_reset() {
    const Document main = Doc("main", {"a a a b b c", "a b b b c c", "a a a b b c"});
    const Document rejected = Doc("rejected", {"a a a absent absent absent"});
    indexed_stats_reset();
    CHECK(search_indexed(main, rejected, policy_verify).matches.empty());
    CHECK(indexed_stats_get().postings_visited == 0);
    const Document ref = Doc("ref", {"a a a absent absent absent", "a a a b b c",
                                      "a b b b c c", "a a a a a a", "a a a b b c"});
    indexed_stats_reset();
    const auto got = search_indexed(main, ref, policy_verify);
    CHECK(same(got, brute(main, ref, policy_verify)));
    const auto stats = indexed_stats_get();
    CHECK(stats.postings_visited == 30); // 3*3 + 3*3 + 1*3 + 3*3
    CHECK(stats.candidates_touched == 12);
    CHECK(stats.candidates_verified == 5);
    CHECK(got.matches.size() == 3);
    const Document unique = Doc("unique", {"a b c d e f"});
    const Document unique_ref = Doc("u", {"a b c d e f"});
    indexed_stats_reset();
    CHECK(same(search_indexed(unique, unique_ref, policy_verify), brute(unique, unique_ref, policy_verify)));
    CHECK(indexed_stats_get().postings_visited == 6);
    // Known counts from a rejected sentence must not inflate a later overlap.
    const Document reset_main = Doc("reset", {"a a a a b c"});
    const Document reset_ref = Doc("r", {"a a a a x x", "a b b b b c", "a a a a b c"});
    std::vector<std::size_t> calls;
    MatchDistance v = [&](const Sentence& a, const Sentence& b) {
        calls.push_back(static_cast<std::size_t>(&b - reset_ref.sentences.data()));
        return policy_verify(a,b);
    };
    indexed_stats_reset();
    CHECK(same(search_indexed(reset_main, reset_ref, v), brute(reset_main, reset_ref, policy_verify)));
    CHECK(calls.size() == 1 && calls.front() == 2);
    CHECK(indexed_stats_get().postings_visited == 6);
}

int main() {
    test_aggregated_posting_counts_and_reset();
    test_absent_word_prefilter_preserves_matches_and_positions();
    test_absent_words_random_equivalence();
    test_main_index_is_reused_and_rebuilt_correctly();
    test_reference_sentence_with_repeated_token_counts_multiset();
    test_fnv();
    test_edited_reaches_verifier_unrelated_filtered();
    test_low_overlap_rejected_without_calling_verifier();
    test_same_words_wrong_order_goes_to_verifier_and_is_rejected();
    test_repeated_words_use_multiset_overlap();
    test_changed_rare_token_still_found();
    test_ties_prefer_earlier_reference_and_exact_beats_edit();
    test_duplicate_main_sentences_keep_both_positions();
    test_empty_reference_and_empty_main_tokens();
    test_verifier_rejection_of_high_overlap();
    test_random_equivalence_with_brute_force();
    test_fewer_verifier_calls_than_brute_force();
    if (g_failures) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all indexed tests passed\n";
    return 0;
}
