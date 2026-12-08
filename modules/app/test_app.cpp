#include "app_input.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct TestDirectory {
    fs::path path = fs::temp_directory_path() /
        ("cmp3005 app test " + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));

    TestDirectory() {
        check(fs::create_directory(path), "Could not create the test directory");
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
    check(static_cast<bool>(out), "Could not write test input");
}

void expect_input_error(const fs::path& path, const char* expected_path) {
    try {
        app::load_inputs(path);
    } catch (const std::runtime_error& error) {
        check(std::string(error.what()).find(expected_path) != std::string::npos,
              "Input error should name the relevant file or directory");
        return;
    }
    throw std::runtime_error("Expected an input error");
}

void test_load_fixture() {
    const auto inputs = app::load_inputs(".");
    const auto main_sentences = app::parse_sentences(inputs.main_text);
    check(main_sentences.size() == 2 &&
              main_sentences[0].text == "The library opens at nine." &&
              main_sentences[1].text == "A red kite crossed the field.",
          "Read both main sentences with LF or CRLF line endings");
    check(inputs.references.size() == 1, "Expected one fixture reference");
    const auto reference_sentences = app::parse_sentences(inputs.references[0].text);
    check(inputs.references[0].filename == "document1.txt" &&
              reference_sentences.size() == 1 &&
              reference_sentences[0].text == "The library opens at nine.",
          "Read the reference filename and sentence with LF or CRLF line endings");
}

void test_discovery_and_reading() {
    const TestDirectory test_dir;
    const auto references = test_dir.path / "documents";
    fs::create_directories(references / "nested.txt");

    const std::string original = "\xef\xbb\xbf" "Main text.\r\nMore text.\r";
    write_file(test_dir.path / "main_doc.txt", original);
    check(app::load_inputs(test_dir.path).references.empty(),
          "A directory with no eligible references is allowed");

    const std::string large_reference(9001, 'x');
    write_file(references / "z last.txt", large_reference);
    write_file(references / "a first.txt", "");
    write_file(references / "ignore.md", "Ignore this extension.");
    write_file(references / "nested.txt" / "ignored.txt", "Ignore nested references.");

    const auto inputs = app::load_inputs(test_dir.path);
    check(inputs.main_text == original, "Preserve BOM and line endings for the parser");
    check(inputs.references.size() == 2, "Load only top-level regular .txt files");
    check(inputs.references[0].filename == "a first.txt" &&
              inputs.references[0].text.empty(),
          "Keep empty references and sort by filename");
    check(inputs.references[1].filename == "z last.txt" &&
              inputs.references[1].text == large_reference,
          "Read the entire reference across multiple buffers");

    write_file(references / "z last.txt", std::string(8192, 'y'));
    check(app::load_inputs(test_dir.path).references[1].text == std::string(8192, 'y'),
          "Read a file with an exact multiple of the buffer length");
}

void test_invalid_input() {
    const TestDirectory test_dir;
    const auto main_path = test_dir.path / "main_doc.txt";
    expect_input_error(test_dir.path, "main_doc.txt");

    fs::create_directory(main_path);
    expect_input_error(test_dir.path, "main_doc.txt");
    fs::remove(main_path);

    write_file(main_path, "");
    expect_input_error(test_dir.path, "main_doc.txt");

    write_file(main_path, "The library opens at nine.");
    expect_input_error(test_dir.path, "documents");
    write_file(test_dir.path / "documents", "");
    expect_input_error(test_dir.path, "documents");
}

struct RunResult {
    int status;
    std::string out;
    std::string err;
};

RunResult run(std::vector<std::string> arguments, const Search& baseline,
              const Search& indexed) {
    arguments.insert(arguments.begin(), "sentence_detector");
    std::vector<char*> argv;
    for (auto& argument : arguments) {
        argv.push_back(argument.data());
    }
    std::ostringstream out;
    std::ostringstream err;
    const int status = run_detector(static_cast<int>(argv.size()), argv.data(),
                                    baseline, indexed, out, err);
    return {status, out.str(), err.str()};
}

void test_parser() {
    const auto sentences = app::parse_sentences(
        "\xef\xbb\xbf" "  Dr. A. Smith measured 3.14 units.\r\nLast fragment  ");
    check(sentences.size() == 2, "Handle titles, initials, decimals and final fragments");
    check(sentences[0].text == "Dr. A. Smith measured 3.14 units." &&
              sentences[1].text == "Last fragment",
          "Keep original text and trim surrounding whitespace");
    check(sentences[0].tokens == std::vector<std::string>(
              {"dr", "a", "smith", "measured", "3", "14", "units"}),
          "Normalize ASCII tokens without losing their order");

    const auto punctuation = app::parse_sentences(
        "  He said \"Stop?!\"\rThen (go.)\n“Ready!”\t‘Yes?’ {Done!} [Okay.] Final  ");
    const std::vector<std::string> expected = {
        "He said \"Stop?!\"", "Then (go.)", "“Ready!”", "‘Yes?’",
        "{Done!}", "[Okay.]", "Final"
    };
    check(punctuation.size() == expected.size(), "Recognize quote and bracket closers");
    for (std::size_t index = 0; index < expected.size(); ++index) {
        check(punctuation[index].text == expected[index], "Preserve sentence closers");
    }

    check(app::parse_sentences("U.S. Army units arrived. Next.").size() == 2,
          "Keep dotted uppercase initials together");
    check(app::parse_sentences("Dr.\n \nNext words.").size() == 2,
          "A blank line overrides the title exception");
    check(app::parse_sentences("A.").size() == 1, "An initial at EOF is a sentence");
    check(app::parse_sentences("a. Next.").size() == 2, "Lowercase letters are not initials");
    check(app::parse_sentences("1A. Next. 1Dr. Last.").size() == 4,
          "An alphanumeric suffix is not a standalone initial or title");
    check(app::parse_sentences("Mr.) Next.").size() == 2,
          "A title with a closer uses the ordinary boundary rule");
    check(app::parse_sentences("word.next without whitespace").size() == 1,
          "A period inside a word is not a sentence boundary");
    check(app::parse_sentences("... !!! \t -- ' '").empty(), "Discard tokenless fragments");

    for (const auto& gap : {" ", "  ", "\t", "\n", "\r\n", "\f\v"}) {
        app::ParseTimings details;
        const auto folded = app::parse_sentences(
            std::string("  ALPHA,") + gap + "beta!  ", &details);
        check(folded.size() == 1 && folded[0].text == "ALPHA, beta!" &&
                  folded[0].tokens == std::vector<std::string>({"alpha", "beta"}),
              "Fast and folded display paths preserve the same text and tokens");
        check(details.split_ms >= 0 && details.tokenize_ms >= 0,
              "Optional parser timings are nonnegative");
    }
    std::string long_sentence;
    for (int word = 0; word < 2000; ++word) long_sentence += "Alphabet ";
    long_sentence.back() = '.';
    const auto long_result = app::parse_sentences(long_sentence);
    check(long_result.size() == 1 && long_result[0].text == long_sentence &&
              long_result[0].tokens.size() == 2000 &&
              long_result[0].tokens.back() == "alphabet",
          "A long unseen sentence retains its full display text and all tokens");

    const auto tokens = app::parse_sentences("Don't re-use X9 X9.\nMixed\t lines\rwork.");
    check(tokens.size() == 2 &&
              tokens[0].tokens == std::vector<std::string>({"don", "t", "re", "use", "x9", "x9"}) &&
              tokens[1].text == "Mixed lines work.",
          "Handle apostrophes, hyphens, repetitions and folded whitespace");

    const std::vector<std::string> titles = {
        "Mr", "Mrs", "Ms", "Dr", "Prof", "Gov", "Gen", "Capt", "Col",
        "Rev", "Hon", "Sen", "Rep", "St", "Jr", "Sr"
    };
    for (const auto& title : titles) {
        check(app::parse_sentences(title + ". Smith arrived.").size() == 1,
              "Recognize every title in the team contract");
    }
}

void test_street_and_saint_abbreviations() {
    for (const auto& separator : {" ", "\n", "\r\n"}) {
        const auto street = app::parse_sentences(
            std::string("They reached Main St.") + separator + "The shops opened early.");
        check(street.size() == 2 && street[0].text == "They reached Main St." &&
                  street[1].text == "The shops opened early.",
              "Split after street-ending St. before a new sentence");
    }
    const auto numbered = app::parse_sentences(
        "They reached 12th St. The shops opened early.");
    check(numbered.size() == 2, "Split after a numbered street before a new sentence");
    check(app::parse_sentences("They reached Main St. before it closed.").size() == 1,
          "Keep St. when the sentence continues");
    check(app::parse_sentences("He lived on Oak St. We visited later.").size() == 2,
          "Split after St. before a subject pronoun");

    const auto louis = app::parse_sentences(
        "From St. Louis the trade has been opened with mutual benefit by caravans. "
        "We cannot afford to experiment with this subject today.");
    check(louis.size() == 2 &&
              louis[0].text == "From St. Louis the trade has been opened with mutual benefit by caravans." &&
              louis[1].text == "We cannot afford to experiment with this subject today.",
          "Do not split St. Louis after a capitalized preceding word");
    check(app::parse_sentences("From St. Louis the trade grew.").size() == 1,
          "Keep the complete St. Louis sentence");
    check(app::parse_sentences("They reached Main St.\n\nThe shops opened early.").size() == 2,
          "A blank line overrides St. title suppression");
    check(app::parse_sentences("They reached Main St.").size() == 1,
          "St. at EOF completes the sentence");

    const auto saint = app::parse_sentences(
        "They visited St. Paul yesterday. The shops opened early.");
    check(saint.size() == 2 && saint[0].text == "They visited St. Paul yesterday." &&
              saint[0].tokens == std::vector<std::string>(
                  {"they", "visited", "st", "paul", "yesterday"}),
          "Keep St. Paul within its sentence and preserve its tokens");
    check(app::parse_sentences("St. Paul is a city.").size() == 1,
          "Keep a saint name at the beginning of a sentence");
    check(app::parse_sentences("The St. Paul cathedral opened early.").size() == 1,
          "Keep St. Paul after an article");
    for (const auto& text : {
        "They reached Main St. Birds gathered near the fountain.",
        "They reached Main St. Several buses arrived before noon.",
        "They reached Main St. Rain began before the workers returned.",
        "She lives beside Baker St. Visitors arrived before noon.",
        "They waited outside King St. Buses arrived before sunset.",
        "We walked along North Main St. Children played nearby.",
        "They stopped at 120 Oak St. Cars passed slowly.",
        "We crossed Main St. What happened next?"
    }) check(app::parse_sentences(text).size() == 2, "Contextual street ending");
    for (const auto& text : {
        "We arrived at St. James before noon.",
        "At St. Paul the choir performed.",
        "We met John St. Clair yesterday.",
        "We walked on Oak St. until noon.",
        "They went from St. Louis to Chicago.",
        "They reached John St. Clair by telephone.",
        "They walked near Main St. Station before lunch.",
        "We approached Mary St. John after the concert.",
        "We walked on Main St. East toward the market."
    }) check(app::parse_sentences(text).size() == 1, "Keep Saint names or street continuations");

}

void test_cli_fixture() {
    int baseline_calls = 0;
    int indexed_calls = 0;
    const auto one_match = [](const Document& main, const Document& reference) {
        check(main.sentences.size() == 2 && reference.sentences.size() == 1,
              "The CLI must pass parsed documents to search");
        check(main.sentences[0].tokens ==
                  std::vector<std::string>({"the", "library", "opens", "at", "nine"}),
              "Search must receive normalized tokens");
        return DocumentResult{reference.filename, {{0, 0, 0}}};
    };
    const Search baseline = [&](const Document& main, const Document& reference) {
        ++baseline_calls;
        return one_match(main, reference);
    };
    const Search indexed = [&](const Document& main, const Document& reference) {
        ++indexed_calls;
        return one_match(main, reference);
    };
    const std::string expected =
        "1) document1.txt   similarity 50.0%\n"
        "   \"The library opens at nine.\"\n"
        "   \"The library opens at nine.\"\n";
    const auto defaults = run({}, baseline, indexed);
    check(defaults.status == 0 && defaults.out == expected && defaults.err.empty() &&
              indexed_calls == 1 && baseline_calls == 0,
          "Default indexed mode must show the required 50.0% output");
    const auto explicit_baseline = run({"--mode", "baseline"}, baseline, indexed);
    check(explicit_baseline.status == 0 && explicit_baseline.out == expected &&
              baseline_calls == 1 && indexed_calls == 1,
          "Select baseline mode without changing output");
    const auto timings = run({"--mode", "indexed", "--timings"}, baseline, indexed);
    check(timings.status == 0 && timings.out == expected &&
              timings.err.find("parsing_ms=") == 0 &&
              timings.err.find(" read_ms=") != std::string::npos &&
              timings.err.find(" split_ms=") != std::string::npos &&
              timings.err.find(" tokenize_ms=") != std::string::npos &&
              timings.err.find(" search_ms=") != std::string::npos &&
              timings.err.find(" rendering_ms=") != std::string::npos,
          "Timings belong on stderr");
    const auto help = run({"--help", "--data-dir", "/missing-cmp3005-data"}, {}, {});
    check(help.status == 0 && help.out.find("Usage:") == 0 && help.err.empty(),
          "Help works without reading input files");
}

void test_cli_errors_and_empty_input() {
    const std::vector<std::vector<std::string>> invalid = {
        {"--unknown"}, {"--mode"}, {"--mode", "other"}, {"--data-dir"},
        {"--data-dir", ""}, {"unexpected"}, {"--data-dir", "/missing-cmp3005-data"}
    };
    for (const auto& arguments : invalid) {
        const auto result = run(arguments, {}, {});
        check(result.status != 0 && result.out.empty() && result.err.find("Error:") == 0,
              "Invalid arguments and input failures need a clear nonzero result");
    }
    const TestDirectory test_dir;
    fs::create_directory(test_dir.path / "documents");
    const std::vector<std::string> args = {"--data-dir", test_dir.path.u8string()};
    for (const auto& text : {"", "  \r\n\t", "... !!! --"}) {
        write_file(test_dir.path / "main_doc.txt", text);
        const auto result = run(args, {}, {});
        check(result.status != 0 && result.out.empty() &&
                  result.err.find("main_doc.txt") != std::string::npos,
              "Reject main documents with zero usable sentences");
    }
    write_file(test_dir.path / "main_doc.txt", "A usable sentence.");
    const auto no_references = run(args, {}, {});
    check(no_references.status == 0 && no_references.out.empty() &&
              no_references.err.empty(),
          "An empty reference directory produces no blocks or search calls");

    write_file(test_dir.path / "documents" / "empty.txt", "");
    const Search empty_search = [](const Document&, const Document& reference) {
        check(reference.sentences.empty(), "Parse an empty reference as zero sentences");
        return DocumentResult{reference.filename, {}};
    };
    const auto empty_reference = run(args, empty_search, empty_search);
    check(empty_reference.status == 0 &&
              empty_reference.out == "1) empty.txt   similarity 0.0%\n",
          "Print a zero-score block for an empty reference");
}

void test_ranking_and_pair_limit() {
    const TestDirectory test_dir;
    fs::create_directory(test_dir.path / "documents");
    std::string text;
    for (int index = 0; index < 7; ++index) {
        text += "Main sentence number " + std::to_string(index) +
                " contains enough separate words for edited examples.\n";
    }
    write_file(test_dir.path / "main_doc.txt", text);
    write_file(test_dir.path / "documents" / "z.txt", text);
    write_file(test_dir.path / "documents" / "a.txt", text);
    write_file(test_dir.path / "documents" / "zero.txt", "");
    std::vector<std::string> visited;
    const Search search = [&](const Document&, const Document& reference) {
        visited.push_back(reference.filename);
        DocumentResult result{reference.filename, {}};
        if (!reference.sentences.empty()) {
            const std::vector<int> edits = {2, 1, 0, 2, 1, 0, 2};
            for (std::size_t index = 0; index < edits.size(); ++index) {
                result.matches.push_back({index, index, edits[index]});
            }
        }
        return result;
    };
    const auto result = run({"--data-dir", test_dir.path.u8string()}, search, search);
    check(result.status == 0 && result.err.empty() &&
              visited == std::vector<std::string>({"a.txt", "z.txt", "zero.txt"}),
          "Load references in filename order");
    std::string expected;
    for (const auto& name : {"a.txt", "z.txt"}) {
        expected += name == std::string("a.txt") ? "1) " : "2) ";
        expected += std::string(name) + "   similarity 100.0%\n";
        for (const int index : {2, 5, 1, 4, 0}) {
            const std::string pair = "   \"Main sentence number " + std::to_string(index) +
                " contains enough separate words for edited examples.\"\n";
            expected += pair + pair;
        }
    }
    expected += "3) zero.txt   similarity 0.0%\n";
    check(result.out == expected, "Rank tied documents and display only five sorted pairs");
    visited.clear();
    check(run({"--data-dir", test_dir.path.u8string()}, search, search).out == expected,
          "Repeated runs must produce identical output");

    const Search bad_match = [](const Document&, const Document& reference) {
        return DocumentResult{reference.filename, {{99, 0, 0}}};
    };
    const auto bad = run({"--data-dir", test_dir.path.u8string()}, bad_match, bad_match);
    check(bad.status != 0 && bad.out.empty() &&
              bad.err.find("invalid or unordered matches") != std::string::npos,
          "Reject an invalid callback result before indexing sentences");
}

#ifndef _WIN32
// POSIX permission bits let the test create an unreadable regular file.
void test_unreadable_input() {
    const TestDirectory test_dir;
    fs::create_directory(test_dir.path / "documents");
    const auto main_path = test_dir.path / "main_doc.txt";
    const auto reference_path = test_dir.path / "documents" / "unreadable.txt";
    write_file(main_path, "The library opens at nine.");
    write_file(reference_path, "");

    fs::permissions(reference_path, fs::perms::none);
    std::ifstream probe(reference_path);
    const bool permissions_enforced = !probe;
    probe.close();
    if (permissions_enforced) {
        expect_input_error(test_dir.path, "unreadable.txt");
    }
    fs::permissions(reference_path, fs::perms::owner_read | fs::perms::owner_write);

    fs::permissions(main_path, fs::perms::none);
    if (permissions_enforced) {
        expect_input_error(test_dir.path, "main_doc.txt");
        std::cout << "Unreadable main and reference checks passed.\n";
    } else {
        std::cout << "Permission tests skipped because this process can read protected files.\n";
    }
    fs::permissions(main_path, fs::perms::owner_read | fs::perms::owner_write);
}
#endif

} // namespace

int main() {
    try {
        test_load_fixture();
        test_discovery_and_reading();
        test_invalid_input();
        test_parser();
        test_street_and_saint_abbreviations();
        test_cli_fixture();
        test_cli_errors_and_empty_input();
        test_ranking_and_pair_limit();
#ifndef _WIN32
        test_unreadable_input();
#endif
        std::cout << "Passed loader, parser, CLI, ranking, pair cap and error checks.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
