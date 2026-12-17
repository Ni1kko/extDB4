#include "intercept/sqf_convert.hpp"

#include <cmath>
#include <cstdlib>

namespace extdb4 {

using namespace intercept::types;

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
            const auto& hm = gv.to_hashmap();
            std::vector<std::pair<std::string, DbValue>> entries;
            hm.for_each([&](const auto& pair) {
                std::string k;
                if (pair.key.type_enum() == game_data_type::STRING) {
                    k = static_cast<std::string>(pair.key);
                } else {
                    k = game_value_to_db(pair.key, depth + 1).to_plain_string();
                }
                entries.emplace_back(std::move(k), game_value_to_db(pair.value, depth + 1));
            });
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
            // Preserve 64-bit precision (e.g. SteamID64, BIGINT) as string when exceeding Arma's 24-bit float mantissa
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
            rv_hashmap hm;
            for (const auto& kv : val.map_val) {
                hm[game_value(kv.first)] = db_to_game_value(kv.second, null_as_empty);
            }
            return game_value(std::move(hm));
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
            rv_hashmap hm;
            for (std::size_t c = 0; c < row.size(); ++c) {
                const std::string col_key = (c < res.columns.size() && !res.columns[c].empty())
                    ? res.columns[c]
                    : ("col_" + std::to_string(c));
                hm[game_value(col_key)] = db_to_game_value(row[c], false);
            }
            rows_gv.push_back(game_value(std::move(hm)));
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

    rv_hashmap meta;
    meta[game_value("affectedRows")] = static_cast<float>(res.affected_rows);
    meta[game_value("insertId")] = std::to_string(res.insert_id);
    meta[game_value("insertIdNum")] = (res.insert_id <= static_cast<uint64_t>(kSqfExactIntLimit))
        ? game_value(static_cast<float>(res.insert_id))
        : game_value(std::to_string(res.insert_id));
    meta[game_value("rowCount")] = static_cast<float>(res.rows.size());
    meta[game_value("durationMs")] = static_cast<float>(res.duration_ms);

    auto_array<game_value> cols_gv;
    cols_gv.reserve(res.columns.size());
    for (const auto& col : res.columns) {
        cols_gv.push_back(col);
    }
    meta[game_value("columns")] = game_value(std::move(cols_gv));

    auto_array<game_value> out;
    out.reserve(3);
    out.push_back(true);
    out.push_back(game_value(std::move(rows_gv)));
    out.push_back(game_value(std::move(meta)));
    return game_value(std::move(out));
}

game_value engine_stats_to_game_value(const EngineStats& s, std::size_t pending_callbacks) {
    rv_hashmap hm;
    hm[game_value("version")] = s.version;
    hm[game_value("configLoaded")] = s.config_loaded;
    hm[game_value("locked")] = s.locked;
    hm[game_value("uptimeSeconds")] = static_cast<float>(s.uptime_seconds);
    hm[game_value("workerThreads")] = static_cast<float>(s.worker_threads);
    hm[game_value("pendingTasks")] = static_cast<float>(s.pending_tasks);
    hm[game_value("pendingTickets")] = static_cast<float>(s.pending_tickets);
    hm[game_value("pendingCallbacks")] = static_cast<float>(pending_callbacks);
    hm[game_value("profileCount")] = static_cast<float>(s.profile_count);
    hm[game_value("protocolCount")] = static_cast<float>(s.protocol_count);

    if (s.has_pool) {
        hm[game_value("poolIdle")] = static_cast<float>(s.pool.idle_connections);
        hm[game_value("poolActive")] = static_cast<float>(s.pool.active_connections);
        hm[game_value("poolMax")] = static_cast<float>(s.pool.max_connections);
        hm[game_value("queriesTotal")] = static_cast<float>(s.pool.queries_total);
        hm[game_value("queriesFailed")] = static_cast<float>(s.pool.queries_failed);
        const double avg = (s.pool.queries_total > 0)
            ? (s.pool.total_latency_ms / static_cast<double>(s.pool.queries_total))
            : 0.0;
        hm[game_value("avgLatencyMs")] = static_cast<float>(avg);
    }
    return game_value(std::move(hm));
}

} // namespace extdb4
