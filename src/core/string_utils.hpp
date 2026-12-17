#pragma once

#include <algorithm>
#include <cctype>
#include <ctime>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace extdb4 {

inline std::string trim(std::string_view sv) {
    std::size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    std::size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

inline std::string to_lower(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

inline std::string to_upper(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
    });
    return out;
}

inline bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

inline std::vector<std::string> split(std::string_view sv, char delim) {
    std::vector<std::string> out;
    std::size_t pos = 0;
    while (true) {
        const std::size_t next = sv.find(delim, pos);
        if (next == std::string_view::npos) {
            out.emplace_back(sv.substr(pos));
            break;
        }
        out.emplace_back(sv.substr(pos, next - pos));
        pos = next + 1;
    }
    return out;
}

inline void replace_all(std::string& str, std::string_view from, std::string_view to) {
    if (from.empty()) return;
    std::size_t pos = 0;
    while ((pos = str.find(from, pos)) != std::string::npos) {
        str.replace(pos, from.size(), to);
        pos += to.size();
    }
}

inline std::string strip_characters(std::string_view input, std::string_view chars_to_strip, bool& modified) {
    modified = false;
    if (chars_to_strip.empty()) {
        return std::string(input);
    }
    std::string out;
    out.reserve(input.size());
    for (char c : input) {
        if (chars_to_strip.find(c) != std::string_view::npos) {
            modified = true;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

inline std::string number_to_ordinal(std::size_t number) {
    std::string suffix = "th";
    const std::size_t mod100 = number % 100;
    if (mod100 < 11 || mod100 > 13) {
        switch (number % 10) {
            case 1: suffix = "st"; break;
            case 2: suffix = "nd"; break;
            case 3: suffix = "rd"; break;
            default: break;
        }
    }
    return std::to_string(number) + suffix;
}

inline std::string random_alphanum(std::size_t length) {
    static constexpr char kChars[] =
        "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    if (length == 0) return {};
    if (length > 256) length = 256;

    thread_local std::mt19937_64 rng([] {
        std::random_device rd;
        std::seed_seq seq{rd(), rd(), rd(), rd()};
        return std::mt19937_64(seq);
    }());
    std::uniform_int_distribution<std::size_t> dist(0, sizeof(kChars) - 2);

    std::string out;
    out.reserve(length);
    for (std::size_t i = 0; i < length; ++i) {
        out.push_back(kChars[dist(rng)]);
    }
    return out;
}

inline std::tm safe_localtime(std::time_t t) {
    std::tm out{};
#ifdef _WIN32
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
    return out;
}

inline bool parse_bool_str(std::string_view sv, bool fallback = false) {
    const std::string t = to_lower(trim(sv));
    if (t == "1" || t == "true" || t == "yes" || t == "on") return true;
    if (t == "0" || t == "false" || t == "no" || t == "off") return false;
    return fallback;
}

// Formats a raw string as a safe SQF double-quoted string literal
inline std::string sqf_quote_string(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (char c : s) {
        if (c == '"') {
            out.push_back('"');
            out.push_back('"');
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
    return out;
}

} // namespace extdb4
