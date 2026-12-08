#pragma once

#include "cmp3005_contract.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace app {

struct ReferenceText {
    std::filesystem::path filename;
    std::string text;
};

struct InputFiles {
    std::string main_text;
    std::vector<ReferenceText> references;
};

// Keep raw input separate from the shared sentence representation.
InputFiles load_inputs(const std::filesystem::path& data_dir);
struct ParseTimings {
    double split_ms = 0;
    double tokenize_ms = 0;
};
std::vector<Sentence> parse_sentences(const std::string& raw_text,
                                      ParseTimings* timings = nullptr);

} // namespace app
