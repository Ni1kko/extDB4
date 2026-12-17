#pragma once

#include "core/db_value.hpp"
#include "core/ini_parser.hpp"
#include "core/logger.hpp"
#include "mariadb/mariadb_pool.hpp"

#include <filesystem>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace extdb4 {

struct FieldTransform {
    // Targets either a 1-based positional index (>0) or a named parameter/column
    int index = 0;
    std::string name;

    bool strip = false;
    bool beguid = false;
    bool to_bool = false;
    bool to_null = false;
    bool to_time = false;
    bool to_sqf = false;
    bool to_json = false;
    bool to_string = false;
    bool to_int = false;
    bool to_double = false;
    bool stringify = false;
    bool stringify2 = false;
    bool add_escape_quotes = false;
    bool remove_escape_quotes = false;
    bool remove_quotes = false;
    bool mysql_escape = false;
};

struct CompiledSqlStep {
    std::string raw_sql;
    std::string prepared_sql;              // With :name placeholders rewritten to '?'
    std::vector<std::string> param_names;  // Non-empty when step uses :named placeholders
    std::size_t positional_count = 0;      // Number of '?' placeholders in prepared_sql
    std::vector<FieldTransform> input_transforms;
    std::vector<FieldTransform> output_transforms;
};

struct CustomCallDef {
    std::string name;
    bool prepared = true;
    bool transactional = false;
    bool return_as_map = false;
    bool return_insert_id = false;
    bool return_insert_id_string = false;
    bool input_sqf_parser = false;
    bool null_as_empty = false;
    std::string strip_chars;
    int strip_chars_mode = 0;
    int retries = 1;
    int highest_input_index = 0;
    std::vector<CompiledSqlStep> steps;
};

class SqlCustomProtocol {
public:
    SqlCustomProtocol(MariaDBPool* pool, Logger* logger);

    bool load_file(const std::filesystem::path& ini_path, std::string& error_out);
    bool load_string(std::string_view ini_content, std::string& error_out);
    bool reload(std::string& error_out);

    const std::filesystem::path& config_path() const { return config_path_; }
    std::size_t call_count() const;
    bool has_call(const std::string& call_name) const;

    // Native execution: params may be Null (none), Array (positional), Map (named), or single value
    DbResult execute(const std::string& call_name, const DbValue& params, bool force_map = false);

    // Legacy string protocol: "callname:arg1:arg2" or "callname:[arg1,arg2]"
    DbResult execute_legacy_string(const std::string& input_str, bool force_map = false);

private:
    bool parse_ini_object(const IniFile& ini, std::string& error_out);
    static void compile_placeholders(CompiledSqlStep& step);
    static bool parse_transform_list(const std::string& spec, bool is_output,
                                     std::vector<FieldTransform>& out, std::string& error_out);

    bool apply_input_transform(const CustomCallDef& def, const FieldTransform& tf,
                               DbValue& val, MariaDBConnection* conn_for_escape,
                               std::string& error_out) const;
    bool apply_output_transforms(const CustomCallDef& def, const CompiledSqlStep& step,
                                 DbResult& res, std::string& error_out) const;

    MariaDBPool* pool_ = nullptr;
    Logger* logger_ = nullptr;
    std::filesystem::path config_path_;

    mutable std::shared_mutex mutex_;
    std::unordered_map<std::string, CustomCallDef> calls_;
};

} // namespace extdb4
