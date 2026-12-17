#include "protocols/protocol_manager.hpp"

#include "core/md5.hpp"
#include "core/string_utils.hpp"
#include "core/version.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace extdb4 {
namespace {

bool constant_time_equals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return diff == 0;
}

bool parse_u64(std::string_view sv, uint64_t& out) {
    const std::string t = trim(sv);
    if (t.empty()) return false;
    const auto [ptr, ec] = std::from_chars(t.data(), t.data() + t.size(), out);
    return ec == std::errc{} && ptr == t.data() + t.size();
}

std::string sanitize_log_filename(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.') {
            out.push_back(c);
        } else {
            out.push_back('_');
        }
    }
    while (!out.empty() && out.front() == '.') out.erase(out.begin());
    if (out.empty()) out = "custom.log";
    if (out.find("..") != std::string::npos) out = "custom.log";
    return out;
}

} // namespace

ExtEngine::ExtEngine()
    : start_time_(std::chrono::steady_clock::now()) {}

ExtEngine::~ExtEngine() {
    shutdown();
}

std::string ExtEngine::last_init_error() const {
    std::lock_guard<std::mutex> lock(init_error_mutex_);
    return last_init_error_;
}

bool ExtEngine::find_and_load_config(const std::filesystem::path& search_dir) {
    std::error_code ec;
    std::filesystem::path found_path;
    bool already_randomized = false;

    const std::filesystem::path candidates[] = {
        search_dir / "extdb4-conf.ini",
        search_dir / "extDB4-conf.ini"
    };
    for (const auto& cand : candidates) {
        if (std::filesystem::is_regular_file(cand, ec)) {
            found_path = cand;
            break;
        }
    }

    // Search for previously randomized config file (extdb4-conf-XXXXXXXX.ini)
    if (found_path.empty() && std::filesystem::is_directory(search_dir, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(search_dir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            const std::string fname = to_lower(entry.path().filename().string());
            if (fname.rfind("extdb4-conf", 0) == 0 &&
                fname.size() >= 4 &&
                fname.compare(fname.size() - 4, 4, ".ini") == 0) {
                found_path = entry.path();
                already_randomized = (fname != "extdb4-conf.ini");
                break;
            }
        }
    }

    if (found_path.empty()) {
        std::lock_guard<std::mutex> lock(init_error_mutex_);
        last_init_error_ = "Config file extdb4-conf.ini not found in " + search_dir.string();
        return false;
    }

    std::string parse_err;
    if (!config_.load_file(found_path.string(), parse_err)) {
        std::lock_guard<std::mutex> lock(init_error_mutex_);
        last_init_error_ = "Failed to parse " + found_path.string() + ": " + parse_err;
        return false;
    }

    if (const auto* main_sec = config_.find_section("Main")) {
        const int ver = main_sec->get_int("Version", 1);
        if (ver < EXTDB4_CONF_MIN_VERSION || ver > EXTDB4_CONF_MAX_VERSION) {
            std::lock_guard<std::mutex> lock(init_error_mutex_);
            last_init_error_ = "Incompatible config Version=" + std::to_string(ver) +
                               " (supported: " + std::to_string(EXTDB4_CONF_MIN_VERSION) +
                               "-" + std::to_string(EXTDB4_CONF_MAX_VERSION) + ")";
            return false;
        }

        if (main_sec->get_bool("Randomize Config File", false) && !already_randomized) {
            const std::string rand_name = "extdb4-conf-" + to_upper(random_alphanum(8)) + ".ini";
            const std::filesystem::path renamed = found_path.parent_path() / rand_name;
            std::filesystem::rename(found_path, renamed, ec);
        }

        allow_reset_ = main_sec->get_bool("Allow Reset", false);

        // Accept both "Threads" and legacy "Thread" key from extdb4-conf.ini
        const int cfg_threads = main_sec->get_int("Threads", main_sec->get_int("Thread", 0));
        if (cfg_threads > 0) {
            worker_threads_ = static_cast<std::size_t>(std::min(cfg_threads, 32));
        } else {
            const unsigned int cores = std::thread::hardware_concurrency();
            if (cores <= 2) worker_threads_ = 2;
            else if (cores > 6) worker_threads_ = 6;
            else worker_threads_ = cores;
        }
    }

    config_loaded_.store(true);
    return true;
}

bool ExtEngine::initialize(const std::filesystem::path& module_dir) {
    if (initialized_.load()) return true;

    ensure_mariadb_library_initialized();
    base_dir_ = module_dir;

    const bool cfg_ok = find_and_load_config(base_dir_);

    bool log_flush = true;
    LogLevel log_level = LogLevel::Info;
    if (cfg_ok) {
        if (const auto* log_sec = config_.find_section("Log")) {
            log_flush = log_sec->get_bool("Flush", true);
            const std::string lvl = to_lower(log_sec->get_string("Level", "info"));
            if (lvl == "debug") log_level = LogLevel::Debug;
            else if (lvl == "warn" || lvl == "warning") log_level = LogLevel::Warn;
            else if (lvl == "error") log_level = LogLevel::Error;
        }
    }

    logger_.init(base_dir_, log_flush, log_level);
    logger_.info(std::string("extDB4 v") + EXTDB4_VERSION + " initializing (native C++17, zero TBB/Boost)");

#ifdef _WIN32
    logger_.info(std::string("extDB4 Platform: Windows x64 | Built ") + __DATE__ + " " + __TIME__);
#else
    logger_.info(std::string("extDB4 Platform: Linux x64 | Built ") + __DATE__ + " " + __TIME__);
#endif

    if (!cfg_ok) {
        logger_.warn("extDB4: " + last_init_error() + " (profiles can still be connected once config is added)");
    } else {
        logger_.info("extDB4: Config loaded from " + base_dir_.string() +
                     " | worker_threads=" + std::to_string(worker_threads_) +
                     " | allow_reset=" + (allow_reset_ ? "true" : "false"));
    }

    pool_.start(worker_threads_);
    start_cleanup_worker();
    initialized_.store(true);
    return true;
}

void ExtEngine::start_cleanup_worker() {
    std::lock_guard<std::mutex> lock(cleanup_mutex_);
    if (cleanup_thread_.joinable()) return;
    cleanup_stop_ = false;
    cleanup_thread_ = std::thread([this] {
        std::unique_lock<std::mutex> ul(cleanup_mutex_);
        while (!cleanup_stop_) {
            if (cleanup_cv_.wait_for(ul, std::chrono::seconds(300), [this] { return cleanup_stop_; })) {
                break;
            }
            ul.unlock();
            std::vector<MariaDBPool*> active_pools;
            {
                std::shared_lock<std::shared_mutex> dlock(data_mutex_);
                active_pools.reserve(profiles_.size());
                for (const auto& kv : profiles_) {
                    active_pools.push_back(kv.second.get());
                }
            }
            for (MariaDBPool* p : active_pools) {
                if (p) p->idle_cleanup();
            }
            ul.lock();
        }
    });
}

void ExtEngine::stop_cleanup_worker() {
    {
        std::lock_guard<std::mutex> lock(cleanup_mutex_);
        cleanup_stop_ = true;
    }
    cleanup_cv_.notify_all();
    if (cleanup_thread_.joinable()) {
        cleanup_thread_.join();
    }
}

void ExtEngine::shutdown() {
    if (!initialized_.exchange(false)) return;

    logger_.info("extDB4: Shutting down worker threads and database pools...");
    stop_cleanup_worker();
    pool_.stop();

    {
        std::unique_lock<std::shared_mutex> lock(data_mutex_);
        protocols_.clear();
        for (auto& kv : profiles_) {
            if (kv.second) kv.second->shutdown();
        }
        profiles_.clear();
    }

    {
        std::lock_guard<std::mutex> tlock(tickets_mutex_);
        tickets_.clear();
    }

    logger_.info("extDB4: Shutdown complete.");
    logger_.close();
}

bool ExtEngine::reset() {
    if (!allow_reset_) {
        logger_.warn("extDB4: Reset denied (Allow Reset = false in config)");
        return false;
    }
    if (is_locked()) {
        logger_.warn("extDB4: Reset denied while database is locked");
        return false;
    }

    logger_.info("extDB4: Resetting protocols and connection pools...");
    pool_.stop();

    {
        std::unique_lock<std::shared_mutex> lock(data_mutex_);
        protocols_.clear();
        for (auto& kv : profiles_) {
            if (kv.second) kv.second->shutdown();
        }
        profiles_.clear();
    }

    {
        std::lock_guard<std::mutex> tlock(tickets_mutex_);
        tickets_.clear();
    }

    find_and_load_config(base_dir_);
    pool_.start(worker_threads_);
    logger_.info("extDB4: Reset complete.");
    return true;
}

bool ExtEngine::is_locked() const {
    std::lock_guard<std::mutex> lock(lock_mutex_);
    return locked_;
}

bool ExtEngine::set_lock(const std::string& code, bool lock_state) {
    std::lock_guard<std::mutex> lock(lock_mutex_);
    if (locked_) {
        if (!lock_state && !code.empty() && constant_time_equals(code, lock_code_)) {
            lock_code_.clear();
            locked_ = false;
            logger_.info("extDB4: Unlocked.");
            return true;
        }
        return false;
    } else {
        if (lock_state && !code.empty()) {
            lock_code_ = code;
            locked_ = true;
            logger_.info("extDB4: Locked.");
            return true;
        }
        return false;
    }
}

bool ExtEngine::connect_profile(const std::string& config_section, const std::string& database_id, std::string& error_out) {
    if (is_locked()) {
        error_out = "extDB4 is locked";
        return false;
    }

    {
        std::shared_lock<std::shared_mutex> lock(data_mutex_);
        if (profiles_.find(database_id) != profiles_.end()) {
            logger_.info("extDB4: Profile '" + database_id + "' already connected.");
            return true;
        }
    }

    if (!config_loaded_.load()) {
        // Attempt lazy reload in case user created extdb4-conf.ini after startup
        if (!find_and_load_config(base_dir_)) {
            error_out = last_init_error();
            logger_.error("extDB4: connect_profile failed: " + error_out);
            return false;
        }
    }

    const auto* sec = config_.find_section_exact(config_section);
    if (!sec) {
        error_out = "Database profile section [" + config_section + "] not found in config";
        logger_.error("extDB4: " + error_out);
        return false;
    }

    DbConfig cfg;
    cfg.host = sec->get_string("IP", sec->get_string("Host", "127.0.0.1"));
    cfg.port = sec->get_uint("Port", 3306);
    cfg.username = sec->get_string("Username", sec->get_string("User", ""));
    cfg.password = sec->get_string("Password", "");
    cfg.database = sec->get_string("Database", "");
    cfg.charset = sec->get_string("Charset", "utf8mb4");
    cfg.unix_socket = sec->get_string("Socket", "");
    cfg.connect_timeout_sec = sec->get_uint("Connect Timeout", 10);
    cfg.read_timeout_sec = sec->get_uint("Read Timeout", 30);
    cfg.write_timeout_sec = sec->get_uint("Write Timeout", 30);
    cfg.min_connections = sec->get_uint("Min Connections", 1);
    cfg.max_connections = sec->get_uint("Max Connections", 16);
    cfg.idle_timeout_sec = sec->get_uint("Idle Timeout", 600);
    cfg.use_ssl = sec->get_bool("SSL", false);
    cfg.ssl_verify_cert = sec->get_bool("SSL Verify", false);
    cfg.ssl_ca = sec->get_string("SSL CA", "");
    cfg.ssl_cert = sec->get_string("SSL Cert", "");
    cfg.ssl_key = sec->get_string("SSL Key", "");

    if (cfg.username.empty() || cfg.database.empty()) {
        error_out = "Database profile [" + config_section + "] is missing Username or Database";
        logger_.error("extDB4: " + error_out);
        return false;
    }

    return connect_profile_direct(database_id, cfg, error_out);
}

bool ExtEngine::connect_profile_direct(const std::string& database_id, const DbConfig& cfg, std::string& error_out) {
    if (is_locked()) {
        error_out = "extDB4 is locked";
        return false;
    }

    auto db_pool = std::make_unique<MariaDBPool>(&logger_);
    if (!db_pool->init(cfg, error_out)) {
        logger_.error("extDB4: Failed to connect profile '" + database_id + "': " + error_out);
        return false;
    }

    std::unique_lock<std::shared_mutex> lock(data_mutex_);
    profiles_[database_id] = std::move(db_pool);
    return true;
}

bool ExtEngine::add_protocol(const std::string& database_id, const std::string& protocol_type,
                             const std::string& protocol_name, const std::string& init_options,
                             std::string& error_out) {
    if (is_locked()) {
        error_out = "extDB4 is locked";
        return false;
    }
    if (protocol_name.empty()) {
        error_out = "Protocol name cannot be empty";
        return false;
    }

    auto entry = std::make_shared<ProtocolEntry>();
    entry->name = protocol_name;
    entry->database_id = database_id;

    if (iequals(protocol_type, "LOG")) {
        entry->kind = ProtocolKind::Log;
        const std::string fname = sanitize_log_filename(init_options.empty() ? (protocol_name + ".log") : init_options);
        std::filesystem::path dir = logger_.log_dir();
        if (dir.empty()) dir = base_dir_ / "logs";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        entry->log_file_path = dir / fname;
        entry->log_mutex = std::make_unique<std::mutex>();
        logger_.info("extDB4: Registered LOG protocol '" + protocol_name + "' -> " + entry->log_file_path.string());
    } else if (iequals(protocol_type, "SQL")) {
        MariaDBPool* db_pool = nullptr;
        {
            std::shared_lock<std::shared_mutex> lock(data_mutex_);
            auto it = profiles_.find(database_id);
            if (it == profiles_.end()) {
                error_out = "Database profile '" + database_id + "' not connected";
                logger_.error("extDB4: " + error_out);
                return false;
            }
            db_pool = it->second.get();
        }
        (void)db_pool;

        entry->kind = ProtocolKind::Sql;
        const auto opts = split(init_options, '-');
        for (const auto& raw_opt : opts) {
            const std::string opt = trim(raw_opt);
            if (iequals(opt, "TEXT")) {
                entry->sql_quote_mode = 1;
            } else if (iequals(opt, "TEXT2")) {
                entry->sql_quote_mode = 2;
            } else if (iequals(opt, "RAW")) {
                entry->sql_quote_mode = 0;
            } else if (iequals(opt, "NULL")) {
                entry->sql_null_as_empty = false;
            } else if (iequals(opt, "MAP")) {
                entry->sql_return_as_map = true;
            }
        }
        logger_.info("extDB4: Registered SQL protocol '" + protocol_name + "' on profile '" + database_id + "'");
    } else if (iequals(protocol_type, "SQL_CUSTOM") || iequals(protocol_type, "SQL_CUSTOM_V2")) {
        MariaDBPool* db_pool = nullptr;
        {
            std::shared_lock<std::shared_mutex> lock(data_mutex_);
            auto it = profiles_.find(database_id);
            if (it == profiles_.end()) {
                error_out = "Database profile '" + database_id + "' not connected";
                logger_.error("extDB4: " + error_out);
                return false;
            }
            db_pool = it->second.get();
        }

        if (trim(init_options).empty()) {
            error_out = "SQL_CUSTOM requires a template filename (e.g. 'example.ini')";
            logger_.error("extDB4: " + error_out);
            return false;
        }

        std::filesystem::path custom_path(init_options);
        if (custom_path.is_relative()) {
            std::filesystem::path dir = base_dir_ / "sql_custom";
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            custom_path = dir / custom_path;
        }

        entry->kind = ProtocolKind::SqlCustom;
        entry->custom = std::make_unique<SqlCustomProtocol>(db_pool, &logger_);
        if (!entry->custom->load_file(custom_path, error_out)) {
            return false;
        }
        logger_.info("extDB4: Registered SQL_CUSTOM protocol '" + protocol_name + "' on profile '" +
                     database_id + "' (" + std::to_string(entry->custom->call_count()) + " calls)");
    } else {
        error_out = "Unknown protocol type: " + protocol_type;
        logger_.error("extDB4: " + error_out);
        return false;
    }

    std::unique_lock<std::shared_mutex> lock(data_mutex_);
    if (protocols_.find(protocol_name) != protocols_.end()) {
        error_out = "Protocol name already registered: " + protocol_name;
        logger_.error("extDB4: " + error_out);
        return false;
    }
    protocols_.emplace(protocol_name, std::move(entry));
    return true;
}

bool ExtEngine::reload_custom_protocol(const std::string& protocol_name, std::string& error_out) {
    if (is_locked()) {
        error_out = "Cannot reload SQL_CUSTOM while extDB4 is locked";
        return false;
    }
    std::shared_ptr<ProtocolEntry> proto;
    {
        std::shared_lock<std::shared_mutex> lock(data_mutex_);
        auto it = protocols_.find(protocol_name);
        if (it == protocols_.end()) {
            error_out = "Unknown protocol: " + protocol_name;
            return false;
        }
        proto = it->second;
    }
    if (proto->kind != ProtocolKind::SqlCustom || !proto->custom) {
        error_out = "Protocol '" + protocol_name + "' is not a SQL_CUSTOM protocol";
        return false;
    }
    return proto->custom->reload(error_out);
}

DbResult ExtEngine::run_protocol_query(const std::string& protocol_name, const std::string& query_or_call,
                                       const DbValue& params, bool force_map, bool legacy_string_call,
                                       bool& out_null_as_empty, int& out_quote_mode) {
    out_null_as_empty = false;
    out_quote_mode = 1;

    std::shared_ptr<ProtocolEntry> proto;
    MariaDBPool* db_pool = nullptr;
    {
        std::shared_lock<std::shared_mutex> lock(data_mutex_);
        auto pit = protocols_.find(protocol_name);
        if (pit == protocols_.end()) {
            return DbResult::failure("Unknown protocol: " + protocol_name);
        }
        proto = pit->second;
        if (proto->kind != ProtocolKind::Log) {
            auto dit = profiles_.find(proto->database_id);
            if (dit == profiles_.end()) {
                return DbResult::failure("Database profile disconnected: " + proto->database_id);
            }
            db_pool = dit->second.get();
        }
    }

    if (proto->kind == ProtocolKind::Log) {
        std::lock_guard<std::mutex> llock(*proto->log_mutex);
        std::ofstream f(proto->log_file_path, std::ios::out | std::ios::app);
        if (!f.is_open()) {
            return DbResult::failure("Failed to open custom log file: " + proto->log_file_path.string());
        }
        const std::time_t now = std::time(nullptr);
        const std::tm tm = safe_localtime(now);
        char ts[64];
        std::snprintf(ts, sizeof(ts), "%04d-%02d-%02d %02d:%02d:%02d",
            tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
        f << "[" << ts << "] " << query_or_call << "\n";
        DbResult ok;
        ok.ok = true;
        return ok;
    }

    if (proto->kind == ProtocolKind::Sql) {
        out_null_as_empty = proto->sql_null_as_empty;
        out_quote_mode = proto->sql_quote_mode;

        DbResult res;
        if (params.type == DbValue::Type::Array && !params.array_val.empty()) {
            res = MariaDBExecutor::execute_prepared(*db_pool, query_or_call, params.array_val);
        } else if (params.type == DbValue::Type::Map && !params.map_val.empty()) {
            // Support inline :named parameters on direct SQL queries too
            CompiledSqlStep step;
            step.raw_sql = query_or_call;
            std::vector<DbValue> bound;
            // Rewrite :name to ? inline using SqlCustomProtocol-equivalent logic
            std::string rewritten;
            rewritten.reserve(query_or_call.size());
            bool in_sq = false, in_dq = false, in_bt = false;
            for (std::size_t i = 0; i < query_or_call.size(); ++i) {
                char c = query_or_call[i];
                if (in_sq) {
                    rewritten.push_back(c);
                    if (c == '\\' && i + 1 < query_or_call.size()) rewritten.push_back(query_or_call[++i]);
                    else if (c == '\'') in_sq = false;
                } else if (in_dq) {
                    rewritten.push_back(c);
                    if (c == '\\' && i + 1 < query_or_call.size()) rewritten.push_back(query_or_call[++i]);
                    else if (c == '"') in_dq = false;
                } else if (in_bt) {
                    rewritten.push_back(c);
                    if (c == '`') in_bt = false;
                } else if (c == '\'') {
                    in_sq = true; rewritten.push_back(c);
                } else if (c == '"') {
                    in_dq = true; rewritten.push_back(c);
                } else if (c == '`') {
                    in_bt = true; rewritten.push_back(c);
                } else if (c == ':' && i + 1 < query_or_call.size() &&
                           (std::isalpha(static_cast<unsigned char>(query_or_call[i + 1])) || query_or_call[i + 1] == '_') &&
                           (i == 0 || query_or_call[i - 1] != ':')) {
                    std::size_t j = i + 1;
                    while (j < query_or_call.size() &&
                           (std::isalnum(static_cast<unsigned char>(query_or_call[j])) || query_or_call[j] == '_')) {
                        ++j;
                    }
                    const std::string key = query_or_call.substr(i + 1, j - (i + 1));
                    bool found = false;
                    for (const auto& kv : params.map_val) {
                        if (iequals(kv.first, key)) {
                            bound.push_back(kv.second);
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        return DbResult::failure("Missing named SQL parameter :" + key);
                    }
                    rewritten.push_back('?');
                    i = j - 1;
                } else {
                    rewritten.push_back(c);
                }
            }
            res = MariaDBExecutor::execute_prepared(*db_pool, rewritten, bound);
        } else {
            res = MariaDBExecutor::execute_raw(*db_pool, query_or_call);
        }

        if (!res.ok) {
            logger_.error("extDB4 SQL [" + protocol_name + "] error: " + res.error);
        }
        res.return_as_map = force_map || proto->sql_return_as_map;
        return res;
    }

    // ProtocolKind::SqlCustom
    if (legacy_string_call) {
        return proto->custom->execute_legacy_string(query_or_call, force_map);
    }
    return proto->custom->execute(query_or_call, params, force_map);
}

DbResult ExtEngine::query_sync(const std::string& protocol_name, const std::string& query_or_call,
                               const DbValue& params, bool force_map) {
    bool null_empty = false;
    int quote_mode = 1;
    return run_protocol_query(protocol_name, query_or_call, params, force_map, false, null_empty, quote_mode);
}

DbResult ExtEngine::transaction_sync(const std::string& protocol_name, const std::vector<StatementSpec>& statements) {
    MariaDBPool* db_pool = nullptr;
    {
        std::shared_lock<std::shared_mutex> lock(data_mutex_);
        auto pit = protocols_.find(protocol_name);
        if (pit != protocols_.end()) {
            auto dit = profiles_.find(pit->second->database_id);
            if (dit != profiles_.end()) db_pool = dit->second.get();
        } else {
            // Also allow passing profile name directly
            auto dit = profiles_.find(protocol_name);
            if (dit != profiles_.end()) db_pool = dit->second.get();
        }
    }
    if (!db_pool) {
        return DbResult::failure("Unknown protocol or profile for transaction: " + protocol_name);
    }
    return MariaDBExecutor::execute_batch(*db_pool, statements, true);
}

bool ExtEngine::execute_fire_and_forget(const std::string& protocol_name, const std::string& query_or_call,
                                        const DbValue& params) {
    {
        std::shared_lock<std::shared_mutex> lock(data_mutex_);
        if (protocols_.find(protocol_name) == protocols_.end()) {
            logger_.error("extDB4 fire-and-forget unknown protocol: " + protocol_name);
            return false;
        }
    }
    return pool_.post([this, protocol_name, query_or_call, params] {
        bool null_empty = false;
        int quote_mode = 1;
        DbResult r = run_protocol_query(protocol_name, query_or_call, params, false, false, null_empty, quote_mode);
        if (!r.ok) {
            logger_.error("extDB4 async fire-and-forget failed [" + protocol_name + "]: " + r.error);
        }
    });
}

bool ExtEngine::query_async_callback(const std::string& protocol_name, const std::string& query_or_call,
                                     const DbValue& params, bool force_map,
                                     std::function<void(DbResult)> on_complete) {
    {
        std::shared_lock<std::shared_mutex> lock(data_mutex_);
        if (protocols_.find(protocol_name) == protocols_.end()) {
            if (on_complete) {
                on_complete(DbResult::failure("Unknown protocol: " + protocol_name));
            }
            return false;
        }
    }
    return pool_.post([this, protocol_name, query_or_call, params, force_map, cb = std::move(on_complete)]() mutable {
        bool null_empty = false;
        int quote_mode = 1;
        DbResult r = run_protocol_query(protocol_name, query_or_call, params, force_map, false, null_empty, quote_mode);
        if (cb) {
            cb(std::move(r));
        }
    });
}

std::string ExtEngine::query_async_ticket(const std::string& protocol_name, const std::string& query_or_call,
                                          const DbValue& params, bool force_map) {
    {
        std::shared_lock<std::shared_mutex> lock(data_mutex_);
        if (protocols_.find(protocol_name) == protocols_.end()) {
            logger_.error("extDB4 async ticket unknown protocol: " + protocol_name);
            return {};
        }
    }

    const uint64_t tid = next_ticket_id_.fetch_add(1, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(tickets_mutex_);
        AsyncTicket t;
        t.ready = false;
        t.legacy_mode = false;
        tickets_.emplace(tid, std::move(t));
    }

    const bool posted = pool_.post([this, tid, protocol_name, query_or_call, params, force_map] {
        bool null_empty = false;
        int quote_mode = 1;
        DbResult r = run_protocol_query(protocol_name, query_or_call, params, force_map, false, null_empty, quote_mode);
        std::lock_guard<std::mutex> lock(tickets_mutex_);
        auto it = tickets_.find(tid);
        if (it != tickets_.end()) {
            it->second.result = std::move(r);
            it->second.ready = true;
        }
    });

    if (!posted) {
        std::lock_guard<std::mutex> lock(tickets_mutex_);
        tickets_.erase(tid);
        return {};
    }
    return std::to_string(tid);
}

bool ExtEngine::is_ticket_ready(const std::string& ticket_id) const {
    uint64_t tid = 0;
    if (!parse_u64(ticket_id, tid)) return false;
    std::lock_guard<std::mutex> lock(tickets_mutex_);
    auto it = tickets_.find(tid);
    return it != tickets_.end() && it->second.ready;
}

bool ExtEngine::fetch_ticket(const std::string& ticket_id, DbResult& out_result) {
    uint64_t tid = 0;
    if (!parse_u64(ticket_id, tid)) return false;
    std::lock_guard<std::mutex> lock(tickets_mutex_);
    auto it = tickets_.find(tid);
    if (it == tickets_.end() || !it->second.ready) return false;
    out_result = std::move(it->second.result);
    tickets_.erase(it);
    return true;
}

std::string ExtEngine::legacy_query_sync(const std::string& protocol_name, const std::string& input_str, bool wrap_status) {
    bool null_empty = true;
    int quote_mode = 1;
    DbResult res = run_protocol_query(protocol_name, input_str, DbValue::make_null(), false, true, null_empty, quote_mode);
    return res.to_legacy_sqf_string(null_empty, quote_mode, wrap_status);
}

std::string ExtEngine::legacy_query_async(const std::string& protocol_name, const std::string& input_str) {
    {
        std::shared_lock<std::shared_mutex> lock(data_mutex_);
        if (protocols_.find(protocol_name) == protocols_.end()) {
            logger_.error("extDB4 legacy async unknown protocol: " + protocol_name);
            return "[0,\"Error Unknown Protocol\"]";
        }
    }

    const uint64_t tid = next_ticket_id_.fetch_add(1, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(tickets_mutex_);
        AsyncTicket t;
        t.ready = false;
        t.legacy_mode = true;
        tickets_.emplace(tid, std::move(t));
    }

    pool_.post([this, tid, protocol_name, input_str] {
        bool null_empty = true;
        int quote_mode = 1;
        DbResult r = run_protocol_query(protocol_name, input_str, DbValue::make_null(), false, true, null_empty, quote_mode);
        std::string payload = r.to_legacy_sqf_string(null_empty, quote_mode, true);
        std::lock_guard<std::mutex> lock(tickets_mutex_);
        auto it = tickets_.find(tid);
        if (it != tickets_.end()) {
            it->second.legacy_payload = std::move(payload);
            it->second.legacy_offset = 0;
            it->second.ready = true;
        }
    });

    return "[2,\"" + std::to_string(tid) + "\"]";
}

bool ExtEngine::legacy_fire_and_forget(const std::string& protocol_name, const std::string& input_str) {
    {
        std::shared_lock<std::shared_mutex> lock(data_mutex_);
        if (protocols_.find(protocol_name) == protocols_.end()) return false;
    }
    return pool_.post([this, protocol_name, input_str] {
        bool null_empty = true;
        int quote_mode = 1;
        DbResult r = run_protocol_query(protocol_name, input_str, DbValue::make_null(), false, true, null_empty, quote_mode);
        if (!r.ok) {
            logger_.error("extDB4 legacy fire-and-forget failed [" + protocol_name + "]: " + r.error);
        }
    });
}

std::string ExtEngine::legacy_fetch_single_part(const std::string& ticket_id) {
    uint64_t tid = 0;
    if (!parse_u64(ticket_id, tid)) return {};

    std::lock_guard<std::mutex> lock(tickets_mutex_);
    auto it = tickets_.find(tid);
    if (it == tickets_.end()) return {};
    if (!it->second.ready) return "[3]";

    if (it->second.legacy_payload.size() > kLegacyChunkSize) {
        return "[5]";
    }
    std::string out = std::move(it->second.legacy_payload);
    tickets_.erase(it);
    return out;
}

std::string ExtEngine::legacy_fetch_multi_part(const std::string& ticket_id) {
    uint64_t tid = 0;
    if (!parse_u64(ticket_id, tid)) return {};

    std::lock_guard<std::mutex> lock(tickets_mutex_);
    auto it = tickets_.find(tid);
    if (it == tickets_.end()) return {};
    if (!it->second.ready) return "[3]";

    const std::string& payload = it->second.legacy_payload;
    if (it->second.legacy_offset >= payload.size()) {
        tickets_.erase(it);
        return {};
    }

    const std::size_t remaining = payload.size() - it->second.legacy_offset;
    const std::size_t chunk_len = std::min(remaining, kLegacyChunkSize);
    std::string chunk = payload.substr(it->second.legacy_offset, chunk_len);
    it->second.legacy_offset += chunk_len;
    return chunk;
}

bool ExtEngine::ping_profile(const std::string& database_id, std::string& error_out) {
    MariaDBPool* db_pool = nullptr;
    {
        std::shared_lock<std::shared_mutex> lock(data_mutex_);
        auto it = profiles_.find(database_id);
        if (it != profiles_.end()) {
            db_pool = it->second.get();
        } else {
            auto pit = protocols_.find(database_id);
            if (pit != protocols_.end()) {
                auto dit = profiles_.find(pit->second->database_id);
                if (dit != profiles_.end()) db_pool = dit->second.get();
            }
        }
    }
    if (!db_pool) {
        error_out = "Unknown profile or protocol: " + database_id;
        return false;
    }
    return db_pool->ping(error_out);
}

std::string ExtEngine::escape_string(const std::string& database_id, std::string_view input, std::string& error_out) {
    MariaDBPool* db_pool = nullptr;
    {
        std::shared_lock<std::shared_mutex> lock(data_mutex_);
        auto it = profiles_.find(database_id);
        if (it != profiles_.end()) {
            db_pool = it->second.get();
        } else {
            auto pit = protocols_.find(database_id);
            if (pit != protocols_.end()) {
                auto dit = profiles_.find(pit->second->database_id);
                if (dit != profiles_.end()) db_pool = dit->second.get();
            }
        }
    }
    if (!db_pool) {
        error_out = "Unknown profile or protocol: " + database_id;
        return {};
    }
    return db_pool->escape_string(input, error_out);
}

EngineStats ExtEngine::stats(const std::string& database_id) const {
    EngineStats s;
    s.version = EXTDB4_VERSION;
    s.config_loaded = config_loaded_.load();
    s.locked = is_locked();
    const auto now = std::chrono::steady_clock::now();
    s.uptime_seconds = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(now - start_time_).count());
    s.worker_threads = pool_.worker_count();
    s.pending_tasks = pool_.pending_tasks();

    {
        std::lock_guard<std::mutex> tlock(tickets_mutex_);
        s.pending_tickets = tickets_.size();
    }

    std::shared_lock<std::shared_mutex> dlock(data_mutex_);
    s.profile_count = profiles_.size();
    s.protocol_count = protocols_.size();

    if (!database_id.empty()) {
        auto it = profiles_.find(database_id);
        if (it != profiles_.end() && it->second) {
            s.pool = it->second->stats();
            s.has_pool = true;
        } else {
            auto pit = protocols_.find(database_id);
            if (pit != protocols_.end()) {
                auto dit = profiles_.find(pit->second->database_id);
                if (dit != profiles_.end() && dit->second) {
                    s.pool = dit->second->stats();
                    s.has_pool = true;
                }
            }
        }
    } else if (!profiles_.empty()) {
        for (const auto& kv : profiles_) {
            if (!kv.second) continue;
            const PoolStats ps = kv.second->stats();
            s.pool.idle_connections += ps.idle_connections;
            s.pool.active_connections += ps.active_connections;
            s.pool.max_connections += ps.max_connections;
            s.pool.queries_total += ps.queries_total;
            s.pool.queries_failed += ps.queries_failed;
            s.pool.total_latency_ms += ps.total_latency_ms;
            s.has_pool = true;
        }
    }
    return s;
}

std::string ExtEngine::generate_unique_random_string(std::size_t length) {
    if (length == 0) length = 8;
    std::lock_guard<std::mutex> lock(rand_mutex_);
    for (int attempt = 0; attempt < 128; ++attempt) {
        std::string candidate = random_alphanum(length);
        if (std::find(issued_random_strings_.begin(), issued_random_strings_.end(), candidate) ==
            issued_random_strings_.end()) {
            issued_random_strings_.push_back(candidate);
            return candidate;
        }
    }
    return random_alphanum(length);
}

std::string ExtEngine::get_uptime(std::string_view unit) const {
    const auto diff = std::chrono::steady_clock::now() - start_time_;
    if (iequals(unit, "HOURS")) {
        return std::to_string(std::chrono::duration_cast<std::chrono::hours>(diff).count());
    }
    if (iequals(unit, "MINUTES")) {
        return std::to_string(std::chrono::duration_cast<std::chrono::minutes>(diff).count());
    }
    return std::to_string(std::chrono::duration_cast<std::chrono::seconds>(diff).count());
}

std::string ExtEngine::get_local_time(std::string_view offset_spec) const {
    std::time_t now = std::time(nullptr);
    const std::string spec = trim(offset_spec);

    if (!spec.empty()) {
        try {
            if (spec.front() == '[' && spec.back() == ']') {
                const auto parts = split(std::string_view(spec).substr(1, spec.size() - 2), ',');
                int64_t delta_sec = 0;
                for (std::size_t i = 0; i < parts.size(); ++i) {
                    const int64_t v = std::stoll(trim(parts[i]));
                    switch (i) {
                        case 2: delta_sec += v * 86400; break;
                        case 3: delta_sec += v * 3600; break;
                        case 4: delta_sec += v * 60; break;
                        case 5: delta_sec += v; break;
                        default: break;
                    }
                }
                now += static_cast<std::time_t>(delta_sec);
            } else {
                const int64_t hours = std::stoll(spec);
                now += static_cast<std::time_t>(hours * 3600);
            }
        } catch (...) {
            return "[0,\"Error Invalid Offset Format\"]";
        }
    }

    const std::tm tm = safe_localtime(now);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "[1,[%d,%d,%d,%d,%d,%d]]",
        tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
        tm.tm_hour, tm.tm_min, tm.tm_sec);
    return std::string(buf);
}

std::string ExtEngine::get_date_add(std::string_view base_sqf_date, std::string_view add_sqf_diff) const {
    auto base = parse_db_datetime(base_sqf_date);
    if (!base) {
        return "[0,\"Error Invalid Base Date\"]";
    }

    const std::string diff_str = trim(add_sqf_diff);
    if (diff_str.size() < 3 || diff_str.front() != '[' || diff_str.back() != ']') {
        return "[0,\"Error Invalid Offset Format\"]";
    }

    const auto parts = split(std::string_view(diff_str).substr(1, diff_str.size() - 2), ',');
    if (parts.size() != 4) {
        return "[0,\"Error Invalid Offset Format\"]";
    }

    int64_t days = 0, hours = 0, mins = 0, secs = 0;
    try {
        days = std::stoll(trim(parts[0]));
        hours = std::stoll(trim(parts[1]));
        mins = std::stoll(trim(parts[2]));
        secs = std::stoll(trim(parts[3]));
    } catch (...) {
        return "[0,\"Error Invalid Offset Format\"]";
    }

    std::tm tm{};
    tm.tm_year = base->year - 1900;
    tm.tm_mon = base->month - 1;
    tm.tm_mday = base->day;
    tm.tm_hour = base->hour;
    tm.tm_min = base->minute;
    tm.tm_sec = base->second;
    tm.tm_isdst = -1;

    std::time_t t = std::mktime(&tm);
    if (t == static_cast<std::time_t>(-1)) {
        return "[0,\"Error Invalid Date\"]";
    }
    t += static_cast<std::time_t>(days * 86400 + hours * 3600 + mins * 60 + secs);

    const std::tm out_tm = safe_localtime(t);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "[1,[%d,%d,%d,%d,%d,%d]]",
        out_tm.tm_year + 1900, out_tm.tm_mon + 1, out_tm.tm_mday,
        out_tm.tm_hour, out_tm.tm_min, out_tm.tm_sec);
    return std::string(buf);
}

} // namespace extdb4
