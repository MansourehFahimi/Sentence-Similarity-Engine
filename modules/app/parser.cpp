#include "app_input.hpp"

#include <array>
#include <chrono>
#include <string_view>
#include <utility>

namespace app {
namespace {

constexpr auto character_classes() {
    std::array<unsigned char, 256> classes{};
    for (unsigned int c = 0; c < 256; ++c) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) classes[c] |= 1;
        if (c >= '0' && c <= '9') classes[c] |= 2;
        if (c == '.' || c == '!' || c == '?') classes[c] |= 8;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
            c == '\f' || c == '\v') classes[c] |= 4;
    }
    return classes;
}
constexpr auto kClasses = character_classes();

bool is_space(char c) { return (kClasses[static_cast<unsigned char>(c)] & 4) != 0; }
bool is_letter(char c) { return (kClasses[static_cast<unsigned char>(c)] & 1) != 0; }
bool is_digit(char c) { return (kClasses[static_cast<unsigned char>(c)] & 2) != 0; }
bool is_word(char c) { return (kClasses[static_cast<unsigned char>(c)] & 3) != 0; }

char lowercase(char character) {
    return character >= 'A' && character <= 'Z' ? character + ('a' - 'A') : character;
}

bool is_terminator(char character) {
    return character == '.' || character == '!' || character == '?';
}

std::string normalize_input(std::string_view raw) {
    std::size_t index = 0;
    if (raw.size() >= 3 && raw[0] == '\xef' && raw[1] == '\xbb' && raw[2] == '\xbf') {
        index = 3;
    }
    std::string text;
    text.reserve(raw.size());
    for (; index < raw.size(); ++index) {
        if (raw[index] == '\r') {
            text += '\n';
            if (index + 1 < raw.size() && raw[index + 1] == '\n') {
                ++index;
            }
        } else {
            text += raw[index];
        }
    }
    return text;
}

std::size_t closer_length(std::string_view text, std::size_t index) {
    const char character = text[index];
    if (character == '\'' || character == '"' || character == ')' ||
        character == ']' || character == '}') {
        return 1;
    }
    if (index + 2 < text.size() && character == '\xe2' &&
        text[index + 1] == '\x80' &&
        (text[index + 2] == '\x99' || text[index + 2] == '\x9d')) {
        return 3;
    }
    return 0;
}

// Inspect only St. boundaries; leave the common punctuation path unchanged.
bool starts_sentence_after_st(std::string_view text, std::size_t st_start,
                              std::size_t following) {
    if (following >= text.size() || text[following] < 'A' || text[following] > 'Z')
        return false;
    // A proper name or street suffix followed by a prepositional phrase is
    // ambiguous; conservatively keep it within the current sentence.
    // This is not a whitelist of possible sentence starters.
    std::size_t next = following;
    while (next < text.size() && is_word(text[next])) ++next;
    if (next < text.size() && is_space(text[next])) {
        while (next < text.size() && is_space(text[next])) ++next;
        const std::size_t begin = next;
        while (next < text.size() && is_letter(text[next])) ++next;
        const auto second = text.substr(begin, next - begin);
        constexpr std::array<std::string_view, 18> continuations = {
            "after", "at", "before", "beside", "by", "during", "for", "from",
            "in", "near", "of", "on", "through", "to", "toward", "towards",
            "until", "with"
        };
        for (const auto cue : continuations)
            if (second == cue) return false;
    }
    // A capitalized/numbered street name precedes St.; a Saint name follows it.
    // Require a location/movement cue before up to four street-name components.
    constexpr std::array<std::string_view, 25> cues = {
        "at", "on", "along", "near", "beside", "outside", "onto", "off",
        "from", "across", "down", "up", "past", "by", "around", "reached",
        "crossed", "entered", "left", "followed", "approached", "towards",
        "toward", "through", "into"
    };
    auto is_cue = [&](std::string_view word) {
        for (auto cue : cues) {
            if (word.size() != cue.size()) continue;
            bool same = true;
            for (std::size_t i = 0; i < word.size(); ++i)
                same = same && lowercase(word[i]) == cue[i];
            if (same) return true;
        }
        return false;
    };
    std::size_t cursor = st_start;
    bool have_name = false;
    for (unsigned component = 0; component <= 4; ++component) {
        const std::size_t gap_end = cursor;
        while (cursor > 0 && is_space(text[cursor - 1])) --cursor;
        if (cursor == gap_end || cursor == 0) return false;
        const std::size_t end = cursor;
        while (cursor > 0 && is_word(text[cursor - 1])) --cursor;
        if (cursor == end) return false;
        auto word = text.substr(cursor, end - cursor);
        if (is_cue(word)) return have_name;
        if (component == 4) return false;
        const char first = word.front();
        if (!(is_digit(first) || (first >= 'A' && first <= 'Z'))) return false;
        have_name = true;
    }
    return false;
}

bool suppress_period(std::string_view text, std::size_t period) {
    std::size_t following = period + 1;
    std::size_t newlines = 0;
    while (following < text.size() && is_space(text[following])) {
        newlines += text[following] == '\n';
        ++following;
    }
    if (following == text.size() || newlines >= 2) {
        return false;
    }

    std::size_t start = period;
    while (start > 0 && (is_letter(text[start - 1]) || is_digit(text[start - 1]) ||
                        text[start - 1] == '.')) {
        --start;
    }
    const std::string_view word(text.data() + start, period - start);
    constexpr std::array<std::string_view, 16> titles = {
        "mr", "mrs", "ms", "dr", "prof", "gov", "gen", "capt", "col",
        "rev", "hon", "sen", "rep", "st", "jr", "sr"
    };
    for (const auto title : titles) {
        if (word.size() != title.size()) {
            continue;
        }
        bool same = true;
        for (std::size_t index = 0; index < word.size(); ++index) {
            same = same && lowercase(word[index]) == title[index];
        }
        if (same) {
            // Disambiguate Street versus Saint only for St.
            return title != "st" || !starts_sentence_after_st(text, start, following);
        }
    }
    if (word.empty() || word.size() % 2 == 0) {
        return false;
    }
    for (std::size_t index = 0; index < word.size(); ++index) {
        if (index % 2 == 0) {
            if (word[index] < 'A' || word[index] > 'Z') {
                return false;
            }
        } else if (word[index] != '.') {
            return false;
        }
    }
    return true;
}

void append_sentence(std::vector<Sentence>& sentences, std::string_view text,
                     std::size_t start, std::size_t end, std::size_t token_count) {
    while (start < end && is_space(text[start])) ++start;
    while (end > start && is_space(text[end - 1])) --end;
    Sentence sentence;
    sentence.tokens.reserve(token_count);
    bool fold_whitespace = false;
    std::size_t index = start;
    while (index < end) {
        const char character = text[index];
        if (is_word(character)) {
            const std::size_t run_start = index;
            do {
                ++index;
            } while (index < end && is_word(text[index]));
            auto& token = sentence.tokens.emplace_back(text.data() + run_start,
                                                       index - run_start);
            for (auto& letter : token) letter = lowercase(letter);
        } else {
            if (is_space(character)) {
                const auto whitespace_start = index;
                do { ++index; } while (index < end && is_space(text[index]));
                if (index - whitespace_start != 1 || character != ' ')
                    fold_whitespace = true;
            } else {
                do { ++index; } while (index < end && !is_space(text[index]) &&
                                        !is_word(text[index]));
            }
        }
    }
    if (sentence.tokens.empty()) return;

    // Ordinary text already has single ASCII spaces. Copy that span once,
    // rather than appending each token, punctuation run and space separately.
    if (!fold_whitespace) {
        sentence.text.assign(text.data() + start, end - start);
    } else {
        sentence.text.reserve(end - start);
        bool pending_space = false;
        for (std::size_t position = start; position < end; ++position) {
            if (is_space(text[position])) {
                pending_space = true;
            } else {
                if (pending_space) sentence.text += ' ';
                pending_space = false;
                sentence.text += text[position];
            }
        }
    }
    sentences.push_back(std::move(sentence));
}

} // namespace

std::vector<Sentence> parse_sentences(const std::string& raw_text, ParseTimings* timings) {
    using Clock = std::chrono::steady_clock;
    const auto split_start = timings ? Clock::now() : Clock::time_point{};
    bool needs_normalization = raw_text.size() >= 3 && raw_text[0] == '\xef' &&
                               raw_text[1] == '\xbb' && raw_text[2] == '\xbf';
    for (const char character : raw_text) {
        if (character == '\r') {
            needs_normalization = true;
            break;
        }
    }
    std::string normalized;
    std::string_view text(raw_text);
    if (needs_normalization) {
        normalized = normalize_input(raw_text);
        text = normalized;
    }
    struct Span { std::size_t start, end, tokens; };
    std::vector<Span> spans;
    std::size_t token_count = 0;
    std::size_t start = 0;
    std::size_t index = 0;
    while (index < text.size()) {
        const auto flags = kClasses[static_cast<unsigned char>(text[index])];
        if ((flags & 3) && (index == start || !is_word(text[index - 1])))
            ++token_count;
        if (!(flags & 8)) {
            ++index;
            continue;
        }
        const std::size_t punctuation_start = index;
        while (index < text.size() && is_terminator(text[index])) {
            ++index;
        }
        const std::size_t punctuation_end = index;
        while (index < text.size()) {
            const auto length = closer_length(text, index);
            if (length == 0) {
                break;
            }
            index += length;
        }
        if (index < text.size() && !is_space(text[index])) {
            continue;
        }
        if (text[punctuation_start] == '.' &&
            punctuation_end == punctuation_start + 1 && index == punctuation_end &&
            suppress_period(text, punctuation_start)) {
            continue;
        }
        spans.push_back({start, index, token_count});
        token_count = 0;
        start = index;
    }
    spans.push_back({start, text.size(), token_count});
    const auto split_end = timings ? Clock::now() : Clock::time_point{};
    std::vector<Sentence> sentences;
    sentences.reserve(spans.size());
    for (const auto& span : spans) {
        append_sentence(sentences, text, span.start, span.end, span.tokens);
    }
    if (timings) {
        timings->split_ms += std::chrono::duration<double, std::milli>(
            split_end - split_start).count();
        timings->tokenize_ms += std::chrono::duration<double, std::milli>(
            Clock::now() - split_end).count();
    }
    return sentences;
}

} // namespace app
