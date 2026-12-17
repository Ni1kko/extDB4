#pragma once

#include "core/string_utils.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace extdb4 {

struct DbDateTime {
    enum class Kind { Date, Time, DateTime };
    Kind kind = Kind::DateTime;
    int year = 0;
    int month = 0;
    int day = 0;
    int hour = 0;
    int minute = 0;
    int second = 0;
};

struct DbValue {
    enum class Type {
        Null,
        Bool,
        Int64,
        Double,
        String,
        DateTime,
        Array,
        Map
    };

    Type type = Type::Null;
    bool bool_val = false;
    int64_t int_val = 0;
    double double_val = 0.0;
    std::string str_val;
    DbDateTime dt_val;
    std::vector<DbValue> array_val;
    std::vector<std::pair<std::string, DbValue>> map_val;

    static DbValue make_null() { return DbValue{}; }

    static DbValue make_bool(bool b) {
        DbValue v;
        v.type = Type::Bool;
        v.bool_val = b;
        return v;
    }

    static DbValue make_int(int64_t n) {
        DbValue v;
        v.type = Type::Int64;
        v.int_val = n;
        return v;
    }

    static DbValue make_double(double d) {
        DbValue v;
        v.type = Type::Double;
        v.double_val = d;
        return v;
    }

    static DbValue make_string(std::string s) {
        DbValue v;
        v.type = Type::String;
        v.str_val = std::move(s);
        return v;
    }

    static DbValue make_datetime(DbDateTime dt) {
        DbValue v;
        v.type = Type::DateTime;
        v.dt_val = dt;
        return v;
    }

    static DbValue make_array(std::vector<DbValue> arr = {}) {
        DbValue v;
        v.type = Type::Array;
        v.array_val = std::move(arr);
        return v;
    }

    static DbValue make_map(std::vector<std::pair<std::string, DbValue>> entries = {}) {
        DbValue v;
        v.type = Type::Map;
        v.map_val = std::move(entries);
        return v;
    }

    bool is_null() const { return type == Type::Null; }

    // Formats value as string suitable for SQL parameter binding or display
    std::string to_plain_string() const {
        switch (type) {
            case Type::Null:
                return {};
            case Type::Bool:
                return bool_val ? "1" : "0";
            case Type::Int64:
                return std::to_string(int_val);
            case Type::Double: {
                if (std::isfinite(double_val) && std::floor(double_val) == double_val &&
                    std::fabs(double_val) < 1e15) {
                    return std::to_string(static_cast<int64_t>(double_val));
                }
                std::ostringstream ss;
                ss << std::setprecision(15) << double_val;
                return ss.str();
            }
            case Type::String:
                return str_val;
            case Type::DateTime: {
                char buf[32];
                if (dt_val.kind == DbDateTime::Kind::Date) {
                    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d",
                        dt_val.year, dt_val.month, dt_val.day);
                } else if (dt_val.kind == DbDateTime::Kind::Time) {
                    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d",
                        dt_val.hour, dt_val.minute, dt_val.second);
                } else {
                    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
                        dt_val.year, dt_val.month, dt_val.day,
                        dt_val.hour, dt_val.minute, dt_val.second);
                }
                return std::string(buf);
            }
            case Type::Array:
            case Type::Map:
                return to_sqf_literal();
        }
        return {};
    }

    // Serializes into a safe SQF data literal (used for saving arrays to SQL or legacy string mode)
    std::string to_sqf_literal(bool null_as_empty = false, int string_quote_mode = 1) const {
        switch (type) {
            case Type::Null:
                return null_as_empty ? "\"\"" : "objNull";
            case Type::Bool:
                return bool_val ? "true" : "false";
            case Type::Int64:
                return std::to_string(int_val);
            case Type::Double: {
                if (!std::isfinite(double_val)) return "0";
                if (std::floor(double_val) == double_val && std::fabs(double_val) < 1e15) {
                    return std::to_string(static_cast<int64_t>(double_val));
                }
                std::ostringstream ss;
                ss << std::setprecision(10) << double_val;
                return ss.str();
            }
            case Type::String: {
                if (string_quote_mode == 0) {
                    return str_val;
                }
                if (string_quote_mode == 2) {
                    std::string out;
                    out.reserve(str_val.size() + 2);
                    out.push_back('\'');
                    for (char c : str_val) {
                        if (c == '\'') {
                            out.push_back('\'');
                            out.push_back('\'');
                        } else {
                            out.push_back(c);
                        }
                    }
                    out.push_back('\'');
                    return out;
                }
                return sqf_quote_string(str_val);
            }
            case Type::DateTime: {
                std::ostringstream ss;
                if (dt_val.kind == DbDateTime::Kind::Date) {
                    ss << "[" << dt_val.year << "," << dt_val.month << "," << dt_val.day << "]";
                } else if (dt_val.kind == DbDateTime::Kind::Time) {
                    ss << "[" << dt_val.hour << "," << dt_val.minute << "," << dt_val.second << "]";
                } else {
                    ss << "[" << dt_val.year << "," << dt_val.month << "," << dt_val.day
                       << "," << dt_val.hour << "," << dt_val.minute << "," << dt_val.second << "]";
                }
                return ss.str();
            }
            case Type::Array: {
                std::string out = "[";
                for (std::size_t i = 0; i < array_val.size(); ++i) {
                    if (i > 0) out.push_back(',');
                    out += array_val[i].to_sqf_literal(null_as_empty, 1);
                }
                out.push_back(']');
                return out;
            }
            case Type::Map: {
                std::string out = "[";
                for (std::size_t i = 0; i < map_val.size(); ++i) {
                    if (i > 0) out.push_back(',');
                    out.push_back('[');
                    out += sqf_quote_string(map_val[i].first);
                    out.push_back(',');
                    out += map_val[i].second.to_sqf_literal(null_as_empty, 1);
                    out.push_back(']');
                }
                out.push_back(']');
                return out;
            }
        }
        return "\"\"";
    }

    // Serializes into valid RFC 8259 JSON
    std::string to_json_string() const {
        switch (type) {
            case Type::Null:
                return "null";
            case Type::Bool:
                return bool_val ? "true" : "false";
            case Type::Int64:
                return std::to_string(int_val);
            case Type::Double: {
                if (!std::isfinite(double_val)) return "0";
                std::ostringstream ss;
                ss << std::setprecision(15) << double_val;
                return ss.str();
            }
            case Type::String:
                return json_escape(str_val);
            case Type::DateTime:
                return json_escape(to_plain_string());
            case Type::Array: {
                std::string out = "[";
                for (std::size_t i = 0; i < array_val.size(); ++i) {
                    if (i > 0) out.push_back(',');
                    out += array_val[i].to_json_string();
                }
                out.push_back(']');
                return out;
            }
            case Type::Map: {
                std::string out = "{";
                for (std::size_t i = 0; i < map_val.size(); ++i) {
                    if (i > 0) out.push_back(',');
                    out += json_escape(map_val[i].first);
                    out.push_back(':');
                    out += map_val[i].second.to_json_string();
                }
                out.push_back('}');
                return out;
            }
        }
        return "null";
    }

private:
    static std::string json_escape(std::string_view s) {
        std::string out;
        out.reserve(s.size() + 2);
        out.push_back('"');
        for (unsigned char c : s) {
            switch (c) {
                case '"':  out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                        out += buf;
                    } else {
                        out.push_back(static_cast<char>(c));
                    }
                    break;
            }
        }
        out.push_back('"');
        return out;
    }
};

using DbRow = std::vector<DbValue>;

struct DbResult {
    bool ok = false;
    std::string error;
    std::vector<std::string> columns;
    std::vector<DbRow> rows;
    uint64_t affected_rows = 0;
    uint64_t insert_id = 0;
    double duration_ms = 0.0;
    bool return_as_map = false;
    bool include_insert_id = false;
    bool insert_id_as_string = false;

    static DbResult failure(std::string msg) {
        DbResult r;
        r.ok = false;
        r.error = std::move(msg);
        return r;
    }

    // Legacy extDB3/extDB4 string representation: [1,[[...]]] or [0,"error"]
    std::string to_legacy_sqf_string(bool null_as_empty = true, int string_quote_mode = 1, bool wrap_status = true) const {
        if (!ok) {
            return "[0," + sqf_quote_string(error) + "]";
        }

        std::string rows_str = "[";
        for (std::size_t r = 0; r < rows.size(); ++r) {
            if (r > 0) rows_str.push_back(',');
            rows_str.push_back('[');
            for (std::size_t c = 0; c < rows[r].size(); ++c) {
                if (c > 0) rows_str.push_back(',');
                rows_str += rows[r][c].to_sqf_literal(null_as_empty, string_quote_mode);
            }
            rows_str.push_back(']');
        }
        rows_str.push_back(']');

        if (!wrap_status) {
            return rows_str;
        }
        if (include_insert_id) {
            return "[1,[" + std::to_string(insert_id) + "," + rows_str + "]]";
        }
        if (insert_id_as_string) {
            return "[1,[\"" + std::to_string(insert_id) + "\"," + rows_str + "]]";
        }
        return "[1," + rows_str + "]";
    }
};

// Safe recursive-descent data-only SQF literal parser (arrays, strings, numbers, bools, objNull/nil).
// Never evaluates code; safe against SQF injection stored inside DB columns like gear or aliases.
class SqfLiteralParser {
public:
    static std::optional<DbValue> parse(std::string_view input) {
        SqfLiteralParser p(input);
        p.skip_ws();
        auto val = p.parse_value(0);
        if (!val) return std::nullopt;
        p.skip_ws();
        if (p.pos_ != p.src_.size()) return std::nullopt;
        return val;
    }

private:
    static constexpr int kMaxDepth = 32;

    explicit SqfLiteralParser(std::string_view src) : src_(src) {}

    void skip_ws() {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
    }

    std::optional<DbValue> parse_value(int depth) {
        if (depth > kMaxDepth || pos_ >= src_.size()) return std::nullopt;
        skip_ws();
        if (pos_ >= src_.size()) return std::nullopt;

        const char c = src_[pos_];
        if (c == '[') return parse_array(depth + 1);
        if (c == '"' || c == '\'') return parse_string(c);
        if (c == '-' || c == '+' || c == '.' || std::isdigit(static_cast<unsigned char>(c))) {
            return parse_number();
        }
        return parse_keyword();
    }

    std::optional<DbValue> parse_array(int depth) {
        ++pos_; // skip '['
        std::vector<DbValue> items;
        skip_ws();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            return DbValue::make_array(std::move(items));
        }
        while (pos_ < src_.size()) {
            auto elem = parse_value(depth);
            if (!elem) return std::nullopt;
            items.push_back(std::move(*elem));
            skip_ws();
            if (pos_ >= src_.size()) return std::nullopt;
            if (src_[pos_] == ',') {
                ++pos_;
                skip_ws();
                continue;
            }
            if (src_[pos_] == ']') {
                ++pos_;
                return DbValue::make_array(std::move(items));
            }
            return std::nullopt;
        }
        return std::nullopt;
    }

    std::optional<DbValue> parse_string(char quote) {
        ++pos_; // skip opening quote
        std::string out;
        while (pos_ < src_.size()) {
            const char c = src_[pos_++];
            if (c == quote) {
                if (pos_ < src_.size() && src_[pos_] == quote) {
                    out.push_back(quote);
                    ++pos_;
                } else {
                    return DbValue::make_string(std::move(out));
                }
            } else {
                out.push_back(c);
            }
        }
        return std::nullopt;
    }

    std::optional<DbValue> parse_number() {
        const std::size_t start = pos_;
        bool is_float = false;
        if (src_[pos_] == '-' || src_[pos_] == '+') ++pos_;
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            if (std::isdigit(static_cast<unsigned char>(c))) {
                ++pos_;
            } else if (c == '.' || c == 'e' || c == 'E') {
                is_float = true;
                ++pos_;
                if ((c == 'e' || c == 'E') && pos_ < src_.size() &&
                    (src_[pos_] == '+' || src_[pos_] == '-')) {
                    ++pos_;
                }
            } else {
                break;
            }
        }
        const std::string token(src_.substr(start, pos_ - start));
        try {
            if (!is_float) {
                std::size_t idx = 0;
                int64_t val = std::stoll(token, &idx);
                if (idx == token.size()) return DbValue::make_int(val);
            }
            std::size_t idx = 0;
            double dval = std::stod(token, &idx);
            if (idx == token.size()) return DbValue::make_double(dval);
        } catch (...) {
        }
        return std::nullopt;
    }

    std::optional<DbValue> parse_keyword() {
        const std::size_t start = pos_;
        while (pos_ < src_.size() &&
               (std::isalnum(static_cast<unsigned char>(src_[pos_])) || src_[pos_] == '_')) {
            ++pos_;
        }
        if (pos_ == start) return std::nullopt;
        const std::string_view word = src_.substr(start, pos_ - start);
        if (iequals(word, "true")) return DbValue::make_bool(true);
        if (iequals(word, "false")) return DbValue::make_bool(false);
        if (iequals(word, "objNull") || iequals(word, "nil") || iequals(word, "null")) {
            return DbValue::make_null();
        }
        return std::nullopt;
    }

    std::string_view src_;
    std::size_t pos_ = 0;
};

// Safe date/time parsing helper supporting both "YYYY-MM-DD HH:MM:SS" and SQF "[Y,M,D,H,M,S]"
inline std::optional<DbDateTime> parse_db_datetime(std::string_view input) {
    std::string s = trim(input);
    if (s.empty()) return std::nullopt;

    DbDateTime dt;
    if (s.front() == '[' && s.back() == ']') {
        auto parts = split(std::string_view(s).substr(1, s.size() - 2), ',');
        std::vector<int> nums;
        nums.reserve(parts.size());
        for (const auto& p : parts) {
            try {
                nums.push_back(std::stoi(trim(p)));
            } catch (...) {
                return std::nullopt;
            }
        }
        if (nums.size() == 3) {
            dt.kind = DbDateTime::Kind::Date;
            dt.year = nums[0]; dt.month = nums[1]; dt.day = nums[2];
            return dt;
        }
        if (nums.size() == 6) {
            dt.kind = DbDateTime::Kind::DateTime;
            dt.year = nums[0]; dt.month = nums[1]; dt.day = nums[2];
            dt.hour = nums[3]; dt.minute = nums[4]; dt.second = nums[5];
            return dt;
        }
        return std::nullopt;
    }

    int y = 0, m = 0, d = 0, H = 0, M = 0, S = 0;
    if (std::sscanf(s.c_str(), "%d-%d-%d %d:%d:%d", &y, &m, &d, &H, &M, &S) == 6 ||
        std::sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &y, &m, &d, &H, &M, &S) == 6) {
        dt.kind = DbDateTime::Kind::DateTime;
        dt.year = y; dt.month = m; dt.day = d;
        dt.hour = H; dt.minute = M; dt.second = S;
        return dt;
    }
    if (std::sscanf(s.c_str(), "%d-%d-%d", &y, &m, &d) == 3) {
        dt.kind = DbDateTime::Kind::Date;
        dt.year = y; dt.month = m; dt.day = d;
        return dt;
    }
    if (std::sscanf(s.c_str(), "%d:%d:%d", &H, &M, &S) == 3) {
        dt.kind = DbDateTime::Kind::Time;
        dt.hour = H; dt.minute = M; dt.second = S;
        return dt;
    }
    return std::nullopt;
}

} // namespace extdb4
