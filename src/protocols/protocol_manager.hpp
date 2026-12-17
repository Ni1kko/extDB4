#pragma once

#include "core/db_value.hpp"
#include "core/ini_parser.hpp"
#include "core/logger.hpp"
#include "core/thread_pool.hpp"
#include "mariadb/mariadb_exec.hpp"
#include "mariadb/mariadb_pool.hpp"
#include "protocols/sql_custom.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace extdb4 {

enum class ProtocolKind {
    Sql,
    SqlCustom,
    Log
};

struct ProtocolEntry {
    std::string name;
    std::string database_id;
    ProtocolKind kind = ProtocolKind::Sql;

    // SQL options
    int sql_quote_mode = 1;       // 0 = raw, 1 = double-quoted TEXT, 2 = single-quoted TEXT2
    bool sql_null_as_empty = false;
    bool sql_return_as_map = false;

    // SQL_CUSTOM handler
    std::unique_ptr<SqlCustomProtocol> custom;

    // LOG handler
    std::filesystem::path log_file_path;
    std::unique_ptr<std::mutex> log_mutex;
};

struct AsyncTicket {
    bool ready = false;
    DbResult result;
    std::string legacy_payload;
    std::size_t legacy_offset = 0;
    bool legacy_mode = false;
    bool null_as_empty = true;
    int quote_mode = 1;
};

struct EngineStats {
    std::string version;
    bool config_loaded = false;
    bool locked = false;
    uint64_t uptime_seconds = 0;
    std::size_t worker_threads = 0;
    std::size_t pending_tasks = 0;
    std::size_t pending_tickets = 0;
    std::size_t profile_count = 0;
    std::size_t protocol_count = 0;
    PoolStats pool;
    bool has_pool = false;
};

class ExtEngine {
public:
    static constexpr std::size_t kLegacyChunkSize = 9999;

    ExtEngine();
    ~ExtEngine();

    ExtEngine(const ExtEngine&) = delete;
    ExtEngine& operator=(const ExtEngine&) = delete;

    // Initializes config, logger, thread pool, and idle cleanup worker (safe to call outside DllMain)
    bool initialize(const std::filesystem::path& module_dir);
    void shutdown();
    bool reset();

    bool is_initialized() const { return initialized_.load(); }
    bool is_config_loaded() const { return config_loaded_.load(); }
    std::string last_init_error() const;

    // Lock management
    bool is_locked() const;
    bool set_lock(const std::string& code, bool lock_state);
    bool allow_reset() const { return allow_reset_; }

    // Database profiles & protocols
    bool connect_profile(const std::string& config_section, const std::string& database_id, std::string& error_out);
    bool connect_profile_direct(const std::string& database_id, const DbConfig& cfg, std::string& error_out);
    bool add_protocol(const std::string& database_id, const std::string& protocol_type,
                      const std::string& protocol_name, const std::string& init_options,
                      std::string& error_out);
    bool reload_custom_protocol(const std::string& protocol_name, std::string& error_out);

    // Native synchronous queries
    DbResult query_sync(const std::string& protocol_name, const std::string& query_or_call,
                        const DbValue& params, bool force_map = false);
    DbResult transaction_sync(const std::string& protocol_name, const std::vector<StatementSpec>& statements);

    // Native async fire-and-forget
    bool execute_fire_and_forget(const std::string& protocol_name, const std::string& query_or_call,
                                 const DbValue& params);

    // Native async with completion callback (invoked on caller's completion pump)
    bool query_async_callback(const std::string& protocol_name, const std::string& query_or_call,
                              const DbValue& params, bool force_map,
                              std::function<void(DbResult)> on_complete);

    // Native async pollable ticket (zero chunk limit)
    std::string query_async_ticket(const std::string& protocol_name, const std::string& query_or_call,
                                   const DbValue& params, bool force_map = false);
    bool is_ticket_ready(const std::string& ticket_id) const;
    bool fetch_ticket(const std::string& ticket_id, DbResult& out_result);

    // Legacy string protocol methods (backward compatibility for existing extDB4 SQF callers)
    std::string legacy_query_sync(const std::string& protocol_name, const std::string& input_str, bool wrap_status);
    std::string legacy_query_async(const std::string& protocol_name, const std::string& input_str);
    bool legacy_fire_and_forget(const std::string& protocol_name, const std::string& input_str);
    std::string legacy_fetch_single_part(const std::string& ticket_id);
    std::string legacy_fetch_multi_part(const std::string& ticket_id);

    // Utilities & diagnostics
    bool ping_profile(const std::string& database_id, std::string& error_out);
    std::string escape_string(const std::string& database_id, std::string_view input, std::string& error_out);
    EngineStats stats(const std::string& database_id = {}) const;

    std::string generate_unique_random_string(std::size_t length);
    std::string get_uptime(std::string_view unit) const;
    std::string get_local_time(std::string_view offset_spec = {}) const;
    std::string get_date_add(std::string_view base_sqf_date, std::string_view add_sqf_diff) const;

    Logger& logger() { return logger_; }
    const std::filesystem::path& base_dir() const { return base_dir_; }

private:
    bool find_and_load_config(const std::filesystem::path& search_dir);
    void start_cleanup_worker();
    void stop_cleanup_worker();

    DbResult run_protocol_query(const std::string& protocol_name, const std::string& query_or_call,
                                const DbValue& params, bool force_map, bool legacy_string_call,
                                bool& out_null_as_empty, int& out_quote_mode);

    std::filesystem::path base_dir_;
    IniFile config_;
    Logger logger_;
    ThreadPool pool_;

    std::chrono::steady_clock::time_point start_time_;
    std::atomic<bool> initialized_{false};
    std::atomic<bool> config_loaded_{false};
    bool allow_reset_ = false;
    std::size_t worker_threads_ = 4;

    mutable std::mutex init_error_mutex_;
    std::string last_init_error_;

    mutable std::mutex lock_mutex_;
    bool locked_ = false;
    std::string lock_code_;

    mutable std::shared_mutex data_mutex_;
    std::unordered_map<std::string, std::unique_ptr<MariaDBPool>> profiles_;
    std::unordered_map<std::string, std::shared_ptr<ProtocolEntry>> protocols_;

    mutable std::mutex tickets_mutex_;
    std::atomic<uint64_t> next_ticket_id_{100};
    std::unordered_map<uint64_t, AsyncTicket> tickets_;

    mutable std::mutex rand_mutex_;
    std::vector<std::string> issued_random_strings_;

    std::mutex cleanup_mutex_;
    std::condition_variable cleanup_cv_;
    bool cleanup_stop_ = false;
    std::thread cleanup_thread_;
};

} // namespace extdb4
