#pragma once

#include "core/string_utils.hpp"

#include <charconv>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace extdb4 {

// Native INI parser with deterministic section order and case-insensitive key lookup.
// Avoids Boost property_tree dot-delimiter bugs and supports multi-line continuations.
class IniFile {
public:
    struct Section {
        std::string name;
        std::vector<std::pair<std::string, std::string>> entries;

        std::optional<std::string> get(std::string_view key) const {
            for (const auto& kv : entries) {
                if (iequals(kv.first, key)) {
                    return kv.second;
                }
            }
            return std::nullopt;
        }

        std::string get_string(std::string_view key, std::string fallback = {}) const {
            auto v = get(key);
            return v ? *v : std::move(fallback);
        }

        int get_int(std::string_view key, int fallback = 0) const {
            auto v = get(key);
            if (!v) return fallback;
            const std::string t = trim(*v);
            int out = fallback;
            const auto [ptr, ec] = std::from_chars(t.data(), t.data() + t.size(), out);
            return (ec == std::errc{} && ptr == t.data() + t.size()) ? out : fallback;
        }

        unsigned int get_uint(std::string_view key, unsigned int fallback = 0) const {
            auto v = get(key);
            if (!v) return fallback;
            const std::string t = trim(*v);
            unsigned int out = fallback;
            const auto [ptr, ec] = std::from_chars(t.data(), t.data() + t.size(), out);
            return (ec == std::errc{} && ptr == t.data() + t.size()) ? out : fallback;
        }

        bool get_bool(std::string_view key, bool fallback = false) const {
            auto v = get(key);
            return v ? parse_bool_str(*v, fallback) : fallback;
        }
    };

    bool load_file(const std::string& path, std::string& error_out) {
        std::ifstream file(path);
        if (!file.is_open()) {
            error_out = "Unable to open INI file: " + path;
            return false;
        }
        std::string content((std::istreambuf_iterator<char>(file)),
                            std::istreambuf_iterator<char>());
        return parse(content, error_out);
    }

    bool parse(std::string_view content, std::string& error_out) {
        sections_.clear();
        Section* current = nullptr;

        // Strip UTF-8 BOM if present
        if (content.size() >= 3 &&
            static_cast<unsigned char>(content[0]) == 0xEF &&
            static_cast<unsigned char>(content[1]) == 0xBB &&
            static_cast<unsigned char>(content[2]) == 0xBF) {
            content.remove_prefix(3);
        }

        std::size_t line_no = 0;
        std::size_t pos = 0;
        while (pos <= content.size()) {
            ++line_no;
            std::size_t eol = content.find('\n', pos);
            std::string_view raw_line = (eol == std::string_view::npos)
                ? content.substr(pos)
                : content.substr(pos, eol - pos);
            if (!raw_line.empty() && raw_line.back() == '\r') {
                raw_line.remove_suffix(1);
            }

            const std::string line = trim(raw_line);
            const bool is_indented = !raw_line.empty() && (raw_line[0] == ' ' || raw_line[0] == '\t');
            if (line.empty() || line[0] == ';' || line[0] == '#') {
                // Skip blank lines and comments
            } else if (line.front() == '[') {
                const std::size_t close = line.find(']');
                if (close == std::string::npos) {
                    error_out = "Unclosed section header on line " + std::to_string(line_no);
                    return false;
                }
                const std::string sec_name = trim(std::string_view(line).substr(1, close - 1));
                if (sec_name.empty()) {
                    error_out = "Empty section name on line " + std::to_string(line_no);
                    return false;
                }
                current = find_or_create_section(sec_name);
            } else if (is_indented && current && !current->entries.empty()) {
                // Indented continuation of previous entry value (even if continuation contains '=')
                current->entries.back().second.push_back(' ');
                current->entries.back().second += line;
            } else {
                const std::size_t eq = line.find('=');
                if (eq == std::string::npos) {
                    error_out = "Malformed key=value line " + std::to_string(line_no) + ": " + line;
                    return false;
                } else {
                    if (!current) {
                        current = find_or_create_section("");
                    }
                    std::string key = trim(std::string_view(line).substr(0, eq));
                    std::string val = trim(std::string_view(line).substr(eq + 1));
                    set_entry(*current, std::move(key), std::move(val));
                }
            }

            if (eol == std::string_view::npos) break;
            pos = eol + 1;
        }
        return true;
    }

    const Section* find_section(std::string_view name) const {
        for (const auto& s : sections_) {
            if (iequals(s.name, name)) {
                return &s;
            }
        }
        return nullptr;
    }

    const Section* find_section_exact(std::string_view name) const {
        for (const auto& s : sections_) {
            if (s.name == name) {
                return &s;
            }
        }
        return find_section(name);
    }

    const std::vector<Section>& sections() const { return sections_; }

private:
    Section* find_or_create_section(const std::string& name) {
        for (auto& s : sections_) {
            if (s.name == name) return &s;
        }
        sections_.push_back(Section{name, {}});
        return &sections_.back();
    }

    static void set_entry(Section& sec, std::string key, std::string val) {
        for (auto& kv : sec.entries) {
            if (iequals(kv.first, key)) {
                kv.second = std::move(val);
                return;
            }
        }
        sec.entries.emplace_back(std::move(key), std::move(val));
    }

    std::vector<Section> sections_;
};

} // namespace extdb4
