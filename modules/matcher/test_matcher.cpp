// test_matcher.cpp — unit tests for match_distance.
// No test library is used (plan: standard library only), so we count
// failures ourselves and return a nonzero exit code if any check fails.
// CTest reads that exit code to decide pass/fail.

#include "cmp3005_contract.hpp"

#include <algorithm>
#include <iostream>
#include <optional>
#include <random>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Full-matrix OSA reference (plan 4.1, step 1).
// WHY it exists: this is the slow, easy-to-check "answer key". It fills the
// whole table so every step can be verified by hand. Later, the fast banded
// match_distance will be compared against it on many small cases.
// It lives in the test file because production code never uses it.
// ---------------------------------------------------------------------------
static int osa_reference(const std::vector<std::string>& a,
                         const std::vector<std::string>& b) {
    const std::size_t rows = a.size();
    const std::size_t cols = b.size();

    // dp[i][j] = fewest edits to turn the first i words of a into the
    // first j words of b. One extra row and column for the empty prefix.
    std::vector<std::vector<int>> dp(rows + 1, std::vector<int>(cols + 1, 0));

    // Base cases: turning i words into nothing needs i deletions, and turning
    // nothing into j words needs j insertions. Every other cell builds on these.
    for (std::size_t i = 0; i <= rows; ++i) {
        dp[i][0] = static_cast<int>(i);
    }
    for (std::size_t j = 0; j <= cols; ++j) {
        dp[0][j] = static_cast<int>(j);
    }

    for (std::size_t i = 1; i <= rows; ++i) {
        for (std::size_t j = 1; j <= cols; ++j) {
            // Comparing two whole words with == is allowed by the project rules.
            const int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;

            const int deletion    = dp[i - 1][j] + 1;         // drop a word from a
            const int insertion   = dp[i][j - 1] + 1;         // add a word to a
            const int replacement = dp[i - 1][j - 1] + cost;  // keep or replace

            int best = std::min({deletion, insertion, replacement});

            // Adjacent swap: if the last two words are crossed ("x y" vs
            // "y x"), one swap fixes both. This extra option is what makes the
            // distance OSA rather than plain Levenshtein.
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
                best = std::min(best, dp[i - 2][j - 2] + 1);
            }

            dp[i][j] = best;
        }
    }

    // The bottom-right cell covers both full sentences: that is the answer.
    return dp[rows][cols];
}

// The original bounded OSA rule, evaluated with a full matrix.
static std::optional<int> osa_policy_reference(const std::vector<std::string>& a,
                                               const std::vector<std::string>& b) {
    if (a.empty() || b.empty()) {
        return std::nullopt;
    }
    const int k = edit_budget(a.size(), b.size());
    const std::size_t gap = a.size() > b.size() ? a.size() - b.size() : b.size() - a.size();
    if (gap > static_cast<std::size_t>(k)) {
        return std::nullopt;
    }
    const int d = osa_reference(a, b);
    if (d <= k) {
        return d;
    }
    return std::nullopt;
}

// The extended policy also allows swapping two residual words and inserting
// one word between them. The original sentence lengths determine the budget.
static std::optional<int> policy_reference(const std::vector<std::string>& a,
                                           const std::vector<std::string>& b) {
    const auto osa = osa_policy_reference(a, b);
    if (osa || edit_budget(a.size(), b.size()) != 2) {
        return osa;
    }

    const auto& shorter = a.size() <= b.size() ? a : b;
    const auto& longer = a.size() <= b.size() ? b : a;
    if (longer.size() != shorter.size() + 1) {
        return std::nullopt;
    }
    const auto first = std::mismatch(shorter.begin(), shorter.end(), longer.begin()).first;
    const auto last = std::mismatch(shorter.rbegin(), shorter.rend(), longer.rbegin()).first.base();
    if (last - first != 2) {
        return std::nullopt;
    }

    // Apply the two permitted edits to the shorter sentence and compare the
    // reconstructed sentence with the original longer sentence.
    auto rewritten = shorter;
    const auto offset = first - shorter.begin();
    std::iter_swap(rewritten.begin() + offset, rewritten.begin() + offset + 1);
    rewritten.insert(rewritten.begin() + offset + 1, longer[offset + 1]);
    if (rewritten == longer) {
        return 2;
    }
    return std::nullopt;
}

// Splits real text into lowercase words for the sample-derived tests, using
// the plan 3.2 rule: runs of ASCII letters and digits are words, everything
// else separates them. WHY it is here: Aida owns the real tokenizer, and the
// matcher tests must not depend on her module. Characters are scanned one by
// one, with no built-in text search.
static std::vector<std::string> tokenize_for_test(const std::string& text) {
    std::vector<std::string> words;
    std::string word;
    for (char c : text) {
        const bool lower = (c >= 'a' && c <= 'z');
        const bool upper = (c >= 'A' && c <= 'Z');
        const bool digit = (c >= '0' && c <= '9');
        if (lower || digit) {
            word += c;
        } else if (upper) {
            word += static_cast<char>(c - 'A' + 'a');
        } else if (!word.empty()) {
            words.push_back(word);
            word.clear();
        }
    }
    if (!word.empty()) {
        words.push_back(word);
    }
    return words;
}

// Counts failed checks so main() can report the overall result at the end
// instead of stopping at the first problem.
static int failures = 0;

// Prints PASS/FAIL for one named check, so the test output shows exactly
// which case broke.
static void check(bool ok, const std::string& name) {
    std::cout << (ok ? "PASS  " : "FAIL  ") << name << '\n';
    if (!ok) {
        ++failures;
    }
}

// Turns an optional distance into readable text for failure messages.
static std::string show(const std::optional<int>& d) {
    return d.has_value() ? std::to_string(*d) : "no match";
}

// Runs match_distance on two token lists and checks the answer. On failure
// it also prints what came back, so the problem is visible right away.
static void expect(const std::vector<std::string>& a, const std::vector<std::string>& b,
                   std::optional<int> expected, const std::string& name) {
    const std::optional<int> got = match_distance(Sentence{"", a}, Sentence{"", b});
    check(got == expected, name + " -> expected " + show(expected) + ", got " + show(got));
}

static void conditional_policy_examples() {
    const auto original = tokenize_for_test("Our university council will consider important legislative changes next week.");
    const auto positive = tokenize_for_test("Our university council will consider legislative indeed important changes next week.");
    const auto wrong_endpoint = tokenize_for_test("Our university council will consider legislative indeed unrelated changes next week.");
    const auto two_insertions = tokenize_for_test("Our university council will consider legislative indeed very important changes next week.");
    const auto short_original = tokenize_for_test("The council will consider important legislative changes next week.");
    const auto short_positive = tokenize_for_test("The council will consider legislative indeed important changes next week.");

    check(osa_reference(original, positive) == 3 && !osa_policy_reference(original, positive),
          "Pure OSA scores the swap with an intervening insertion at 3");
    expect(original, positive, 2, "Conditional policy accepts a swap with one intervening insertion");
    expect(positive, original, 2, "Conditional policy applies in both directions");
    expect(original, wrong_endpoint, std::nullopt, "Reject an intervening insertion with an unrelated endpoint");
    expect(original, two_insertions, std::nullopt, "Reject two intervening insertions");
    expect(short_original, short_positive, std::nullopt, "Reject the exception when the original budget is 1");
}

// Counters for the real sample pairs, so the output states directly how many
// of the teacher's pairs were accepted instead of us counting PASS lines.
static int sample_pairs_tested = 0;
static int sample_pairs_accepted = 0;

// Same as expect(), but starting from real sentence text. A call that
// expects a distance is one of the teacher's real pairs, so it is counted.
static void expect_text(const std::string& main_text, const std::string& reference_text,
                        std::optional<int> expected, const std::string& name) {
    const std::vector<std::string> a = tokenize_for_test(main_text);
    const std::vector<std::string> b = tokenize_for_test(reference_text);
    if (expected.has_value()) {
        ++sample_pairs_tested;
        if (match_distance(Sentence{"", a}, Sentence{"", b}).has_value()) {
            ++sample_pairs_accepted;
        }
    }
    expect(a, b, expected, name);
}

// Generated comparison (plan 4.1 step 3): many small random token lists,
// each edited a few times, checked against policy_reference. WHY a tiny
// alphabet: with only "a", "b", "c", repeated words and accidental swaps
// happen often, which is where banding mistakes would show up.
// A fixed seed makes every run test exactly the same cases.
static void generated_comparison() {
    const std::vector<std::string> alphabet = {"a", "b", "c"};
    std::mt19937 rng(20261115u);
    auto pick = [&rng](std::size_t limit) {
        return static_cast<std::size_t>(rng() % limit);
    };

    const int trials = 30000;
    int per_budget[3] = {0, 0, 0};
    int accepted = 0;
    int mismatches = 0;

    for (int t = 0; t < trials; ++t) {
        // Lengths 1..12 cover all three budgets: 0 (1-4), 1 (5-9), 2 (10+).
        std::vector<std::string> a;
        const std::size_t len = 1 + pick(12);
        for (std::size_t i = 0; i < len; ++i) {
            a.push_back(alphabet[pick(alphabet.size())]);
        }

        std::vector<std::string> b;
        if (pick(5) == 0) {
            // One trial in five: an unrelated list, to exercise rejections.
            const std::size_t len_b = 1 + pick(12);
            for (std::size_t i = 0; i < len_b; ++i) {
                b.push_back(alphabet[pick(alphabet.size())]);
            }
        } else {
            // Otherwise: a copy of a with 0 to 3 random edits.
            b = a;
            const std::size_t edits = pick(4);
            for (std::size_t e = 0; e < edits; ++e) {
                const std::size_t kind = pick(4);
                if (kind == 0) {  // insertion
                    b.insert(b.begin() + static_cast<long>(pick(b.size() + 1)),
                             alphabet[pick(alphabet.size())]);
                } else if (kind == 1 && b.size() > 1) {  // deletion
                    b.erase(b.begin() + static_cast<long>(pick(b.size())));
                } else if (kind == 2 && !b.empty()) {  // replacement
                    b[pick(b.size())] = alphabet[pick(alphabet.size())];
                } else if (kind == 3 && b.size() > 1) {  // adjacent swap
                    const std::size_t p = pick(b.size() - 1);
                    std::swap(b[p], b[p + 1]);
                }
            }
        }

        const std::optional<int> want = policy_reference(a, b);
        const std::optional<int> got = match_distance(Sentence{"", a}, Sentence{"", b});
        // The policy is symmetric, so swapping the arguments must not matter.
        const std::optional<int> got_flipped = match_distance(Sentence{"", b}, Sentence{"", a});

        ++per_budget[edit_budget(a.size(), b.size())];
        if (want.has_value()) {
            ++accepted;
        }
        if (got != want || got_flipped != want) {
            if (mismatches < 5) {  // show a few examples, not thousands
                std::cout << "  mismatch: a=";
                for (const auto& w : a) std::cout << w << ' ';
                std::cout << "| b=";
                for (const auto& w : b) std::cout << w << ' ';
                std::cout << "| want " << show(want) << ", got " << show(got)
                          << ", flipped " << show(got_flipped) << '\n';
            }
            ++mismatches;
        }
    }

    std::cout << "  generated: " << trials << " pairs (budget 0: " << per_budget[0]
              << ", budget 1: " << per_budget[1] << ", budget 2: " << per_budget[2]
              << "), accepted " << accepted << ", mismatches " << mismatches << '\n';
    check(mismatches == 0, "Generated pairs agree with the extended policy reference");
}

// Check exact affix cancellation independently of the policy, then
// compare the bounded production answer to the extended policy reference.
static void affix_exhaustive_comparison() {
    std::vector<std::vector<std::string>> words(1);
    for (unsigned len = 1; len <= 8; ++len) {
        for (unsigned mask = 0; mask < (1u << len); ++mask) {
            std::vector<std::string> w;
            for (unsigned i = 0; i < len; ++i)
                w.emplace_back((mask >> i) & 1u ? "a" : "b");
            words.push_back(std::move(w));
        }
    }
    std::size_t pairs = 0, cancellation_failures = 0, matcher_failures = 0;
    auto verify = [&](const std::vector<std::string>& a, const std::vector<std::string>& b) {
        const int full = osa_reference(a,b);
        std::size_t lo=0, ae=a.size(), be=b.size();
        while(lo<std::min(ae,be) && a[lo]==b[lo]) ++lo;
        while(ae>lo && be>lo && a[ae-1]==b[be-1]) { --ae; --be; }
        const std::vector<std::string> x(a.begin()+lo,a.begin()+ae);
        const std::vector<std::string> y(b.begin()+lo,b.begin()+be);
        cancellation_failures += full != osa_reference(x,y);
        const auto got = match_distance(Sentence{"",a}, Sentence{"",b});
        matcher_failures += policy_reference(a, b) != got;
        ++pairs;
    };
    for(const auto& a:words) for(const auto& b:words) verify(a,b);
    // Identical padding crosses original budget thresholds despite short cores.
    for(std::size_t i=0;i<63;++i) for(std::size_t j=0;j<63;++j) {
        for(unsigned pad=0;pad<3;++pad) {
            std::vector<std::string> a(pad==0?5:pad==1?0:4,"a"), b=a;
            a.insert(a.end(),words[i].begin(),words[i].end());
            b.insert(b.end(),words[j].begin(),words[j].end());
            const std::size_t tail=pad==0?0:pad==1?5:7;
            a.insert(a.end(),tail,"b"); b.insert(b.end(),tail,"b");
            verify(a,b);
        }
    }
    std::cout << "Affix exhaustive pairs=" << pairs << " cancellation_failures="
              << cancellation_failures << " matcher_failures=" << matcher_failures << '\n';
    check(cancellation_failures==0 && matcher_failures==0,"Affix exhaustive cancellation and bounded match");
}

static void affix_long_comparison() {
    std::mt19937 rng(580052u);
    const std::vector<std::string> alphabet={"alpha","beta","gamma","delta"};
    std::size_t mismatches=0;
    const unsigned trials=12000;
    for(unsigned trial=0;trial<trials;++trial) {
        std::vector<std::string> a(10+rng()%71);
        for(auto& w:a) w=alphabet[rng()%alphabet.size()];
        auto b=a;
        const auto edits=rng()%5;
        for(unsigned e=0;e<edits;++e) {
            auto pos=static_cast<std::size_t>(rng()%b.size());
            if(trial%3==0) pos=std::min<std::size_t>(rng()%3,b.size()-1);
            if(trial%3==1) pos=b.size()-1-std::min<std::size_t>(rng()%3,b.size()-1);
            switch(rng()%4) {
                case 0:b[pos]=alphabet[rng()%alphabet.size()];break;
                case 1:b.insert(b.begin()+pos,alphabet[rng()%alphabet.size()]);break;
                case 2:b.erase(b.begin()+pos);break;
                case 3:if(pos+1<b.size()) std::swap(b[pos],b[pos+1]);break;
            }
        }
        mismatches += match_distance(Sentence{"",a},Sentence{"",b}) != policy_reference(a,b);
        mismatches += match_distance(Sentence{"",b},Sentence{"",a}) != policy_reference(b,a);
    }
    std::cout << "Affix long pairs=" << 2*trials << " mismatches=" << mismatches << '\n';
    check(mismatches==0,"Long affixes, repeated tokens and endpoint edits agree with the extended policy reference");
}

int main() {
    // Plan 4.1: a sentence with zero tokens must be rejected at the verifier
    // boundary. This rule is already true for the placeholder and will stay
    // true for the real version, so it is a safe first test.
    {
        Sentence empty_a{"", {}};
        Sentence empty_b{"", {}};
        check(!match_distance(empty_a, empty_b).has_value(),
              "two empty sentences are rejected");
    }

    // --- Full-matrix reference: one test per edit type (plan 2.3 step 2) ---
    // Small handwritten cases, so each expected answer is obvious by eye.
    // Every edited case changes exactly one thing, so the answer must be 1.
    const std::vector<std::string> base = {"we", "read", "old", "books", "daily"};

    // Exact match: nothing to change, so zero edits.
    check(osa_reference(base, base) == 0, "reference: exact match = 0");

    // Insertion: "old" is missing from the first sentence.
    check(osa_reference({"we", "read", "books", "daily"}, base) == 1,
          "reference: one insertion = 1");

    // Deletion: the same pair the other way round; "old" must be removed.
    check(osa_reference(base, {"we", "read", "books", "daily"}) == 1,
          "reference: one deletion = 1");

    // Replacement: the plan's own example (the table shown before the code).
    check(osa_reference(base, {"we", "read", "new", "books", "daily"}) == 1,
          "reference: one replacement = 1");

    // Adjacent swap: "read old" becomes "old read". Plain Levenshtein would
    // say 2 here; OSA must say 1. This is the check that the swap rule works.
    check(osa_reference(base, {"we", "old", "read", "books", "daily"}) == 1,
          "reference: one adjacent swap = 1");

    // --- Production match_distance: the same five edits (5 words, k = 1) ---
    // WHY repeat them: the fast version must agree with the answer key on
    // the simplest cases before the bigger comparisons mean anything.
    expect(base, base, 0, "match: exact match");
    expect({"we", "read", "books", "daily", "now"}, {"we", "read", "old", "books", "daily", "now"},
           1, "match: one insertion");
    expect({"we", "read", "old", "books", "daily", "now"}, {"we", "read", "books", "daily", "now"},
           1, "match: one deletion");
    expect(base, {"we", "read", "new", "books", "daily"}, 1, "match: one replacement");
    expect(base, {"we", "old", "read", "books", "daily"}, 1, "match: one adjacent swap");

    // --- Budget boundaries (plan 4.1 step 3: lengths 4/5 and 9/10) ---
    // WHY: an off-by-one in the budget would change which pairs count, and
    // these are exactly the lengths where the budget changes.
    const std::vector<std::string> w4  = {"one", "two", "three", "four"};
    const std::vector<std::string> w5  = {"one", "two", "three", "four", "five"};
    const std::vector<std::string> w9  = {"one", "two", "three", "four", "five",
                                          "six", "seven", "eight", "nine"};
    const std::vector<std::string> w10 = {"one", "two", "three", "four", "five",
                                          "six", "seven", "eight", "nine", "ten"};

    expect(w4, w4, 0, "4 words: exact copy accepted (budget 0)");
    expect(w4, {"one", "two", "THREE", "four"}, std::nullopt,
           "4 words: one replacement rejected (budget 0)");
    expect(w4, w5, std::nullopt, "4 vs 5 words: shorter is 4, so budget 0 rejects the insertion");
    expect(w5, {"one", "two", "THREE", "four", "five"}, 1,
           "5 words: one replacement accepted (budget 1)");
    expect(w5, {"one", "TWO", "THREE", "four", "five"}, std::nullopt,
           "5 words: two replacements rejected (budget 1)");
    expect(w9, {"one", "TWO", "three", "four", "five", "six", "seven", "EIGHT", "nine"},
           std::nullopt, "9 words: two replacements rejected (budget 1)");
    expect(w9, w10, 1, "9 vs 10 words: one insertion accepted (budget 1)");
    expect(w10, {"one", "TWO", "three", "four", "five", "six", "seven", "EIGHT", "nine", "ten"},
           2, "10 words: two replacements accepted (budget 2)");
    expect(w10, {"ONE", "TWO", "three", "four", "five", "six", "seven", "EIGHT", "nine", "ten"},
           std::nullopt, "10 words: three replacements rejected (budget 2)");
    expect(w10, {"one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten",
                 "x", "y"},
           2, "10 vs 12 words: two insertions accepted (budget 2)");
    expect(w10, {"one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten",
                 "x", "y", "z"},
           std::nullopt, "10 vs 13 words: length gap 3 rejected before any table work");

    // --- Rejected and unusual inputs ---
    expect(w5, {}, std::nullopt, "one side empty is rejected");
    expect(w10, {"alpha", "beta", "gamma", "delta", "epsilon", "zeta", "eta", "theta",
                 "iota", "kappa"},
           std::nullopt, "10 unrelated words are rejected");

    // --- Repeated words (plan 4.1 step 3) ---
    // WHY: with repeated words the same word lines up in several places, so
    // a wrong band edge or a stale buffer value could give a too-small answer.
    expect({"a", "a", "a", "a", "a"}, {"a", "a", "a", "a", "a"}, 0, "repeated: five equal words");
    expect({"the", "the", "the", "cat", "sat", "down"}, {"the", "the", "cat", "sat", "down"}, 1,
           "repeated: one extra 'the' is one deletion");
    expect({"no", "no", "yes", "no", "no"}, {"no", "yes", "no", "no", "no"}, 1,
           "repeated: 'no yes' -> 'yes no' is one swap");
    expect({"a", "b", "a", "b", "a", "b"}, {"b", "a", "b", "a", "b", "a"}, std::nullopt,
           "repeated: 'a b a b a b' vs 'b a b a b a' is 2 edits, over budget 1");

    // --- Real pairs from data/1_STUDENTS_sample_set/expected_output.txt ---
    // WHY: these are the teacher's own planted copies, with the edits listed
    // next to each pair. The expected distance is the number of listed edits.
    expect_text(
        "Proper restrictions as to the power to levy taxes and to create debt also must be imposed.",
        "Proper restrictions as to the power to levy taxes and to create debt should be imposed.",
        2, "sample doc18: replaced should->must, inserted also");
    expect_text(
        "The report of the Civil Service Commission must receive the attention careful of the opponents as well as the friends of this reform.",
        "The report of the Civil Service Commission should receive the careful attention of the opponents as well as the friends of this reform.",
        2, "sample doc18: replaced should->must, swapped careful/attention");
    expect_text(
        "It is difficult, well-nigh impossible, for so large a body as the Congress to conduct the essential negotiations and investigations.",
        "It is very difficult, well-nigh impossible, for so large a body as the Congress to conduct the necessary negotiations and investigations.",
        2, "sample doc18: replaced necessary->essential, deleted very");
    expect_text(
        "With the possession of such a station the United States, neither we nor any other American nation need longer apprehend injury or offense from any transatlantic enemy.",
        "With the possession of such a station by the United States, neither we nor any other American nation need longer apprehend injury or offense from any transatlantic enemy.",
        1, "sample doc14: deleted by");
    expect_text(
        "The Supreme Court of the United States has decided the law to be within the legislative power of Congress and binding as a rule of action for all who reside within Territories.",
        "The Supreme Court of the United States has decided the law to be within the legislative power of Congress and binding as a rule of action for all who reside within the Territories.",
        1, "sample doc14: deleted the");
    expect_text(
        "Diplomatic intercourse with Colombia is again fully restored by arrival the of a minister from that nation to the United States.",
        "Diplomatic intercourse with Colombia is again fully restored by the arrival of a minister from that country to the United States.",
        2, "sample doc20: swapped the/arrival, replaced country->nation");
    expect_text(
        "The interests which are involved are of too significant a character to lead to the recommendation of any other than liberal a policy.",
        "The interests which are involved are of too important a character to lead to the recommendation of any other than a liberal policy.",
        2, "sample doc3: replaced important->significant, swapped a/liberal");
    expect_text(
        "It is called for by the events which have changed, and may be expected still further to change, the relative situation of our frontiers.",
        "It is called for by the events which have changed, and may be expected still further to change, the relative situation of our frontiers.",
        0, "sample doc4: exact copy");
    expect_text(
        "The whole matter of the currency would have been placed where by the Constitution it was designed to be placed-under the immediate supervision and control of Congress.",
        "The whole matter of the currency would have been placed where by the Constitution it was designed to be placed-under the immediate supervision and control of Congress.",
        0, "sample doc3: exact copy (hyphen splits placed-under)");
    // The remaining 8 exact pairs, so all 17 printed pairs are covered.
    // Text copied line-for-line from expected_output.txt by a script.
    expect_text(
        "The power of Congress over this subject should not be surrendered until we have satisfactory evidence that the people of the State to be created would exercise the exclusive power of the State over this subject in the same way.",
        "The power of Congress over this subject should not be surrendered until we have satisfactory evidence that the people of the State to be created would exercise the exclusive power of the State over this subject in the same way.",
        0, "sample doc18: exact copy (expected_output line 5)");
    expect_text(
        "This fault should not be committed in dealing with a subject that will before many years affect so vitally thousands of our people.",
        "This fault should not be committed in dealing with a subject that will before many years affect so vitally thousands of our people.",
        0, "sample doc18: exact copy (expected_output line 13)");
    expect_text(
        "Under these circumstances it becomes a question whether we shall not propose to Her Majesty's Government a suspension or discontinuance of the stipulations for maintaining a naval force for the suppression of that trade.",
        "Under these circumstances it becomes a question whether we shall not propose to Her Majesty's Government a suspension or discontinuance of the stipulations for maintaining a naval force for the suppression of that trade.",
        0, "sample doc14: exact copy (expected_output line 19)");
    expect_text(
        "It is my firm conviction that the issue of legal-tender paper money based wholly upon the authority and credit of the Government, except in extreme emergency, is without warrant in the Constitution and a violation of sound financial principles.",
        "It is my firm conviction that the issue of legal-tender paper money based wholly upon the authority and credit of the Government, except in extreme emergency, is without warrant in the Constitution and a violation of sound financial principles.",
        0, "sample doc14: exact copy (expected_output line 21)");
    expect_text(
        "I agree with them also that it is wise to leave the question of such absorption to this process of natural political gravitation.",
        "I agree with them also that it is wise to leave the question of such absorption to this process of natural political gravitation.",
        0, "sample doc14: exact copy (expected_output line 25)");
    expect_text(
        "This satisfactory situation between the two countries leads me to anticipate an expansion of our trade with Mexico and an increased contribution of capital and industry by our people to the development of the great resources of that country.",
        "This satisfactory situation between the two countries leads me to anticipate an expansion of our trade with Mexico and an increased contribution of capital and industry by our people to the development of the great resources of that country.",
        0, "sample doc20: exact copy (expected_output line 28)");
    expect_text(
        "This reduction is to be attributed mainly to the operation of the law passed June 17, 1878, changing the compensation of postmasters from a commission on the value of stamps sold to a commission on stamps canceled.",
        "This reduction is to be attributed mainly to the operation of the law passed June 17, 1878, changing the compensation of postmasters from a commission on the value of stamps sold to a commission on stamps canceled.",
        0, "sample doc20: exact copy (expected_output line 30)");
    expect_text(
        "If prosperity should attend the enterprise of its transportation across the Atlantic, its erection in a conspicuous position in the chief commercial city of the nation will soon be accomplished.",
        "If prosperity should attend the enterprise of its transportation across the Atlantic, its erection in a conspicuous position in the chief commercial city of the nation will soon be accomplished.",
        0, "sample doc20: exact copy (expected_output line 34)");
    std::cout << "  sample pairs accepted: " << sample_pairs_accepted << " of "
              << sample_pairs_tested << '\n';
    check(sample_pairs_tested == 17 && sample_pairs_accepted == 17,
          "all 17 printed pairs from expected_output.txt are accepted");
    // A false-positive check: two real sentences from different planted pairs
    // must not match each other.
    expect_text(
        "Proper restrictions as to the power to levy taxes and to create debt also must be imposed.",
        "The Supreme Court of the United States has decided the law to be within the legislative power of Congress and binding as a rule of action for all who reside within the Territories.",
        std::nullopt, "sample: unrelated real sentences are rejected");

    conditional_policy_examples();
    generated_comparison();
    affix_exhaustive_comparison();
    affix_long_comparison();

    std::cout << (failures == 0 ? "All checks passed" : "Some checks FAILED")
              << " (" << failures << " failure(s))\n";
    return failures == 0 ? 0 : 1;
}
