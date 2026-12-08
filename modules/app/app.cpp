#include "cmp3005_contract.hpp"
#include "app_input.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <locale>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace app {
namespace {

namespace fs = std::filesystem;

std::string read_text_file(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Cannot open " + path.string());
    }

    std::string text;
    std::array<char, 4096> buffer;
    while (file.read(buffer.data(), buffer.size())) {
        text.append(buffer.data(), buffer.size());
    }
    if (file.bad() || !file.eof()) {
        throw std::runtime_error("Cannot read " + path.string());
    }
    text.append(buffer.data(), static_cast<std::size_t>(file.gcount()));
    return text;
}

} // namespace

InputFiles load_inputs(const fs::path& data_dir) {
    const fs::path main_path = data_dir / "main_doc.txt";
    if (!fs::is_regular_file(main_path)) {
        throw std::runtime_error("Expected a regular input file: " + main_path.string());
    }

    InputFiles inputs;
    inputs.main_text = read_text_file(main_path);
    if (inputs.main_text.empty()) {
        throw std::runtime_error("Main document is empty: " + main_path.string());
    }

    const fs::path reference_dir = data_dir / "documents";
    std::vector<fs::path> filenames;
    for (const auto& entry : fs::directory_iterator(reference_dir)) {
        if (entry.path().extension() == ".txt" && entry.is_regular_file()) {
            filenames.push_back(entry.path().filename());
        }
    }
    std::sort(filenames.begin(), filenames.end());

    inputs.references.reserve(filenames.size());
    for (const auto& name : filenames) {
        inputs.references.push_back({name, read_text_file(reference_dir / name)});
    }
    return inputs;
}

} // namespace app

namespace {

using Clock = std::chrono::steady_clock;

struct Options {
    std::filesystem::path data_dir = ".";
    bool indexed = true;
    bool timings = false;
    bool help = false;
};

Options parse_options(int argc, char* argv[]) {
    Options options;
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "--help") {
            options.help = true;
        } else if (argument == "--timings") {
            options.timings = true;
        } else if (argument == "--data-dir" || argument == "--mode") {
            if (index + 1 == argc || std::string(argv[index + 1]).empty()) {
                throw std::runtime_error("Missing value for " + argument);
            }
            const std::string value = argv[++index];
            if (argument == "--data-dir") {
                options.data_dir = std::filesystem::u8path(value);
            } else if (value == "baseline" || value == "indexed") {
                options.indexed = value == "indexed";
            } else {
                throw std::runtime_error("Mode must be baseline or indexed");
            }
        } else {
            throw std::runtime_error("Unknown argument: " + argument);
        }
    }
    return options;
}

struct RankedResult {
    DocumentResult result;
    std::size_t reference_index;
};

void validate_result(const DocumentResult& result, const Document& main,
                     const Document& reference) {
    if (result.filename != reference.filename) {
        throw std::runtime_error("Search returned an incorrect reference filename");
    }
    std::optional<std::size_t> previous;
    for (const auto& match : result.matches) {
        if (match.main_index >= main.sentences.size() ||
            match.reference_index >= reference.sentences.size() || match.edits < 0 ||
            (previous && match.main_index <= *previous)) {
            throw std::runtime_error("Search returned invalid or unordered matches");
        }
        previous = match.main_index;
    }
}

void render_results(std::ostream& out, const Document& main,
                    const std::vector<Document>& references,
                    std::vector<RankedResult>& results) {
    std::sort(results.begin(), results.end(), [](const auto& left, const auto& right) {
        if (left.result.matches.size() != right.result.matches.size()) {
            return left.result.matches.size() > right.result.matches.size();
        }
        return left.result.filename < right.result.filename;
    });

    for (std::size_t index = 0; index < results.size(); ++index) {
        const auto& ranked = results[index];
        std::ostringstream block;
        block.imbue(std::locale::classic());
        const double percentage =
            100.0 * ranked.result.matches.size() / main.sentences.size();
        block << index + 1 << ") " << ranked.result.filename << "   similarity "
              << std::fixed << std::setprecision(1) << percentage << "%\n";

        auto pairs = ranked.result.matches;
        std::sort(pairs.begin(), pairs.end(), [](const Match& left, const Match& right) {
            return std::tie(left.edits, left.main_index, left.reference_index) <
                   std::tie(right.edits, right.main_index, right.reference_index);
        });
        const auto& reference = references[ranked.reference_index];
        const auto shown = std::min<std::size_t>(5, pairs.size());
        for (std::size_t pair = 0; pair < shown; ++pair) {
            block << "   \"" << main.sentences[pairs[pair].main_index].text << "\"\n"
                  << "   \"" << reference.sentences[pairs[pair].reference_index].text
                  << "\"\n";
        }
        out << block.str();
    }
    if (!out) {
        throw std::runtime_error("Cannot write detector output");
    }
}

double milliseconds(Clock::time_point start, Clock::time_point end) {
    return std::chrono::duration<double, std::milli>(end - start).count();
}

} // namespace

int run_detector(int argc, char* argv[], const Search& baseline, const Search& indexed,
                 std::ostream& out, std::ostream& err) {
    try {
        const auto options = parse_options(argc, argv);
        if (options.help) {
            out << "Usage: sentence_detector [--data-dir PATH] "
                   "[--mode baseline|indexed] [--timings] [--help]\n"
                   "Reads main_doc.txt and documents/*.txt without prompting.\n";
            return out ? 0 : 1;
        }

        const auto parse_start = Clock::now();
        const auto inputs = app::load_inputs(options.data_dir);
        const auto read_end = Clock::now();
        app::ParseTimings parse_timings;
        auto* details = options.timings ? &parse_timings : nullptr;
        const Document main{"main_doc.txt", app::parse_sentences(inputs.main_text, details)};
        if (main.sentences.empty()) {
            throw std::runtime_error("main_doc.txt has no usable sentences");
        }
        std::vector<Document> references;
        references.reserve(inputs.references.size());
        for (const auto& reference : inputs.references) {
            references.push_back(
                {reference.filename.u8string(), app::parse_sentences(reference.text, details)});
        }
        const auto parse_end = Clock::now();

        const Search& search = options.indexed ? indexed : baseline;
        std::vector<RankedResult> results;
        results.reserve(references.size());
        const auto search_start = Clock::now();
        for (std::size_t index = 0; index < references.size(); ++index) {
            auto result = search(main, references[index]);
            validate_result(result, main, references[index]);
            results.push_back({std::move(result), index});
        }
        const auto search_end = Clock::now();

        const auto render_start = Clock::now();
        render_results(out, main, references, results);
        const auto render_end = Clock::now();
        if (options.timings) {
            std::ostringstream timing;
            timing.imbue(std::locale::classic());
            timing << std::fixed << std::setprecision(3)
                   << "parsing_ms=" << milliseconds(parse_start, parse_end)
                   << " ms read_ms=" << milliseconds(parse_start, read_end)
                   << " ms split_ms=" << parse_timings.split_ms
                   << " ms tokenize_ms=" << parse_timings.tokenize_ms
                   << " ms search_ms=" << milliseconds(search_start, search_end)
                   << " ms rendering_ms=" << milliseconds(render_start, render_end) << " ms\n";
            err << timing.str();
            if (!err) {
                return 1;
            }
        }
        return 0;
    } catch (const std::exception& error) {
        err << "Error: " << error.what() << '\n';
        return 1;
    }
}
