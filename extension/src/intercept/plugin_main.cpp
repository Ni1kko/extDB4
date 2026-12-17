#include "core/md5.hpp"
#include "core/string_utils.hpp"
#include "core/version.hpp"
#include "intercept/sqf_convert.hpp"
#include "protocols/protocol_manager.hpp"

#ifndef INTERCEPT_NO_SQF
#define INTERCEPT_NO_SQF
#endif
#include <intercept.hpp>
#include <client/sqf/core.hpp>

#include <atomic>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
EXTERN_C IMAGE_DOS_HEADER __ImageBase;
#else
#include <dlfcn.h>
#endif

namespace {

using namespace intercept;
using namespace intercept::types;
using namespace extdb4;

std::filesystem::path g_module_dir;
std::unique_ptr<ExtEngine> g_engine;
std::mutex g_init_mutex;

// Async callback state owned strictly by Arma main thread for game_value safety
struct PendingSqfCallback {
    uint64_t mission_epoch = 0;
    game_value callback_code;
    game_value context;
    bool has_context = false;
};

struct ReadyCallback {
    uint64_t id = 0;
    uint64_t mission_epoch = 0;
    DbResult result;
};

std::atomic<uint64_t> g_mission_epoch{1};
std::atomic<uint64_t> g_next_cb_id{1};
std::unordered_map<uint64_t, PendingSqfCallback> g_pending_callbacks; // Main thread only

std::mutex g_ready_mutex;
std::deque<ReadyCallback> g_ready_callbacks;

// Registered SQF command handles (kept alive for lifetime of plugin)
struct RegisteredHandles {
    // Legacy extDB4 compatible commands
    registered_sqf_function version;
    registered_sqf_function locked;
    registered_sqf_function lock;
    registered_sqf_function reset;
    registered_sqf_function set_profile;
    registered_sqf_function set_profile_protocol;
    registered_sqf_function add_protocol;
    registered_sqf_function uptime;
    registered_sqf_function local_time;
    registered_sqf_function local_time_offset;
    registered_sqf_function date_add;
    registered_sqf_function fire_and_forget;
    registered_sqf_function async_query;
    registered_sqf_function query;
    registered_sqf_function query_new;
    registered_sqf_function single_part;
    registered_sqf_function multi_part;
    registered_sqf_function random_string;
    registered_sqf_function shutdown;
    registered_sqf_function number_to_ordinal;

    // Modern native Intercept v2 commands (zero 10KB cap, native Arrays & HashMaps, real callbacks)
    registered_sqf_function db_query_str;
    registered_sqf_function db_query_arr;
    registered_sqf_function db_query_map_str;
    registered_sqf_function db_query_map_arr;
    registered_sqf_function db_execute_str;
    registered_sqf_function db_execute_arr;
    registered_sqf_function db_async;
    registered_sqf_function db_async_map;
    registered_sqf_function db_async_ticket_str;
    registered_sqf_function db_async_ticket_arr;
    registered_sqf_function db_is_ready;
    registered_sqf_function db_fetch;
    registered_sqf_function db_transaction;
    registered_sqf_function db_ping;
    registered_sqf_function db_stats;
    registered_sqf_function db_reload_custom;
    registered_sqf_function db_escape;
    registered_sqf_function db_beguid;
};

RegisteredHandles g_handles;

std::filesystem::path detect_module_directory() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH * 4] = {};
    DWORD len = GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), buf,
                                   static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
    if (len > 0) {
        return std::filesystem::path(buf).parent_path();
    }
    return std::filesystem::current_path();
#else
    Dl_info info{};
    if (dladdr(reinterpret_cast<const void*>(&detect_module_directory), &info) != 0 && info.dli_fname) {
        return std::filesystem::path(info.dli_fname).parent_path();
    }
    return std::filesystem::current_path();
#endif
}

ExtEngine& ensure_engine() {
    std::lock_guard<std::mutex> lock(g_init_mutex);
    if (!g_engine) {
        if (g_module_dir.empty()) {
            g_module_dir = detect_module_directory();
        }
        g_engine = std::make_unique<ExtEngine>();
        g_engine->initialize(g_module_dir);
    }
    return *g_engine;
}

void clear_mission_callbacks() {
    g_mission_epoch.fetch_add(1, std::memory_order_acq_rel);
    g_pending_callbacks.clear();
    std::lock_guard<std::mutex> lock(g_ready_mutex);
    g_ready_callbacks.clear();
}

// Helper to parse [queryOrCall, optionalParams] from an SQF Array argument
bool unpack_query_array(const game_value& arr_gv, std::string& query_out, DbValue& params_out, std::string& err_out) {
    const auto& arr = arr_gv.to_array();
    if (arr.empty()) {
        err_out = "Empty query array";
        return false;
    }
    if (arr[0].type_enum() != game_data_type::STRING) {
        err_out = "First element of query array must be SQL string or SQL_CUSTOM call name";
        return false;
    }
    query_out = static_cast<std::string>(arr[0]);
    if (arr.size() >= 2 && !arr[1].is_nil()) {
        params_out = game_value_to_db(arr[1]);
    } else {
        params_out = DbValue::make_null();
    }
    return true;
}

game_value dispatch_async_with_callback(game_value_parameter left_arg, game_value_parameter right_arg, bool force_map) {
    ExtEngine& eng = ensure_engine();
    const std::string proto = static_cast<std::string>(left_arg);
    const auto& arr = right_arg.to_array();

    // Accepted forms:
    //   [sqlOrCall, params, callbackCode]
    //   [sqlOrCall, params, callbackCode, extraContext]
    //   [sqlOrCall, callbackCode] (zero params shorthand)
    if (arr.size() < 2 || arr[0].type_enum() != game_data_type::STRING) {
        return false;
    }

    const std::string query_or_call = static_cast<std::string>(arr[0]);
    DbValue params = DbValue::make_null();
    game_value cb_code;
    game_value ctx;
    bool has_ctx = false;

    if (arr.size() == 2 && arr[1].type_enum() == game_data_type::CODE) {
        cb_code = arr[1];
    } else if (arr.size() >= 3 && arr[2].type_enum() == game_data_type::CODE) {
        params = game_value_to_db(arr[1]);
        cb_code = arr[2];
        if (arr.size() >= 4) {
            ctx = arr[3];
            has_ctx = true;
        }
    } else {
        return false;
    }

    const uint64_t cb_id = g_next_cb_id.fetch_add(1, std::memory_order_relaxed);
    const uint64_t epoch = g_mission_epoch.load(std::memory_order_acquire);

    PendingSqfCallback pending;
    pending.mission_epoch = epoch;
    pending.callback_code = cb_code;
    pending.context = ctx;
    pending.has_context = has_ctx;
    g_pending_callbacks.emplace(cb_id, std::move(pending));

    const bool posted = eng.query_async_callback(
        proto, query_or_call, params, force_map,
        [cb_id, epoch](DbResult res) {
            std::lock_guard<std::mutex> lock(g_ready_mutex);
            g_ready_callbacks.push_back(ReadyCallback{cb_id, epoch, std::move(res)});
        });

    if (!posted) {
        g_pending_callbacks.erase(cb_id);
        return false;
    }
    return true;
}

// =========================================================================
// Legacy extDB4 SQF Commands (Bug-Fixed & Preserved for Backward Compat)
// =========================================================================

game_value cmd_version() {
    return EXTDB4_VERSION;
}

game_value cmd_locked() {
    return ensure_engine().is_locked();
}

game_value cmd_lock(game_value_parameter left_arg, game_value_parameter right_arg) {
    return ensure_engine().set_lock(static_cast<std::string>(left_arg), static_cast<bool>(right_arg));
}

game_value cmd_reset() {
    clear_mission_callbacks();
    return ensure_engine().reset();
}

game_value cmd_set_profile(game_value_parameter right_arg) {
    const std::string profile = static_cast<std::string>(right_arg);
    std::string err;
    return ensure_engine().connect_profile(profile, profile, err);
}

game_value cmd_set_profile_protocol(game_value_parameter left_arg, game_value_parameter right_arg) {
    const std::string db_id = static_cast<std::string>(left_arg);
    const auto& params = right_arg.to_array();
    std::string err;
    if (params.size() == 3) {
        return ensure_engine().add_protocol(
            db_id, static_cast<std::string>(params[0]),
            static_cast<std::string>(params[1]),
            static_cast<std::string>(params[2]), err);
    }
    if (params.size() == 2) {
        return ensure_engine().add_protocol(
            db_id, static_cast<std::string>(params[0]),
            static_cast<std::string>(params[1]), "", err);
    }
    return false;
}

game_value cmd_add_protocol(game_value_parameter left_arg, game_value_parameter right_arg) {
    std::string err;
    // Matches README usage: "Unique_ProtocolName" addDatabaseProtocol "LOG"
    return ensure_engine().add_protocol(
        "", static_cast<std::string>(right_arg),
        static_cast<std::string>(left_arg), "", err);
}

game_value cmd_uptime(game_value_parameter right_arg) {
    return ensure_engine().get_uptime(static_cast<std::string>(right_arg));
}

game_value cmd_local_time() {
    return ensure_engine().get_local_time();
}

game_value cmd_local_time_offset(game_value_parameter right_arg) {
    return ensure_engine().get_local_time(static_cast<std::string>(right_arg));
}

game_value cmd_date_add(game_value_parameter left_arg, game_value_parameter right_arg) {
    return ensure_engine().get_date_add(static_cast<std::string>(left_arg), static_cast<std::string>(right_arg));
}

game_value cmd_legacy_query(game_value_parameter left_arg, game_value_parameter right_arg) {
    return ensure_engine().legacy_query_sync(
        static_cast<std::string>(left_arg), static_cast<std::string>(right_arg), true);
}

game_value cmd_legacy_query_new(game_value_parameter left_arg, game_value_parameter right_arg) {
    return ensure_engine().legacy_query_sync(
        static_cast<std::string>(left_arg), static_cast<std::string>(right_arg), false);
}

game_value cmd_legacy_fire_and_forget(game_value_parameter left_arg, game_value_parameter right_arg) {
    return ensure_engine().legacy_fire_and_forget(
        static_cast<std::string>(left_arg), static_cast<std::string>(right_arg));
}

game_value cmd_legacy_async_query(game_value_parameter left_arg, game_value_parameter right_arg) {
    return ensure_engine().legacy_query_async(
        static_cast<std::string>(left_arg), static_cast<std::string>(right_arg));
}

game_value cmd_single_part_msg(game_value_parameter right_arg) {
    return ensure_engine().legacy_fetch_single_part(static_cast<std::string>(right_arg));
}

game_value cmd_multi_part_msg(game_value_parameter right_arg) {
    return ensure_engine().legacy_fetch_multi_part(static_cast<std::string>(right_arg));
}

game_value cmd_random_string(game_value_parameter right_arg) {
    const int n = static_cast<int>(static_cast<float>(right_arg));
    const std::size_t len = (n > 0) ? static_cast<std::size_t>(n) : 8;
    return ensure_engine().generate_unique_random_string(len);
}

game_value cmd_shutdown() {
    ExtEngine& eng = ensure_engine();
    if (eng.is_locked()) return false;
    clear_mission_callbacks();
    eng.shutdown();
    return true;
}

game_value cmd_number_to_ordinal(game_value_parameter right_arg) {
    const int n = static_cast<int>(static_cast<float>(right_arg));
    return number_to_ordinal(n > 0 ? static_cast<std::size_t>(n) : 0);
}

// =========================================================================
// Modern Native Intercept v2 SQF Commands
// =========================================================================

game_value cmd_db_query_str(game_value_parameter left_arg, game_value_parameter right_arg) {
    DbResult res = ensure_engine().query_sync(
        static_cast<std::string>(left_arg),
        static_cast<std::string>(right_arg),
        DbValue::make_null(), false);
    return db_result_to_game_value(res);
}

game_value cmd_db_query_arr(game_value_parameter left_arg, game_value_parameter right_arg) {
    std::string q;
    DbValue params;
    std::string err;
    if (!unpack_query_array(right_arg, q, params, err)) {
        return db_result_to_game_value(DbResult::failure(err));
    }
    DbResult res = ensure_engine().query_sync(static_cast<std::string>(left_arg), q, params, false);
    return db_result_to_game_value(res);
}

game_value cmd_db_query_map_str(game_value_parameter left_arg, game_value_parameter right_arg) {
    DbResult res = ensure_engine().query_sync(
        static_cast<std::string>(left_arg),
        static_cast<std::string>(right_arg),
        DbValue::make_null(), true);
    return db_result_to_game_value(res);
}

game_value cmd_db_query_map_arr(game_value_parameter left_arg, game_value_parameter right_arg) {
    std::string q;
    DbValue params;
    std::string err;
    if (!unpack_query_array(right_arg, q, params, err)) {
        return db_result_to_game_value(DbResult::failure(err));
    }
    DbResult res = ensure_engine().query_sync(static_cast<std::string>(left_arg), q, params, true);
    return db_result_to_game_value(res);
}

game_value cmd_db_execute_str(game_value_parameter left_arg, game_value_parameter right_arg) {
    return ensure_engine().execute_fire_and_forget(
        static_cast<std::string>(left_arg),
        static_cast<std::string>(right_arg),
        DbValue::make_null());
}

game_value cmd_db_execute_arr(game_value_parameter left_arg, game_value_parameter right_arg) {
    std::string q;
    DbValue params;
    std::string err;
    if (!unpack_query_array(right_arg, q, params, err)) {
        return false;
    }
    return ensure_engine().execute_fire_and_forget(static_cast<std::string>(left_arg), q, params);
}

game_value cmd_db_async(game_value_parameter left_arg, game_value_parameter right_arg) {
    return dispatch_async_with_callback(left_arg, right_arg, false);
}

game_value cmd_db_async_map(game_value_parameter left_arg, game_value_parameter right_arg) {
    return dispatch_async_with_callback(left_arg, right_arg, true);
}

game_value cmd_db_async_ticket_str(game_value_parameter left_arg, game_value_parameter right_arg) {
    return ensure_engine().query_async_ticket(
        static_cast<std::string>(left_arg),
        static_cast<std::string>(right_arg),
        DbValue::make_null(), false);
}

game_value cmd_db_async_ticket_arr(game_value_parameter left_arg, game_value_parameter right_arg) {
    std::string q;
    DbValue params;
    std::string err;
    if (!unpack_query_array(right_arg, q, params, err)) {
        return "";
    }
    bool force_map = false;
    const auto& arr = right_arg.to_array();
    if (arr.size() >= 3 && arr[2].type_enum() == game_data_type::BOOL) {
        force_map = static_cast<bool>(arr[2]);
    }
    return ensure_engine().query_async_ticket(static_cast<std::string>(left_arg), q, params, force_map);
}

game_value cmd_db_is_ready(game_value_parameter right_arg) {
    return ensure_engine().is_ticket_ready(static_cast<std::string>(right_arg));
}

game_value cmd_db_fetch(game_value_parameter right_arg) {
    DbResult res;
    if (!ensure_engine().fetch_ticket(static_cast<std::string>(right_arg), res)) {
        return auto_array<game_value>{};
    }
    return db_result_to_game_value(res);
}

game_value cmd_db_transaction(game_value_parameter left_arg, game_value_parameter right_arg) {
    const std::string target = static_cast<std::string>(left_arg);
    const auto& items = right_arg.to_array();
    if (items.empty()) {
        return db_result_to_game_value(DbResult::failure("Empty transaction array"));
    }

    std::vector<StatementSpec> specs;
    specs.reserve(items.size());
    for (const auto& item : items) {
        StatementSpec st;
        if (item.type_enum() == game_data_type::STRING) {
            st.sql = static_cast<std::string>(item);
            st.use_prepared = false;
        } else if (item.type_enum() == game_data_type::ARRAY) {
            const auto& sub = item.to_array();
            if (sub.empty() || sub[0].type_enum() != game_data_type::STRING) {
                return db_result_to_game_value(DbResult::failure("Invalid statement inside dbTransaction"));
            }
            st.sql = static_cast<std::string>(sub[0]);
            if (sub.size() >= 2 && sub[1].type_enum() == game_data_type::ARRAY) {
                DbValue arr_val = game_value_to_db(sub[1]);
                st.params = std::move(arr_val.array_val);
                st.use_prepared = true;
            } else {
                st.use_prepared = false;
            }
        } else {
            return db_result_to_game_value(DbResult::failure("Invalid element type inside dbTransaction"));
        }
        specs.push_back(std::move(st));
    }

    DbResult res = ensure_engine().transaction_sync(target, specs);
    return db_result_to_game_value(res);
}

game_value cmd_db_ping(game_value_parameter right_arg) {
    std::string err;
    return ensure_engine().ping_profile(static_cast<std::string>(right_arg), err);
}

game_value cmd_db_stats(game_value_parameter right_arg) {
    const std::string target = static_cast<std::string>(right_arg);
    const EngineStats s = ensure_engine().stats(target);
    return engine_stats_to_game_value(s, g_pending_callbacks.size());
}

game_value cmd_db_reload_custom(game_value_parameter right_arg) {
    std::string err;
    return ensure_engine().reload_custom_protocol(static_cast<std::string>(right_arg), err);
}

game_value cmd_db_escape(game_value_parameter left_arg, game_value_parameter right_arg) {
    std::string err;
    return ensure_engine().escape_string(
        static_cast<std::string>(left_arg), static_cast<std::string>(right_arg), err);
}

game_value cmd_db_beguid(game_value_parameter right_arg) {
    return steamid64_to_beguid(static_cast<std::string>(right_arg));
}

void register_all_sqf_commands() {
    // Legacy extDB4 command bindings
    g_handles.version = client::host::register_sqf_command(
        "getDatabaseVersion", "Returns extDB4 version string",
        userFunctionWrapper<cmd_version>, game_data_type::STRING);
    g_handles.locked = client::host::register_sqf_command(
        "getDatabaseLock", "Returns true if extDB4 is locked",
        userFunctionWrapper<cmd_locked>, game_data_type::BOOL);
    g_handles.lock = client::host::register_sqf_command(
        "setDatabaseLock", "Locks or unlocks extDB4 with a secret code",
        userFunctionWrapper<cmd_lock>, game_data_type::BOOL, game_data_type::STRING, game_data_type::BOOL);
    g_handles.reset = client::host::register_sqf_command(
        "resetDatabaseLock", "Resets extDB4 pools and protocols if unlocked and enabled in config",
        userFunctionWrapper<cmd_reset>, game_data_type::BOOL);
    g_handles.set_profile = client::host::register_sqf_command(
        "setDatabaseProfile", "Connects a database profile from extdb4-conf.ini",
        userFunctionWrapper<cmd_set_profile>, game_data_type::BOOL, game_data_type::STRING);
    g_handles.set_profile_protocol = client::host::register_sqf_command(
        "setDatabaseProfileProtocol", "Attaches a protocol (SQL / SQL_CUSTOM) to a connected profile",
        userFunctionWrapper<cmd_set_profile_protocol>, game_data_type::BOOL, game_data_type::STRING, game_data_type::ARRAY);
    g_handles.add_protocol = client::host::register_sqf_command(
        "addDatabaseProtocol", "Registers a standalone protocol (e.g. LOG)",
        userFunctionWrapper<cmd_add_protocol>, game_data_type::BOOL, game_data_type::STRING, game_data_type::STRING);
    g_handles.uptime = client::host::register_sqf_command(
        "getDatabaseUpTime", "Returns extDB4 uptime in SECONDS, MINUTES, or HOURS",
        userFunctionWrapper<cmd_uptime>, game_data_type::STRING, game_data_type::STRING);
    g_handles.local_time = client::host::register_sqf_command(
        "getDatabaseLocalTime", "Returns server local time as legacy SQF string",
        userFunctionWrapper<cmd_local_time>, game_data_type::STRING);
    g_handles.local_time_offset = client::host::register_sqf_command(
        "getDatabaseLocalTime", "Returns server local time with hour or array offset",
        userFunctionWrapper<cmd_local_time_offset>, game_data_type::STRING, game_data_type::STRING);
    g_handles.date_add = client::host::register_sqf_command(
        "getDatabaseDateAdd", "Adds [days,hours,mins,secs] to [Y,M,D,H,M,S]",
        userFunctionWrapper<cmd_date_add>, game_data_type::STRING, game_data_type::STRING, game_data_type::STRING);
    g_handles.fire_and_forget = client::host::register_sqf_command(
        "databaseFireAndForget", "Queues an async query with no response",
        userFunctionWrapper<cmd_legacy_fire_and_forget>, game_data_type::BOOL, game_data_type::STRING, game_data_type::STRING);
    g_handles.async_query = client::host::register_sqf_command(
        "databaseAsyncQuery", "Queues a legacy async query and returns ticket string",
        userFunctionWrapper<cmd_legacy_async_query>, game_data_type::STRING, game_data_type::STRING, game_data_type::STRING);
    g_handles.query = client::host::register_sqf_command(
        "databaseQuery", "Runs a legacy synchronous query returning [1,rows] string",
        userFunctionWrapper<cmd_legacy_query>, game_data_type::STRING, game_data_type::STRING, game_data_type::STRING);
    g_handles.query_new = client::host::register_sqf_command(
        "databaseQueryNew", "Runs a legacy synchronous query returning raw rows string",
        userFunctionWrapper<cmd_legacy_query_new>, game_data_type::STRING, game_data_type::STRING, game_data_type::STRING);
    g_handles.single_part = client::host::register_sqf_command(
        "getDatabaseSinglePartMessage", "Fetches a legacy async query result",
        userFunctionWrapper<cmd_single_part_msg>, game_data_type::STRING, game_data_type::STRING);
    g_handles.multi_part = client::host::register_sqf_command(
        "getDatabaseMultiPartMessage", "Fetches next chunk of a legacy multipart async result",
        userFunctionWrapper<cmd_multi_part_msg>, game_data_type::STRING, game_data_type::STRING);
    g_handles.random_string = client::host::register_sqf_command(
        "getDatabaseRandomString", "Generates a cryptographically seeded unique random token",
        userFunctionWrapper<cmd_random_string>, game_data_type::STRING, game_data_type::SCALAR);
    g_handles.shutdown = client::host::register_sqf_command(
        "databaseShutdown", "Cleanly shuts down extDB4 pools and worker threads if unlocked",
        userFunctionWrapper<cmd_shutdown>, game_data_type::BOOL);
    g_handles.number_to_ordinal = client::host::register_sqf_command(
        "numberToOrdinal", "Formats an integer as an English ordinal string (1st, 2nd, 3rd)",
        userFunctionWrapper<cmd_number_to_ordinal>, game_data_type::STRING, game_data_type::SCALAR);

    // Modern native Intercept v2 commands (direct game_value Arrays & HashMaps, zero size cap)
    g_handles.db_query_str = client::host::register_sqf_command(
        "dbQuery", "Executes a sync SQL or SQL_CUSTOM query returning native [ok, rows, meta]",
        userFunctionWrapper<cmd_db_query_str>, game_data_type::ARRAY, game_data_type::STRING, game_data_type::STRING);
    g_handles.db_query_arr = client::host::register_sqf_command(
        "dbQuery", "Executes a parameterized sync SQL or SQL_CUSTOM query returning native [ok, rows, meta]",
        userFunctionWrapper<cmd_db_query_arr>, game_data_type::ARRAY, game_data_type::STRING, game_data_type::ARRAY);
    g_handles.db_query_map_str = client::host::register_sqf_command(
        "dbQueryMap", "Executes a sync query returning rows as native SQF HashMaps keyed by column name",
        userFunctionWrapper<cmd_db_query_map_str>, game_data_type::ARRAY, game_data_type::STRING, game_data_type::STRING);
    g_handles.db_query_map_arr = client::host::register_sqf_command(
        "dbQueryMap", "Executes a parameterized sync query returning rows as native SQF HashMaps",
        userFunctionWrapper<cmd_db_query_map_arr>, game_data_type::ARRAY, game_data_type::STRING, game_data_type::ARRAY);
    g_handles.db_execute_str = client::host::register_sqf_command(
        "dbExecute", "Queues a fire-and-forget async SQL or SQL_CUSTOM query",
        userFunctionWrapper<cmd_db_execute_str>, game_data_type::BOOL, game_data_type::STRING, game_data_type::STRING);
    g_handles.db_execute_arr = client::host::register_sqf_command(
        "dbExecute", "Queues a parameterized fire-and-forget async SQL or SQL_CUSTOM query",
        userFunctionWrapper<cmd_db_execute_arr>, game_data_type::BOOL, game_data_type::STRING, game_data_type::ARRAY);
    g_handles.db_async = client::host::register_sqf_command(
        "dbAsync", "Runs an async query and invokes SQF callback on main thread with [ok, rows, meta, ctx]",
        userFunctionWrapper<cmd_db_async>, game_data_type::BOOL, game_data_type::STRING, game_data_type::ARRAY);
    g_handles.db_async_map = client::host::register_sqf_command(
        "dbAsyncMap", "Runs an async query returning HashMap rows to an SQF callback on main thread",
        userFunctionWrapper<cmd_db_async_map>, game_data_type::BOOL, game_data_type::STRING, game_data_type::ARRAY);
    g_handles.db_async_ticket_str = client::host::register_sqf_command(
        "dbAsyncQuery", "Queues an async query and returns a native pollable ticket ID",
        userFunctionWrapper<cmd_db_async_ticket_str>, game_data_type::STRING, game_data_type::STRING, game_data_type::STRING);
    g_handles.db_async_ticket_arr = client::host::register_sqf_command(
        "dbAsyncQuery", "Queues a parameterized async query and returns a native pollable ticket ID",
        userFunctionWrapper<cmd_db_async_ticket_arr>, game_data_type::STRING, game_data_type::STRING, game_data_type::ARRAY);
    g_handles.db_is_ready = client::host::register_sqf_command(
        "dbIsReady", "Returns true when a dbAsyncQuery ticket has completed",
        userFunctionWrapper<cmd_db_is_ready>, game_data_type::BOOL, game_data_type::STRING);
    g_handles.db_fetch = client::host::register_sqf_command(
        "dbFetch", "Fetches completed native [ok, rows, meta] for a dbAsyncQuery ticket (or [] if pending)",
        userFunctionWrapper<cmd_db_fetch>, game_data_type::ARRAY, game_data_type::STRING);
    g_handles.db_transaction = client::host::register_sqf_command(
        "dbTransaction", "Executes an array of [sql, params] statements inside an atomic SQL transaction",
        userFunctionWrapper<cmd_db_transaction>, game_data_type::ARRAY, game_data_type::STRING, game_data_type::ARRAY);
    g_handles.db_ping = client::host::register_sqf_command(
        "dbPing", "Health-checks a connected database profile or protocol",
        userFunctionWrapper<cmd_db_ping>, game_data_type::BOOL, game_data_type::STRING);
    g_handles.db_stats = client::host::register_sqf_command(
        "dbStats", "Returns an SQF HashMap of pool and query metrics",
        userFunctionWrapper<cmd_db_stats>, game_data_type::HASHMAP, game_data_type::STRING);
    g_handles.db_reload_custom = client::host::register_sqf_command(
        "dbReloadCustom", "Hot-reloads a SQL_CUSTOM template INI file while unlocked",
        userFunctionWrapper<cmd_db_reload_custom>, game_data_type::BOOL, game_data_type::STRING);
    g_handles.db_escape = client::host::register_sqf_command(
        "dbEscape", "Escapes a string using MariaDB mysql_real_escape_string",
        userFunctionWrapper<cmd_db_escape>, game_data_type::STRING, game_data_type::STRING, game_data_type::STRING);
    g_handles.db_beguid = client::host::register_sqf_command(
        "dbBeguid", "Converts a SteamID64 string into a BattlEye GUID",
        userFunctionWrapper<cmd_db_beguid>, game_data_type::STRING, game_data_type::STRING);
}

} // namespace

// =========================================================================
// Intercept Entrypoints
// =========================================================================

int intercept::api_version() {
    return INTERCEPT_SDK_API_VERSION;
}

void intercept::pre_start() {
    g_module_dir = detect_module_directory();
    ensure_engine();
    register_all_sqf_commands();
}

void intercept::pre_pre_init() {
    clear_mission_callbacks();
}

void intercept::pre_init() {
    ensure_engine();
}

void intercept::mission_ended() {
    clear_mission_callbacks();
}

void intercept::on_frame() {
    // Drain completed async callbacks safely on the Arma main thread (capped per frame to prevent hitches)
    static constexpr std::size_t kMaxPerFrame = 64;
    std::vector<ReadyCallback> batch;
    {
        std::lock_guard<std::mutex> lock(g_ready_mutex);
        if (g_ready_callbacks.empty()) return;
        const std::size_t count = std::min(g_ready_callbacks.size(), kMaxPerFrame);
        batch.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            batch.push_back(std::move(g_ready_callbacks.front()));
            g_ready_callbacks.pop_front();
        }
    }

    const uint64_t current_epoch = g_mission_epoch.load(std::memory_order_acquire);
    for (auto& ready : batch) {
        auto it = g_pending_callbacks.find(ready.id);
        if (it == g_pending_callbacks.end()) continue;

        PendingSqfCallback pending = std::move(it->second);
        g_pending_callbacks.erase(it);

        if (ready.mission_epoch != current_epoch || pending.mission_epoch != current_epoch) {
            continue;
        }

        game_value res_gv = db_result_to_game_value(ready.result);
        auto_array<game_value> cb_args;
        const auto& res_arr = res_gv.to_array();
        cb_args.reserve(res_arr.size() + (pending.has_context ? 1 : 0));
        for (const auto& elem : res_arr) {
            cb_args.push_back(elem);
        }
        if (pending.has_context) {
            cb_args.push_back(pending.context);
        }

        try {
            intercept::sqf::call(code(pending.callback_code), game_value(std::move(cb_args)));
        } catch (...) {
            if (g_engine) {
                g_engine->logger().error("extDB4: Unhandled exception inside SQF dbAsync callback");
            }
        }
    }
}

void intercept::handle_unload() {
    clear_mission_callbacks();
    std::lock_guard<std::mutex> lock(g_init_mutex);
    if (g_engine) {
        g_engine->shutdown();
        g_engine.reset();
    }
}

#ifdef _WIN32
BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID) {
    // Never start threads or call mysql_library_init inside Windows Loader Lock
    (void)reason;
    return TRUE;
}
#endif
