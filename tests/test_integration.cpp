#include "app_input.hpp"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace {

namespace fs = std::filesystem;

void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

bool same_matches(const DocumentResult& left, const DocumentResult& right) {
    if (left.filename != right.filename || left.matches.size() != right.matches.size()) {
        return false;
    }
    for (std::size_t index = 0; index < left.matches.size(); ++index) {
        const auto& a = left.matches[index];
        const auto& b = right.matches[index];
        if (a.main_index != b.main_index || a.reference_index != b.reference_index ||
            a.edits != b.edits) {
            return false;
        }
    }
    return true;
}

DocumentResult compare_modes(const Document& main, const Document& reference) {
    const MatchDistance verify = match_distance;
    const auto baseline = search_brute_force(main, reference, verify);
    const auto indexed = search_indexed(main, reference, verify);
    check(same_matches(baseline, indexed), "Full match tuples differ for " + reference.filename);
    return baseline;
}

void test_baseline_visits() {
    const Document main{"main_doc.txt", app::parse_sentences("First sentence. Second sentence.")};
    const Document reference{"reference.txt", app::parse_sentences("First. Second. Third.")};
    std::size_t calls = 0;
    const MatchDistance verify = [&calls](const Sentence&, const Sentence&) {
        const auto pair = calls++;
        return std::optional<int>{pair % 3 == 0 ? 1 : 0};
    };
    const auto result = search_brute_force(main, reference, verify);
    check(calls == 6 && result.matches.size() == 2,
          "Baseline must visit all six pairs after an early match");
    check(result.matches[0].reference_index == 1 && result.matches[1].reference_index == 1,
          "A later exact match wins and equal distances choose the earlier reference");
}

void test_budget_boundaries() {
    for (const std::size_t length : {4, 5, 9, 10}) {
        Sentence original;
        for (std::size_t index = 0; index < length; ++index) {
            original.tokens.push_back("token" + std::to_string(index));
        }
        const Document main{"main_doc.txt", {original, original}};
        std::vector<Sentence> variants = {original};
        Sentence changed = original;
        changed.tokens[0] = "replacement";
        variants.push_back(changed);
        changed = original;
        changed.tokens.insert(changed.tokens.begin(), "inserted");
        variants.push_back(changed);
        changed = original;
        changed.tokens.pop_back();
        variants.push_back(changed);
        changed = original;
        std::swap(changed.tokens[0], changed.tokens[1]);
        variants.push_back(changed);
        changed = original;
        changed.tokens[0] = "replacement";
        changed.tokens[1] = "another";
        variants.push_back(changed);
        changed.tokens.assign(length, "unrelated");
        variants.push_back(changed);

        for (std::size_t index = 0; index < variants.size(); ++index) {
            const Document reference{"variant.txt", {variants[index], variants[index]}};
            const auto result = compare_modes(main, reference);
            const auto distance = match_distance(original, variants[index]);
            check(result.matches.size() == (distance ? 2 : 0),
                  "Duplicate main positions must be counted separately");
            for (const auto& match : result.matches) {
                check(match.reference_index == 0 && match.edits == *distance,
                      "Duplicate references use the earliest position and production distance");
            }
        }
    }
}

struct TestDirectory {
    fs::path path = fs::temp_directory_path() /
        ("cmp3005 integration " + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    TestDirectory() {
        check(fs::create_directory(path), "Cannot create the integration directory");
        fs::create_directory(path / "documents");
    }
    ~TestDirectory() {
        std::error_code error;
        fs::remove_all(path, error);
    }
};

void write_file(const fs::path& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary);
    out << text;
    out.close();
    check(static_cast<bool>(out), "Cannot write integration fixture");
}

std::string run_cli(const fs::path& directory, const std::string& mode) {
    std::vector<std::string> args = {
        "sentence_detector", "--data-dir", directory.u8string(), "--mode", mode
    };
    std::vector<char*> argv;
    for (auto& argument : args) {
        argv.push_back(argument.data());
    }
    const MatchDistance verify = match_distance;
    const Search baseline = [&verify](const Document& main, const Document& reference) {
        return search_brute_force(main, reference, verify);
    };
    const Search indexed = [&verify](const Document& main, const Document& reference) {
        return search_indexed(main, reference, verify);
    };
    std::ostringstream out;
    std::ostringstream err;
    check(run_detector(static_cast<int>(argv.size()), argv.data(), baseline, indexed, out, err) == 0,
          "Integrated CLI failed: " + err.str());
    check(err.str().empty(), "Ordinary execution should leave stderr empty");
    return out.str();
}

void test_conditional_matching_policy() {
    const TestDirectory fixture;
    write_file(fixture.path / "main_doc.txt",
               "Our university council will consider important legislative changes next week.");
    write_file(fixture.path / "documents" / "positive.txt",
               "Our university council will consider legislative indeed important changes next week.");
    write_file(fixture.path / "documents" / "negative.txt",
               "Our university council will consider legislative indeed unrelated changes next week.");
    const auto baseline = run_cli(fixture.path, "baseline");
    check(baseline == run_cli(fixture.path, "indexed"),
          "Baseline and indexed results must agree on the conditional matching policy");
    check(baseline.find("1) positive.txt   similarity 100.0%\n") == 0,
          "Accept the reversed pair with an intervening insertion");
    check(baseline.find("2) negative.txt   similarity 0.0%\n") != std::string::npos,
          "Reject the near miss with an unrelated endpoint");
}

void test_held_out_fixture() {
    const TestDirectory fixture;
    const std::string main_text =
        "We read old books daily.\n"
        "Quiet birds fly above blue rivers today.\n"
        "Careful students build reliable systems with clear documented steps every day.\n"
        "Tiny red fox.\n"
        "We read old books daily.\n";
    const std::string reference_text =
        "We read new books daily.\n"
        "We read old books daily.\n"
        "Quiet birds fly above green rivers today.\n"
        "Careful students build reliable systems with clear documented notes every week.\n"
        "Tiny blue fox.\n";
    write_file(fixture.path / "main_doc.txt", main_text);
    write_file(fixture.path / "documents" / "positive.txt", reference_text);
    write_file(fixture.path / "documents" / "negative.txt", "Books daily read we old.");
    write_file(fixture.path / "documents" / "empty.txt", "");
    const Document main{"main_doc.txt", app::parse_sentences(main_text)};
    const Document reference{"positive.txt", app::parse_sentences(reference_text)};
    const DocumentResult expected{"positive.txt", {{0, 1, 0}, {1, 2, 1}, {2, 3, 2}, {4, 1, 0}}};
    check(same_matches(compare_modes(main, reference), expected),
          "Held-out exact, edited, duplicate and short-negative labels must match");
    check(compare_modes(main, {"negative.txt", app::parse_sentences("Books daily read we old.")})
              .matches.empty(), "Reject shuffled tokens outside the edit budget");
    check(compare_modes(main, {"empty.txt", {}}).matches.empty(), "Empty reference must score zero");
    const auto baseline = run_cli(fixture.path, "baseline");
    check(baseline == run_cli(fixture.path, "indexed"), "Integrated console outputs differ");
    check(baseline.find("1) positive.txt   similarity 80.0%\n") == 0,
          "Rank documents using all main positions");
    check(baseline.find("2) empty.txt   similarity 0.0%\n") != std::string::npos &&
              baseline.find("3) negative.txt   similarity 0.0%\n") != std::string::npos,
          "Retain zero-score documents in filename order");
    std::cout << "Held-out synthetic labels: 0 false positives, 0 false negatives.\n";

    const std::string repeated_text =
        "We read old books daily. We read old books daily. We read old books daily. "
        "We read old books daily. We read old books daily. We read old books daily. "
        "We read old books daily.";
    const Document repeated_main{"main_doc.txt", app::parse_sentences(repeated_text)};
    check(compare_modes(repeated_main, reference).matches.size() == 7,
          "Compare full internal matches beyond the five displayed pairs");
    write_file(fixture.path / "main_doc.txt", repeated_text);
    const auto capped = run_cli(fixture.path, "baseline");
    check(capped == run_cli(fixture.path, "indexed") &&
              std::count(capped.begin(), capped.end(), '\n') == 13,
          "Print five pairs while retaining all seven internal main positions");
}

std::vector<std::string> oracle_tokens(const std::string& text) {
    std::vector<std::string> tokens;
    for (const auto& sentence : app::parse_sentences(text)) {
        tokens.insert(tokens.end(), sentence.tokens.begin(), sentence.tokens.end());
    }
    return tokens;
}

void test_sample(const fs::path& directory) {
    const auto inputs = app::load_inputs(directory);
    const Document main{"main_doc.txt", app::parse_sentences(inputs.main_text)};
    check(main.sentences.size() == 30 && inputs.references.size() == 20,
          "Official sample must have 30 main sentences and 20 references");
    const std::map<std::string, std::size_t> positives = {
        {"document18.txt", 8}, {"document14.txt", 5}, {"document20.txt", 4},
        {"document3.txt", 2}, {"document4.txt", 1}
    };
    std::map<std::string, Document> references;
    std::map<std::string, DocumentResult> results;
    std::size_t exact_matches = 0;
    std::size_t edited_matches = 0;
    for (const auto& raw : inputs.references) {
        const auto name = raw.filename.u8string();
        Document reference{name, app::parse_sentences(raw.text)};
        auto result = compare_modes(main, reference);
        const auto expected = positives.find(name);
        const auto count = expected == positives.end() ? 0 : expected->second;
        check(result.matches.size() == count, "Incorrect official sample count for " + name);
        for (const auto& match : result.matches) {
            if (match.edits == 0) {
                ++exact_matches;
            } else {
                ++edited_matches;
            }
        }
        references.emplace(name, std::move(reference));
        results.emplace(name, std::move(result));
    }
    for (const auto& positive : positives) {
        check(results.count(positive.first) == 1, "A positive sample document is missing");
    }
    check(exact_matches == 13 && edited_matches == 7,
          "Expected 13 exact and seven edited official sample matches");

    std::ifstream oracle(directory / "expected_output.txt");
    check(static_cast<bool>(oracle), "Sample oracle expected_output.txt is missing");
    std::string current_document;
    std::string pending_main;
    std::size_t checked_pairs = 0;
    for (std::string line; std::getline(oracle, line);) {
        const auto extension = line.find(".txt");
        if (extension != std::string::npos) {
            auto start = extension;
            while (start > 0 && (std::isalnum(static_cast<unsigned char>(line[start - 1])) ||
                                line[start - 1] == '_')) {
                --start;
            }
            const auto name = line.substr(start, extension + 4 - start);
            if (references.count(name)) {
                current_document = name;
                pending_main.clear();
            }
        }
        const auto first_quote = line.find('"');
        const auto annotation = line.find("[edited:");
        const auto last_quote = line.rfind('"', annotation);
        if (current_document.empty() || first_quote == std::string::npos ||
            last_quote == first_quote) {
            continue;
        }
        const auto sentence = line.substr(first_quote + 1, last_quote - first_quote - 1);
        if (pending_main.empty()) {
            pending_main = sentence;
            continue;
        }
        const auto main_tokens = oracle_tokens(pending_main);
        const auto reference_tokens = oracle_tokens(sentence);
        const auto& reference = references.at(current_document);
        bool found = false;
        for (const auto& match : results.at(current_document).matches) {
            found = found ||
                (main.sentences[match.main_index].tokens == main_tokens &&
                 reference.sentences[match.reference_index].tokens == reference_tokens);
        }
        check(found, "A printed oracle pair is missing from " + current_document);
        ++checked_pairs;
        pending_main.clear();
    }
    check(checked_pairs == 17 && pending_main.empty(), "Expected all 17 printed oracle pairs");
    check(run_cli(directory, "baseline") == run_cli(directory, "indexed"),
          "Official sample console outputs differ");
    std::cout << "Official sample counts and 17 oracle pairs passed.\n";
    for (const auto& match : results.at("document18.txt").matches) {
        std::cout << "document18 match " << match.main_index + 1 << "/"
                  << match.reference_index + 1 << ": "
                  << main.sentences[match.main_index].text << "\n";
    }
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        if (argc == 2) {
            test_sample(fs::u8path(argv[1]));
        } else {
            test_baseline_visits();
            test_budget_boundaries();
            test_held_out_fixture();
            test_conditional_matching_policy();
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
