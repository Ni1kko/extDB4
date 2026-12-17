#include "protocols/sql_custom.hpp"

#include "core/md5.hpp"
#include "core/string_utils.hpp"
#include "mariadb/mariadb_exec.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <unordered_set>

namespace extdb4 {
namespace {

bool is_ident_start(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_';
}

bool is_ident_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

bool is_digits(std::string_view sv) {
    if (sv.empty()) return false;
    for (char c : sv) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    }
    return true;
}

const FieldTransform* find_input_transform(const std::vector<FieldTransform>& list,
                                           int one_based_index, const std::string& name) {
    if (!name.empty()) {
        for (const auto& t : list) {
            if (!t.name.empty() && iequals(t.name, name)) return &t;
        }
    }
    for (const auto& t : list) {
        if (t.index == one_based_index) return &t;
    }
    return nullptr;
}

const FieldTransform* find_output_transform(const std::vector<FieldTransform>& list,
                                            int one_based_index, const std::string& col_name) {
    if (!col_name.empty()) {
        for (const auto& t : list) {
            if (!t.name.empty() && iequals(t.name, col_name)) return &t;
        }
    }
    for (const auto& t : list) {
        if (t.index == one_based_index) return &t;
    }
    return nullptr;
}

const DbValue* lookup_map_value(const DbValue& map_val, const std::string& key) {
    for (const auto& kv : map_val.map_val) {
        if (iequals(kv.first, key)) return &kv.second;
    }
    return nullptr;
}

} // namespace

SqlCustomProtocol::SqlCustomProtocol(MariaDBPool* pool, Logger* logger)
    : pool_(pool), logger_(logger) {}

bool SqlCustomProtocol::load_file(const std::filesystem::path& ini_path, std::string& error_out) {
    IniFile ini;
    if (!ini.load_file(ini_path.string(), error_out)) {
        if (logger_) logger_->error("SQL_CUSTOM: " + error_out);
        return false;
    }
    if (!parse_ini_object(ini, error_out)) {
        if (logger_) logger_->error("SQL_CUSTOM (" + ini_path.filename().string() + "): " + error_out);
        return false;
    }
    config_path_ = ini_path;
    if (logger_) {
        logger_->info("SQL_CUSTOM loaded " + std::to_string(call_count()) +
                      " templates from " + ini_path.string());
    }
    return true;
}

bool SqlCustomProtocol::load_string(std::string_view ini_content, std::string& error_out) {
    IniFile ini;
    if (!ini.parse(ini_content, error_out)) {
        return false;
    }
    return parse_ini_object(ini, error_out);
}

bool SqlCustomProtocol::reload(std::string& error_out) {
    if (config_path_.empty()) {
        error_out = "No SQL_CUSTOM file path configured for reload";
        return false;
    }
    return load_file(config_path_, error_out);
}

std::size_t SqlCustomProtocol::call_count() const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    return calls_.size();
}

bool SqlCustomProtocol::has_call(const std::string& call_name) const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    return calls_.find(call_name) != calls_.end();
}

void SqlCustomProtocol::compile_placeholders(CompiledSqlStep& step) {
    step.prepared_sql.clear();
    step.param_names.clear();
    step.positional_count = 0;

    const std::string& sql = step.raw_sql;
    step.prepared_sql.reserve(sql.size());

    bool in_single = false;
    bool in_double = false;
    bool in_backtick = false;

    for (std::size_t i = 0; i < sql.size(); ++i) {
        const char c = sql[i];

        if (in_single) {
            step.prepared_sql.push_back(c);
            if (c == '\\' && i + 1 < sql.size()) {
                step.prepared_sql.push_back(sql[++i]);
            } else if (c == '\'') {
                if (i + 1 < sql.size() && sql[i + 1] == '\'') {
                    step.prepared_sql.push_back(sql[++i]);
                } else {
                    in_single = false;
                }
            }
            continue;
        }
        if (in_double) {
            step.prepared_sql.push_back(c);
            if (c == '\\' && i + 1 < sql.size()) {
                step.prepared_sql.push_back(sql[++i]);
            } else if (c == '"') {
                if (i + 1 < sql.size() && sql[i + 1] == '"') {
                    step.prepared_sql.push_back(sql[++i]);
                } else {
                    in_double = false;
                }
            }
            continue;
        }
        if (in_backtick) {
            step.prepared_sql.push_back(c);
            if (c == '`') in_backtick = false;
            continue;
        }

        if (c == '\'') {
            in_single = true;
            step.prepared_sql.push_back(c);
            continue;
        }
        if (c == '"') {
            in_double = true;
            step.prepared_sql.push_back(c);
            continue;
        }
        if (c == '`') {
            in_backtick = true;
            step.prepared_sql.push_back(c);
            continue;
        }

        // Handle :named placeholder while ignoring :: cast or := assignment
        if (c == ':' && i + 1 < sql.size() && is_ident_start(sql[i + 1]) &&
            (i == 0 || sql[i - 1] != ':')) {
            std::size_t j = i + 1;
            while (j < sql.size() && is_ident_char(sql[j])) {
                ++j;
            }
            step.param_names.emplace_back(sql.substr(i + 1, j - (i + 1)));
            step.prepared_sql.push_back('?');
            ++step.positional_count;
            i = j - 1;
            continue;
        }

        if (c == '?') {
            ++step.positional_count;
            step.prepared_sql.push_back('?');
            continue;
        }

        step.prepared_sql.push_back(c);
    }
}

bool SqlCustomProtocol::parse_transform_list(const std::string& spec, bool is_output,
                                             std::vector<FieldTransform>& out, std::string& error_out) {
    out.clear();
    if (trim(spec).empty()) return true;

    const auto items = split(spec, ',');
    for (const auto& raw_item : items) {
        const std::string item = trim(raw_item);
        if (item.empty()) continue;

        const auto parts = split(item, '-');
        FieldTransform tf;
        bool has_target = false;

        for (std::size_t pi = 0; pi < parts.size(); ++pi) {
            const std::string tok = trim(parts[pi]);
            if (tok.empty()) continue;

            if (iequals(tok, "beguid")) {
                tf.beguid = true;
            } else if (iequals(tok, "bool")) {
                tf.to_bool = true;
            } else if (iequals(tok, "null")) {
                tf.to_null = true;
            } else if (iequals(tok, "time") || iequals(tok, "datetime")) {
                tf.to_time = true;
            } else if (iequals(tok, "sqf") || iequals(tok, "parse_sqf")) {
                tf.to_sqf = true;
            } else if (iequals(tok, "json")) {
                tf.to_json = true;
            } else if (iequals(tok, "int") || iequals(tok, "bigint")) {
                tf.to_int = true;
            } else if (iequals(tok, "number") || iequals(tok, "double") || iequals(tok, "float")) {
                tf.to_double = true;
            } else if (iequals(tok, "string")) {
                tf.to_string = true;
                tf.stringify = true;
            } else if (iequals(tok, "string2")) {
                tf.to_string = true;
                tf.stringify2 = true;
            } else if (iequals(tok, "add_escape_quotes")) {
                tf.add_escape_quotes = true;
            } else if (iequals(tok, "remove_escape_quotes")) {
                tf.remove_escape_quotes = true;
            } else if (iequals(tok, "remove_quotes")) {
                tf.remove_quotes = true;
            } else if (iequals(tok, "strip")) {
                tf.strip = true;
            } else if (iequals(tok, "mysql_escape")) {
                tf.mysql_escape = true;
            } else if (is_digits(tok)) {
                tf.index = std::stoi(tok);
                has_target = true;
            } else if (pi == 0 && !has_target) {
                // Modern named target: e.g. "gear-sqf", "steamid-beguid", "admin-bool"
                tf.name = tok;
                has_target = true;
            } else {
                error_out = std::string("Unknown ") + (is_output ? "OUTPUT" : "INPUT") +
                            " transform option '" + tok + "' in '" + item + "'";
                return false;
            }
        }

        // For legacy OUTPUT lists like "string, bool, string" without explicit numbers, assign 1-based column position
        if (is_output && !has_target) {
            tf.index = static_cast<int>(out.size() + 1);
        }
        out.push_back(std::move(tf));
    }
    return true;
}

bool SqlCustomProtocol::parse_ini_object(const IniFile& ini, std::string& error_out) {
    std::string def_strip_chars;
    int def_strip_mode = 0;
    int def_retries = 1;
    bool def_sqf_parser = false;
    bool def_prepared = true;
    bool def_return_map = false;
    bool def_null_empty = false;

    if (const auto* def = ini.find_section("Default")) {
        const int ver = def->get_int("Version", 1);
        if (ver < 1 || ver > 2) {
            error_out = "Unsupported SQL_CUSTOM [Default] Version=" + std::to_string(ver) + " (supported: 1 or 2)";
            return false;
        }
        def_strip_chars = def->get_string("Strip Chars", "");
        def_strip_mode = def->get_int("Strip Chars Mode", 0);
        def_retries = std::max(0, def->get_int("Retries", def->get_int("Number of Retrys", 1)));
        def_sqf_parser = def->get_bool("Input SQF Parser", false);
        def_prepared = def->get_bool("Prepared Statement", true);
        def_return_map = iequals(trim(def->get_string("Return Mode", "Array")), "Map");
        def_null_empty = def->get_bool("Null As Empty", false);
    }

    std::unordered_map<std::string, CustomCallDef> parsed;

    for (const auto& sec : ini.sections()) {
        if (sec.name.empty() || iequals(sec.name, "Default")) continue;

        CustomCallDef def;
        def.name = sec.name;
        def.prepared = sec.get_bool("Prepared Statement", def_prepared);
        def.transactional = sec.get_bool("Transaction", false);
        def.return_as_map = iequals(trim(sec.get_string("Return Mode", def_return_map ? "Map" : "Array")), "Map");
        def.return_insert_id = sec.get_bool("Return InsertID", false);
        def.return_insert_id_string = sec.get_bool("Return InsertID String", false);
        def.strip_chars = sec.get_string("Strip Chars", def_strip_chars);
        def.strip_chars_mode = sec.get_int("Strip Chars Mode", def_strip_mode);
        def.input_sqf_parser = sec.get_bool("Input SQF Parser", def_sqf_parser);
        def.null_as_empty = sec.get_bool("Null As Empty", def_null_empty);
        def.retries = std::max(0, sec.get_int("Retries", sec.get_int("Number of Retrys", def_retries)));

        const std::string global_output = sec.get_string("OUTPUT", sec.get_string("Output", ""));
        std::vector<FieldTransform> global_out_tf;
        if (!parse_transform_list(global_output, true, global_out_tf, error_out)) {
            error_out = "Section [" + sec.name + "]: " + error_out;
            return false;
        }

        // Modern single-query syntax: SQL = ... with optional INPUTS = ...
        if (auto single_sql = sec.get("SQL")) {
            CompiledSqlStep step;
            step.raw_sql = trim(*single_sql);
            compile_placeholders(step);

            const std::string in_spec = sec.get_string("INPUTS", sec.get_string("SQL1_INPUTS", ""));
            if (!parse_transform_list(in_spec, false, step.input_transforms, error_out)) {
                error_out = "Section [" + sec.name + "]: " + error_out;
                return false;
            }
            step.output_transforms = global_out_tf;
            for (const auto& tf : step.input_transforms) {
                def.highest_input_index = std::max(def.highest_input_index, tf.index);
            }
            if (step.input_transforms.empty() && step.param_names.empty()) {
                def.highest_input_index = std::max(def.highest_input_index, static_cast<int>(step.positional_count));
            }
            def.steps.push_back(std::move(step));
        } else {
            // Indexed syntax: supports both SQL1 = ... and legacy multi-part SQL1_1, SQL1_2, ...
            int step_num = 1;
            while (true) {
                std::string sql_accum;
                const std::string direct_key = "SQL" + std::to_string(step_num);
                if (auto direct = sec.get(direct_key)) {
                    sql_accum = trim(*direct);
                } else {
                    int part = 1;
                    while (true) {
                        const std::string part_key = direct_key + "_" + std::to_string(part);
                        auto piece = sec.get(part_key);
                        if (!piece) break;
                        if (!sql_accum.empty()) sql_accum.push_back(' ');
                        sql_accum += trim(*piece);
                        ++part;
                    }
                }
                if (sql_accum.empty()) break;

                CompiledSqlStep step;
                step.raw_sql = std::move(sql_accum);
                compile_placeholders(step);

                const std::string in_spec = sec.get_string(direct_key + "_INPUTS", "");
                if (!parse_transform_list(in_spec, false, step.input_transforms, error_out)) {
                    error_out = "Section [" + sec.name + "]: " + error_out;
                    return false;
                }

                const std::string step_out = sec.get_string(direct_key + "_OUTPUT", "");
                if (!step_out.empty()) {
                    if (!parse_transform_list(step_out, true, step.output_transforms, error_out)) {
                        error_out = "Section [" + sec.name + "]: " + error_out;
                        return false;
                    }
                } else {
                    step.output_transforms = global_out_tf;
                }

                for (const auto& tf : step.input_transforms) {
                    def.highest_input_index = std::max(def.highest_input_index, tf.index);
                }
                if (step.input_transforms.empty() && step.param_names.empty()) {
                    def.highest_input_index = std::max(def.highest_input_index, static_cast<int>(step.positional_count));
                }

                def.steps.push_back(std::move(step));
                ++step_num;
            }
        }

        if (def.steps.empty()) {
            error_out = "Section [" + sec.name + "] has no SQL / SQL1 / SQL1_1 statement";
            return false;
        }

        // Automatically wrap multi-statement calls in a transaction if explicitly requested
        parsed.emplace(sec.name, std::move(def));
    }

    std::unique_lock<std::shared_mutex> lock(mutex_);
    calls_ = std::move(parsed);
    return true;
}

bool SqlCustomProtocol::apply_input_transform(const CustomCallDef& def, const FieldTransform& tf,
                                              DbValue& val, MariaDBConnection* conn_for_escape,
                                              std::string& error_out) const {
    if (tf.to_json) {
        val = DbValue::make_string(val.to_json_string());
    } else if (tf.to_sqf) {
        if (val.type == DbValue::Type::Array || val.type == DbValue::Type::Map) {
            val = DbValue::make_string(val.to_sqf_literal(def.null_as_empty, 1));
        }
    }

    if (tf.to_null) {
        if (val.is_null() || (val.type == DbValue::Type::String && val.str_val.empty())) {
            val = DbValue::make_null();
            return true;
        }
    }

    if (tf.to_bool) {
        if (val.type == DbValue::Type::Bool) {
            // already bool
        } else if (val.type == DbValue::Type::Int64) {
            val = DbValue::make_bool(val.int_val != 0);
        } else if (val.type == DbValue::Type::Double) {
            val = DbValue::make_bool(val.double_val != 0.0);
        } else {
            val = DbValue::make_bool(parse_bool_str(val.to_plain_string(), false));
        }
        return true;
    }

    if (tf.to_time) {
        if (val.type != DbValue::Type::DateTime) {
            auto dt = parse_db_datetime(val.to_plain_string());
            if (!dt) {
                error_out = "Invalid datetime input value: '" + val.to_plain_string() + "'";
                return false;
            }
            val = DbValue::make_datetime(*dt);
        }
        return true;
    }

    if (tf.to_int && val.type != DbValue::Type::Int64) {
        try {
            val = DbValue::make_int(std::stoll(val.to_plain_string()));
        } catch (...) {
            error_out = "Invalid integer input value: '" + val.to_plain_string() + "'";
            return false;
        }
        return true;
    }

    if (tf.to_double && val.type != DbValue::Type::Double) {
        try {
            val = DbValue::make_double(std::stod(val.to_plain_string()));
        } catch (...) {
            error_out = "Invalid numeric input value: '" + val.to_plain_string() + "'";
            return false;
        }
        return true;
    }

    // String-level transforms
    if (tf.strip || tf.beguid || tf.remove_escape_quotes || tf.add_escape_quotes ||
        tf.remove_quotes || tf.stringify || tf.stringify2 || tf.mysql_escape) {
        std::string s = val.to_plain_string();

        if (tf.strip && !def.strip_chars.empty()) {
            bool modified = false;
            std::string stripped = strip_characters(s, def.strip_chars, modified);
            if (modified) {
                if (def.strip_chars_mode == 2) {
                    if (logger_) {
                        logger_->warn("SQL_CUSTOM [" + def.name + "] rejected disallowed strip char in input");
                    }
                    error_out = "Error Strip Char Found";
                    return false;
                }
                if (def.strip_chars_mode == 1 && logger_) {
                    logger_->warn("SQL_CUSTOM [" + def.name + "] stripped disallowed char from input");
                }
                s = std::move(stripped);
            }
        }

        if (tf.beguid) {
            std::string guid = steamid64_to_beguid(s);
            if (guid.empty()) {
                error_out = "Invalid SteamID64 for beguid transform: '" + s + "'";
                return false;
            }
            s = std::move(guid);
        }
        if (tf.remove_escape_quotes) replace_all(s, "\"\"", "\"");
        if (tf.add_escape_quotes)    replace_all(s, "\"", "\"\"");
        if (tf.remove_quotes) {
            replace_all(s, "\"", "");
            replace_all(s, "'", "");
        }
        if (tf.stringify)  s = "\"" + s + "\"";
        if (tf.stringify2) s = "'" + s + "'";

        if (tf.mysql_escape && conn_for_escape && conn_for_escape->mysql) {
            std::string esc(s.size() * 2 + 1, '\0');
            const unsigned long n = mysql_real_escape_string(
                conn_for_escape->mysql, esc.data(), s.data(), static_cast<unsigned long>(s.size()));
            esc.resize(n);
            s = std::move(esc);
        }

        val = DbValue::make_string(std::move(s));
    }

    return true;
}

bool SqlCustomProtocol::apply_output_transforms(const CustomCallDef& def, const CompiledSqlStep& step,
                                                DbResult& res, std::string& error_out) const {
    if (step.output_transforms.empty() || res.rows.empty()) {
        return true;
    }

    for (auto& row : res.rows) {
        for (std::size_t col = 0; col < row.size(); ++col) {
            const std::string col_name = (col < res.columns.size()) ? res.columns[col] : "";
            const FieldTransform* tf = find_output_transform(
                step.output_transforms, static_cast<int>(col + 1), col_name);
            if (!tf) continue;

            DbValue& cell = row[col];
            if (cell.is_null()) {
                if (!tf->to_null && def.null_as_empty) {
                    cell = DbValue::make_string("");
                }
                continue;
            }

            if (tf->to_bool) {
                if (cell.type == DbValue::Type::Int64) {
                    cell = DbValue::make_bool(cell.int_val != 0);
                } else if (cell.type == DbValue::Type::Double) {
                    cell = DbValue::make_bool(cell.double_val != 0.0);
                } else if (cell.type != DbValue::Type::Bool) {
                    cell = DbValue::make_bool(parse_bool_str(cell.to_plain_string(), false));
                }
                continue;
            }

            if (tf->to_sqf) {
                const std::string raw = trim(cell.to_plain_string());
                if (raw.empty()) {
                    cell = DbValue::make_array();
                } else {
                    auto parsed = SqfLiteralParser::parse(raw);
                    if (parsed) {
                        cell = std::move(*parsed);
                    } else {
                        // Fall back safely to string if column did not contain a valid SQF data literal
                        if (logger_) {
                            logger_->warn("SQL_CUSTOM [" + def.name + "] column '" + col_name +
                                          "' failed safe SQF literal parse; keeping raw string");
                        }
                    }
                }
                continue;
            }

            if (tf->to_int) {
                try {
                    cell = DbValue::make_int(std::stoll(cell.to_plain_string()));
                } catch (...) {
                }
                continue;
            }

            if (tf->to_double) {
                try {
                    cell = DbValue::make_double(std::stod(cell.to_plain_string()));
                } catch (...) {
                }
                continue;
            }

            if (tf->to_string || tf->strip || tf->beguid || tf->remove_escape_quotes || tf->add_escape_quotes) {
                std::string s = cell.to_plain_string();
                if (tf->strip && !def.strip_chars.empty()) {
                    bool modified = false;
                    std::string stripped = strip_characters(s, def.strip_chars, modified);
                    if (modified) {
                        if (def.strip_chars_mode == 2) {
                            error_out = "Bad character detected in database output";
                            return false;
                        }
                        s = std::move(stripped);
                    }
                }
                if (tf->beguid) {
                    std::string guid = steamid64_to_beguid(s);
                    s = guid.empty() ? "ERROR" : std::move(guid);
                }
                if (tf->remove_escape_quotes) replace_all(s, "\"\"", "\"");
                if (tf->add_escape_quotes)    replace_all(s, "\"", "\"\"");
                cell = DbValue::make_string(std::move(s));
            }
        }
    }
    return true;
}

DbResult SqlCustomProtocol::execute(const std::string& call_name, const DbValue& params, bool force_map) {
    if (!pool_) {
        return DbResult::failure("SQL_CUSTOM has no attached database pool");
    }

    CustomCallDef def;
    {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        auto it = calls_.find(call_name);
        if (it == calls_.end()) {
            return DbResult::failure("Unknown SQL_CUSTOM call: " + call_name);
        }
        def = it->second;
    }

    // Normalize incoming parameter container
    const bool is_named_map = (params.type == DbValue::Type::Map);
    std::vector<DbValue> positional_args;
    if (params.type == DbValue::Type::Array) {
        positional_args = params.array_val;
    } else if (params.type != DbValue::Type::Null && !is_named_map) {
        positional_args.push_back(params);
    }

    std::vector<StatementSpec> batch;
    batch.reserve(def.steps.size());

    // Build compiled statements + bound parameter arrays
    for (const auto& step : def.steps) {
        StatementSpec spec;
        spec.use_prepared = def.prepared;

        if (def.prepared) {
            spec.sql = step.prepared_sql;

            if (!step.param_names.empty()) {
                // Named :param placeholders
                spec.params.reserve(step.param_names.size());
                for (std::size_t pi = 0; pi < step.param_names.size(); ++pi) {
                    const std::string& pname = step.param_names[pi];
                    DbValue bound;
                    if (is_named_map) {
                        const DbValue* found = lookup_map_value(params, pname);
                        if (!found) {
                            return DbResult::failure("SQL_CUSTOM [" + call_name +
                                                     "] missing named parameter :" + pname);
                        }
                        bound = *found;
                    } else if (pi < positional_args.size()) {
                        bound = positional_args[pi];
                    } else {
                        return DbResult::failure("SQL_CUSTOM [" + call_name +
                                                 "] missing parameter #" + std::to_string(pi + 1) +
                                                 " (:" + pname + ")");
                    }

                    if (const FieldTransform* tf = find_input_transform(
                            step.input_transforms, static_cast<int>(pi + 1), pname)) {
                        std::string err;
                        if (!apply_input_transform(def, *tf, bound, nullptr, err)) {
                            return DbResult::failure(err);
                        }
                    }
                    spec.params.push_back(std::move(bound));
                }
            } else if (!step.input_transforms.empty()) {
                // Explicit extDB3-style SQLx_INPUTS ordering (allows reusing one input multiple times)
                spec.params.reserve(step.input_transforms.size());
                for (const auto& tf : step.input_transforms) {
                    if (tf.index <= 0 || static_cast<std::size_t>(tf.index) > positional_args.size()) {
                        return DbResult::failure("SQL_CUSTOM [" + call_name +
                                                 "] expects input #" + std::to_string(tf.index) +
                                                 ", got " + std::to_string(positional_args.size()));
                    }
                    DbValue bound = positional_args[static_cast<std::size_t>(tf.index - 1)];
                    std::string err;
                    if (!apply_input_transform(def, tf, bound, nullptr, err)) {
                        return DbResult::failure(err);
                    }
                    spec.params.push_back(std::move(bound));
                }
            } else if (step.positional_count > 0) {
                // Direct 1-to-1 positional '?' binding without redundant SQL1_INPUTS boilerplate
                if (positional_args.size() < step.positional_count) {
                    return DbResult::failure("SQL_CUSTOM [" + call_name + "] expected " +
                                             std::to_string(step.positional_count) + " inputs, got " +
                                             std::to_string(positional_args.size()));
                }
                spec.params.assign(positional_args.begin(),
                                   positional_args.begin() + static_cast<std::ptrdiff_t>(step.positional_count));
            }
        } else {
            // Legacy raw $CUSTOM_n$ substitution mode (only used when Prepared Statement = false)
            std::string sql_str = step.raw_sql;
            std::string acq_err;
            auto escape_lease = pool_->acquire(acq_err);
            for (std::size_t i = 0; i < step.input_transforms.size(); ++i) {
                const auto& tf = step.input_transforms[i];
                if (tf.index <= 0 || static_cast<std::size_t>(tf.index) > positional_args.size()) {
                    return DbResult::failure("SQL_CUSTOM [" + call_name + "] missing raw input #" +
                                             std::to_string(tf.index));
                }
                DbValue bound = positional_args[static_cast<std::size_t>(tf.index - 1)];
                std::string err;
                if (!apply_input_transform(def, tf, bound, escape_lease.get(), err)) {
                    return DbResult::failure(err);
                }
                replace_all(sql_str, "$CUSTOM_" + std::to_string(i + 1) + "$", bound.to_plain_string());
            }
            spec.sql = std::move(sql_str);
        }

        batch.push_back(std::move(spec));
    }

    DbResult res = (batch.size() == 1 && !def.transactional)
        ? (batch[0].use_prepared
            ? MariaDBExecutor::execute_prepared(*pool_, batch[0].sql, batch[0].params, def.retries)
            : MariaDBExecutor::execute_raw(*pool_, batch[0].sql, def.retries))
        : MariaDBExecutor::execute_batch(*pool_, batch, def.transactional, def.retries);

    if (!res.ok) {
        if (logger_) {
            logger_->error("SQL_CUSTOM [" + call_name + "] error: " + res.error);
        }
        return res;
    }

    // Apply output transforms from the last statement (whose result set is returned)
    std::string out_err;
    if (!apply_output_transforms(def, def.steps.back(), res, out_err)) {
        return DbResult::failure(out_err);
    }

    res.return_as_map = force_map || def.return_as_map;
    res.include_insert_id = def.return_insert_id;
    res.insert_id_as_string = def.return_insert_id_string;
    return res;
}

DbResult SqlCustomProtocol::execute_legacy_string(const std::string& input_str, bool force_map) {
    const std::size_t colon = input_str.find(':');
    const std::string call_name = (colon == std::string::npos) ? input_str : input_str.substr(0, colon);

    bool use_sqf_parser = false;
    {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        auto it = calls_.find(call_name);
        if (it == calls_.end()) {
            return DbResult::failure("Error No Custom Call Found: " + call_name);
        }
        use_sqf_parser = it->second.input_sqf_parser;
    }

    DbValue args = DbValue::make_array();
    if (colon != std::string::npos) {
        const std::string rest = input_str.substr(colon + 1);
        if (use_sqf_parser) {
            auto parsed = SqfLiteralParser::parse(rest);
            if (!parsed || parsed->type != DbValue::Type::Array) {
                return DbResult::failure("SQL_CUSTOM [" + call_name + "] invalid SQF array input");
            }
            args = std::move(*parsed);
        } else {
            const auto parts = split(rest, ':');
            args.array_val.reserve(parts.size());
            for (const auto& p : parts) {
                args.array_val.push_back(DbValue::make_string(p));
            }
        }
    }

    return execute(call_name, args, force_map);
}

} // namespace extdb4
