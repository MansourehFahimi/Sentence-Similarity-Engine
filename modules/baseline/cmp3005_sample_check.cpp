#include "cmp3005_contract.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <numeric>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace fs = std::filesystem;

namespace {

bool space(char ch) {
    return std::isspace(static_cast<unsigned char>(ch)) != 0;
}

bool upper(char ch) {
    return ch >= 'A' && ch <= 'Z';
}

std::string clean(std::string_view text) {
    std::string line;
    bool pending_space = false;
    for (const char ch : text) {
        if (space(ch)) {
            pending_space = !line.empty();
        } else {
            if (pending_space) {
                line += ' ';
            }
            line += ch;
            pending_space = false;
        }
    }
    return line;
}

std::vector<std::string> tokenize(std::string_view text) {
    std::vector<std::string> tokens;
    std::string token;
    for (const char ch : text) {
        if (upper(ch) || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) {
            token += upper(ch) ? static_cast<char>(ch - 'A' + 'a') : ch;
        } else if (!token.empty()) {
            tokens.push_back(token);
            token.clear();
        }
    }
    if (!token.empty()) {
        tokens.push_back(token);
    }
    return tokens;
}

bool title_or_initial(std::string_view text, std::size_t period) {
    const std::string_view titles[] = {
        "Mr", "Mrs", "Ms", "Dr", "Prof", "Gov", "Gen", "Capt",
        "Col", "Rev", "Hon", "Sen", "Rep", "St", "Jr", "Sr"
    };
    std::size_t start = period;
    while (start > 0) {
        const char ch = text[start - 1];
        if (!(upper(ch) || (ch >= 'a' && ch <= 'z') || ch == '.')) {
            break;
        }
        --start;
    }
    const auto word = text.substr(start, period - start);
    if (std::find(std::begin(titles), std::end(titles), word) != std::end(titles)) {
        return true;
    }
    if (word.size() % 2 == 0) {
        return false;
    }
    for (std::size_t i = 0; i < word.size(); ++i) {
        if (i % 2 == 0 ? !upper(word[i]) : word[i] != '.') {
            return false;
        }
    }
    return true;
}

Document read_document(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Cannot open " + path.string());
    }
    const std::string bytes{std::istreambuf_iterator<char>{input}, {}};
    std::string text;
    for (std::size_t i = bytes.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
         i < bytes.size(); ++i) {
        if (bytes[i] == '\r') {
            text += '\n';
            if (i + 1 < bytes.size() && bytes[i + 1] == '\n') {
                ++i;
            }
        } else {
            text += bytes[i];
        }
    }

    Document document{path.filename().string(), {}};
    std::size_t sentence_start = 0;
    const auto emit = [&](std::size_t end) {
        auto original = clean(std::string_view(text).substr(sentence_start, end - sentence_start));
        auto tokens = tokenize(original);
        if (!tokens.empty()) {
            document.sentences.push_back({std::move(original), std::move(tokens)});
        }
        sentence_start = end;
    };

    for (std::size_t i = 0; i < text.size();) {
        const auto terminal = [](char ch) { return ch == '.' || ch == '!' || ch == '?'; };
        if (!terminal(text[i])) {
            ++i;
            continue;
        }
        std::size_t end = i + 1;
        while (end < text.size() && terminal(text[end])) {
            ++end;
        }
        const auto punctuation_end = end;
        while (end < text.size()) {
            if (std::string_view("\"')]}").find(text[end]) != std::string_view::npos) {
                ++end;
            } else if (text.compare(end, 3, "\xE2\x80\x99") == 0 ||
                       text.compare(end, 3, "\xE2\x80\x9D") == 0) {
                end += 3;
            } else {
                break;
            }
        }
        if (end < text.size() && !space(text[end])) {
            i = end;
            continue;
        }
        if (text[i] == '.' && punctuation_end == i + 1 && end == punctuation_end &&
            title_or_initial(text, i)) {
            std::size_t next = end;
            int newlines = 0;
            while (next < text.size() && space(text[next])) {
                newlines += text[next++] == '\n';
            }
            if (next < text.size() && newlines < 2) {
                i = end;
                continue;
            }
        }
        emit(end);
        i = end;
    }
    emit(text.size());
    return document;
}

// A full-grid word-level OSA verifier for this standalone check.
std::optional<int> verify_sample(const Sentence& left, const Sentence& right) {
    const auto& a = left.tokens;
    const auto& b = right.tokens;
    const auto m = a.size();
    const auto n = b.size();
    const int budget = edit_budget(m, n);
    if (m == 0 || n == 0 || std::max(m, n) - std::min(m, n) >
                                static_cast<std::size_t>(budget)) {
        return std::nullopt;
    }
    std::vector<std::vector<int>> dp(m + 1, std::vector<int>(n + 1));
    std::iota(dp[0].begin(), dp[0].end(), 0);
    for (std::size_t i = 1; i <= m; ++i) {
        dp[i][0] = static_cast<int>(i);
        for (std::size_t j = 1; j <= n; ++j) {
            dp[i][j] = std::min({dp[i - 1][j] + 1, dp[i][j - 1] + 1,
                                dp[i - 1][j - 1] + (a[i - 1] != b[j - 1])});
            if (i >= 2 && j >= 2 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
                dp[i][j] = std::min(dp[i][j], dp[i - 2][j - 2] + 1);
            }
        }
    }
    return dp[m][n] <= budget ? std::optional<int>{dp[m][n]} : std::nullopt;
}

struct RunResult {
    Document reference;
    DocumentResult result;
};

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: cmp3005_sample_check PATH_TO_EXTRACTED_SAMPLE\n";
        return 2;
    }
    try {
        const fs::path sample(argv[1]);
        const auto main_doc = read_document(sample / "main_doc.txt");
        if (main_doc.sentences.empty()) {
            throw std::runtime_error("main_doc.txt has no usable sentences");
        }
        std::size_t calls = 0;
        const MatchDistance verify = [&](const Sentence& a, const Sentence& b) {
            ++calls;
            return verify_sample(a, b);
        };
        std::vector<RunResult> runs;
        for (const auto& entry : fs::directory_iterator(sample / "documents")) {
            if (entry.is_regular_file() && entry.path().extension() == ".txt") {
                auto doc = read_document(entry.path());
                auto result = search_brute_force(main_doc, doc, verify);
                runs.push_back({std::move(doc), std::move(result)});
            }
        }
        std::sort(runs.begin(), runs.end(), [](const auto& a, const auto& b) {
            if (a.result.matches.size() != b.result.matches.size()) {
                return a.result.matches.size() > b.result.matches.size();
            }
            return a.result.filename < b.result.filename;
        });

        std::cout << "Main sentences: " << main_doc.sentences.size()
                  << "\nReference files: " << runs.size() << "\nComparisons: " << calls << '\n';
        for (const auto& run : runs) {
            const double similarity = 100.0 * run.result.matches.size() / main_doc.sentences.size();
            std::cout << run.result.filename << '\t' << run.result.matches.size() << '\t'
                      << std::fixed << std::setprecision(1) << similarity << "%\n";
            for (const auto& match : run.result.matches) {
                std::cout << "MATCH\t" << run.result.filename << '\t' << match.main_index + 1
                          << '\t' << match.reference_index + 1 << '\t' << match.edits << '\t'
                          << main_doc.sentences.at(match.main_index).text << '\t'
                          << run.reference.sentences.at(match.reference_index).text << '\n';
            }
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
