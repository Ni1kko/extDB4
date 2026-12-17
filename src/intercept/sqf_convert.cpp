#include "intercept/sqf_convert.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string_view>

namespace extdb4 {

using namespace intercept::types;
using namespace std::literals::string_view_literals;

namespace {

// Allocates a native SQF HashMap through Arma 3's own engine operators rather than
// Intercept's C++ game_data_hashmap pool allocator (whose hardcoded bytecode offset
// can mismatch across Arma 3 2.21/2.22 builds and trigger 0xC0000005).
game_value make_engine_hashmap(auto_array<game_value>&& keys, auto_array<game_value>&& vals) {
    if (keys.empty()) {
        static nular_function fn_empty = nullptr;
        if (!fn_empty) {
            fn_empty = intercept::client::host::functions.get_nular_function("createhashmap"sv);
        }
        if (fn_empty) {
            return intercept::client::host::functions.invoke_raw_nular(fn_empty);
        }
        return game_value(auto_array<game_value>{});
    }

    static binary_function fn_from_kv = nullptr;
    if (!fn_from_kv) {
        fn_from_kv = intercept::client::host::functions.get_binary_function_typed(
            "createhashmapfromarray"sv, "ARRAY"sv, "ARRAY"sv);
    }
    if (fn_from_kv) {
        return intercept::client::host::functions.invoke_raw_binary(
            fn_from_kv, game_value(std::move(keys)), game_value(std::move(vals)));
    }

    // Fallback: unary createHashMapFromArray [[k, v], ...]
    auto_array<game_value> pairs;
    const std::size_t n = std::min(keys.size(), vals.size());
    pairs.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        auto_array<game_value> pair;
        pair.reserve(2);
        pair.push_back(std::move(keys[i]));
        pair.push_back(std::move(vals[i]));
        pairs.push_back(game_value(std::move(pair)));
    }
    static unary_function fn_from_pairs = nullptr;
    if (!fn_from_pairs) {
        fn_from_pairs = intercept::client::host::functions.get_unary_function_typed(
            "createhashmapfromarray"sv, "ARRAY"sv);
    }
    if (fn_from_pairs) {
        return intercept::client::host::functions.invoke_raw_unary(
            fn_from_pairs, game_value(std::move(pairs)));
    }
    return game_value(std::move(pairs));
}

} // namespace

DbValue game_value_to_db(const game_value& gv, int depth) {
    if (depth > 32 || gv.is_nil()) {
        return DbValue::make_null();
    }

    switch (gv.type_enum()) {
        case game_data_type::NOTHING:
            return DbValue::make_null();

        case game_data_type::BOOL:
            return DbValue::make_bool(static_cast<bool>(gv));

        case game_data_type::SCALAR: {
            const float f = static_cast<float>(gv);
            if (!std::isfinite(f)) {
                return DbValue::make_double(0.0);
            }
            if (std::floor(f) == f && std::fabs(f) <= static_cast<float>(kSqfExactIntLimit)) {
                return DbValue::make_int(static_cast<int64_t>(f));
            }
            return DbValue::make_double(static_cast<double>(f));
        }

        case game_data_type::STRING: {
            const std::string s = static_cast<std::string>(gv);
            return DbValue::make_string(s);
        }

        case game_data_type::OBJECT: {
            if (gv.is_null()) {
                return DbValue::make_null();
            }
            return DbValue::make_string(static_cast<std::string>(intercept::sqf::str(gv)));
        }

        case game_data_type::ARRAY: {
            const auto& arr = gv.to_array();
            std::vector<DbValue> out;
            out.reserve(arr.size());
            for (const auto& elem : arr) {
                out.push_back(game_value_to_db(elem, depth + 1));
            }
            return DbValue::make_array(std::move(out));
        }

        case game_data_type::HASHMAP: {
            // Read via engine keys/values operators for full ABI safety across Arma 3 builds
            static unary_function fn_keys = nullptr;
            static unary_function fn_values = nullptr;
            if (!fn_keys) {
                fn_keys = intercept::client::host::functions.get_unary_function_typed("keys"sv, "HASHMAP"sv);
            }
            if (!fn_values) {
                fn_values = intercept::client::host::functions.get_unary_function_typed("values"sv, "HASHMAP"sv);
            }

            std::vector<std::pair<std::string, DbValue>> entries;
            if (fn_keys && fn_values) {
                game_value keys_gv = intercept::client::host::functions.invoke_raw_unary(fn_keys, gv);
                game_value vals_gv = intercept::client::host::functions.invoke_raw_unary(fn_values, gv);
                if (keys_gv.type_enum() == game_data_type::ARRAY &&
                    vals_gv.type_enum() == game_data_type::ARRAY) {
                    const auto& k_arr = keys_gv.to_array();
                    const auto& v_arr = vals_gv.to_array();
                    const std::size_t n = std::min(k_arr.size(), v_arr.size());
                    entries.reserve(n);
                    for (std::size_t i = 0; i < n; ++i) {
                        std::string k = (k_arr[i].type_enum() == game_data_type::STRING)
                            ? static_cast<std::string>(k_arr[i])
                            : game_value_to_db(k_arr[i], depth + 1).to_plain_string();
                        entries.emplace_back(std::move(k), game_value_to_db(v_arr[i], depth + 1));
                    }
                }
            }
            return DbValue::make_map(std::move(entries));
        }

        default: {
            if (gv.is_null()) {
                return DbValue::make_null();
            }
            return DbValue::make_string(static_cast<std::string>(intercept::sqf::str(gv)));
        }
    }
}

game_value db_to_game_value(const DbValue& val, bool null_as_empty) {
    switch (val.type) {
        case DbValue::Type::Null:
            if (null_as_empty) {
                return game_value("");
            }
            return game_value(intercept::sqf::obj_null());

        case DbValue::Type::Bool:
            return game_value(val.bool_val);

        case DbValue::Type::Int64:
            if (std::llabs(val.int_val) > kSqfExactIntLimit) {
                return game_value(std::to_string(val.int_val));
            }
            return game_value(static_cast<float>(val.int_val));

        case DbValue::Type::Double:
            return game_value(static_cast<float>(val.double_val));

        case DbValue::Type::String:
            return game_value(val.str_val);

        case DbValue::Type::DateTime: {
            auto_array<game_value> arr;
            if (val.dt_val.kind == DbDateTime::Kind::Date) {
                arr.reserve(3);
                arr.push_back(static_cast<float>(val.dt_val.year));
                arr.push_back(static_cast<float>(val.dt_val.month));
                arr.push_back(static_cast<float>(val.dt_val.day));
            } else if (val.dt_val.kind == DbDateTime::Kind::Time) {
                arr.reserve(3);
                arr.push_back(static_cast<float>(val.dt_val.hour));
                arr.push_back(static_cast<float>(val.dt_val.minute));
                arr.push_back(static_cast<float>(val.dt_val.second));
            } else {
                arr.reserve(6);
                arr.push_back(static_cast<float>(val.dt_val.year));
                arr.push_back(static_cast<float>(val.dt_val.month));
                arr.push_back(static_cast<float>(val.dt_val.day));
                arr.push_back(static_cast<float>(val.dt_val.hour));
                arr.push_back(static_cast<float>(val.dt_val.minute));
                arr.push_back(static_cast<float>(val.dt_val.second));
            }
            return game_value(std::move(arr));
        }

        case DbValue::Type::Array: {
            auto_array<game_value> arr;
            arr.reserve(val.array_val.size());
            for (const auto& elem : val.array_val) {
                arr.push_back(db_to_game_value(elem, null_as_empty));
            }
            return game_value(std::move(arr));
        }

        case DbValue::Type::Map: {
            auto_array<game_value> keys;
            auto_array<game_value> vals;
            keys.reserve(val.map_val.size());
            vals.reserve(val.map_val.size());
            for (const auto& kv : val.map_val) {
                keys.push_back(kv.first);
                vals.push_back(db_to_game_value(kv.second, null_as_empty));
            }
            return make_engine_hashmap(std::move(keys), std::move(vals));
        }
    }
    return game_value();
}

game_value db_result_to_game_value(const DbResult& res) {
    if (!res.ok) {
        auto_array<game_value> err_arr;
        err_arr.reserve(2);
        err_arr.push_back(false);
        err_arr.push_back(res.error);
        return game_value(std::move(err_arr));
    }

    auto_array<game_value> rows_gv;
    rows_gv.reserve(res.rows.size());

    if (res.return_as_map) {
        for (const auto& row : res.rows) {
            auto_array<game_value> keys;
            auto_array<game_value> vals;
            keys.reserve(row.size());
            vals.reserve(row.size());
            for (std::size_t c = 0; c < row.size(); ++c) {
                const std::string col_key = (c < res.columns.size() && !res.columns[c].empty())
                    ? res.columns[c]
                    : ("col_" + std::to_string(c));
                keys.push_back(col_key);
                vals.push_back(db_to_game_value(row[c], false));
            }
            rows_gv.push_back(make_engine_hashmap(std::move(keys), std::move(vals)));
        }
    } else {
        for (const auto& row : res.rows) {
            auto_array<game_value> row_gv;
            row_gv.reserve(row.size());
            for (const auto& cell : row) {
                row_gv.push_back(db_to_game_value(cell, false));
            }
            rows_gv.push_back(game_value(std::move(row_gv)));
        }
    }

    auto_array<game_value> cols_gv;
    cols_gv.reserve(res.columns.size());
    for (const auto& col : res.columns) {
        cols_gv.push_back(col);
    }

    auto_array<game_value> meta_keys;
    auto_array<game_value> meta_vals;
    meta_keys.reserve(6);
    meta_vals.reserve(6);

    meta_keys.push_back("affectedRows");
    meta_vals.push_back(static_cast<float>(res.affected_rows));

    meta_keys.push_back("insertId");
    meta_vals.push_back(std::to_string(res.insert_id));

    meta_keys.push_back("insertIdNum");
    meta_vals.push_back((res.insert_id <= static_cast<uint64_t>(kSqfExactIntLimit))
        ? game_value(static_cast<float>(res.insert_id))
        : game_value(std::to_string(res.insert_id)));

    meta_keys.push_back("rowCount");
    meta_vals.push_back(static_cast<float>(res.rows.size()));

    meta_keys.push_back("durationMs");
    meta_vals.push_back(static_cast<float>(res.duration_ms));

    meta_keys.push_back("columns");
    meta_vals.push_back(game_value(std::move(cols_gv)));

    auto_array<game_value> out;
    out.reserve(3);
    out.push_back(true);
    out.push_back(game_value(std::move(rows_gv)));
    out.push_back(make_engine_hashmap(std::move(meta_keys), std::move(meta_vals)));
    return game_value(std::move(out));
}

game_value engine_stats_to_game_value(const EngineStats& s, std::size_t pending_callbacks) {
    auto_array<game_value> keys;
    auto_array<game_value> vals;
    keys.reserve(16);
    vals.reserve(16);

    auto add = [&](const char* k, game_value v) {
        keys.push_back(k);
        vals.push_back(std::move(v));
    };

    add("version", s.version);
    add("configLoaded", s.config_loaded);
    add("locked", s.locked);
    add("uptimeSeconds", static_cast<float>(s.uptime_seconds));
    add("workerThreads", static_cast<float>(s.worker_threads));
    add("pendingTasks", static_cast<float>(s.pending_tasks));
    add("pendingTickets", static_cast<float>(s.pending_tickets));
    add("pendingCallbacks", static_cast<float>(pending_callbacks));
    add("profileCount", static_cast<float>(s.profile_count));
    add("protocolCount", static_cast<float>(s.protocol_count));

    if (s.has_pool) {
        add("poolIdle", static_cast<float>(s.pool.idle_connections));
        add("poolActive", static_cast<float>(s.pool.active_connections));
        add("poolMax", static_cast<float>(s.pool.max_connections));
        add("queriesTotal", static_cast<float>(s.pool.queries_total));
        add("queriesFailed", static_cast<float>(s.pool.queries_failed));
        const double avg = (s.pool.queries_total > 0)
            ? (s.pool.total_latency_ms / static_cast<double>(s.pool.queries_total))
            : 0.0;
        add("avgLatencyMs", static_cast<float>(avg));
    }

    return make_engine_hashmap(std::move(keys), std::move(vals));
}

} // namespace extdb4
