#include "mariadb/mariadb_pool.hpp"

#include <errmsg.h>

#include <algorithm>
#include <mutex>

namespace extdb4 {

void ensure_mariadb_library_initialized() {
    static std::once_flag init_flag;
    std::call_once(init_flag, [] {
        mysql_library_init(0, nullptr, nullptr);
    });
}

bool MariaDBConnection::connect(const DbConfig& cfg, std::string& error_out) {
    ensure_mariadb_library_initialized();
    close();

    mysql = mysql_init(nullptr);
    if (!mysql) {
        error_out = "mysql_init() returned null (out of memory)";
        return false;
    }

    my_bool reconnect = 1;
    mysql_optionsv(mysql, MYSQL_OPT_RECONNECT, &reconnect);

    unsigned int conn_timeout = cfg.connect_timeout_sec;
    unsigned int read_timeout = cfg.read_timeout_sec;
    unsigned int write_timeout = cfg.write_timeout_sec;
    mysql_optionsv(mysql, MYSQL_OPT_CONNECT_TIMEOUT, &conn_timeout);
    mysql_optionsv(mysql, MYSQL_OPT_READ_TIMEOUT, &read_timeout);
    mysql_optionsv(mysql, MYSQL_OPT_WRITE_TIMEOUT, &write_timeout);

    const char* charset = cfg.charset.empty() ? "utf8mb4" : cfg.charset.c_str();
    mysql_optionsv(mysql, MYSQL_SET_CHARSET_NAME, charset);

    if (cfg.use_ssl) {
        my_bool enforce = 1;
        my_bool verify = cfg.ssl_verify_cert ? 1 : 0;
        mysql_optionsv(mysql, MYSQL_OPT_SSL_ENFORCE, &enforce);
        mysql_optionsv(mysql, MYSQL_OPT_SSL_VERIFY_SERVER_CERT, &verify);
        if (!cfg.ssl_ca.empty()) {
            mysql_optionsv(mysql, MYSQL_OPT_SSL_CA, cfg.ssl_ca.c_str());
        }
        if (!cfg.ssl_cert.empty()) {
            mysql_optionsv(mysql, MYSQL_OPT_SSL_CERT, cfg.ssl_cert.c_str());
        }
        if (!cfg.ssl_key.empty()) {
            mysql_optionsv(mysql, MYSQL_OPT_SSL_KEY, cfg.ssl_key.c_str());
        }
    } else {
        my_bool verify = 0;
        mysql_optionsv(mysql, MYSQL_OPT_SSL_VERIFY_SERVER_CERT, &verify);
    }

    const char* host = cfg.host.empty() ? "127.0.0.1" : cfg.host.c_str();
    const char* user = cfg.username.c_str();
    const char* pass = cfg.password.empty() ? nullptr : cfg.password.c_str();
    const char* db = cfg.database.empty() ? nullptr : cfg.database.c_str();
    const char* sock = cfg.unix_socket.empty() ? nullptr : cfg.unix_socket.c_str();

    const unsigned long flags = CLIENT_MULTI_RESULTS | CLIENT_REMEMBER_OPTIONS;

    if (!mysql_real_connect(mysql, host, user, pass, db, cfg.port, sock, flags)) {
        error_out = mysql_error(mysql);
        if (error_out.empty()) {
            error_out = "MariaDB connection failed (errno " + std::to_string(mysql_errno(mysql)) + ")";
        }
        mysql_close(mysql);
        mysql = nullptr;
        connected = false;
        return false;
    }

    mysql_set_character_set(mysql, charset);
    thread_id = mysql_thread_id(mysql);
    connected = true;
    last_used = std::chrono::steady_clock::now();
    return true;
}

void MariaDBConnection::close() {
    clear_statements();
    if (mysql) {
        mysql_close(mysql);
        mysql = nullptr;
    }
    connected = false;
    thread_id = 0;
}

void MariaDBConnection::clear_statements() {
    stmt_cache.clear();
}

bool MariaDBConnection::ensure_alive(const DbConfig& cfg, std::string& error_out) {
    if (!connected || !mysql) {
        return connect(cfg, error_out);
    }
    const unsigned long prev_id = thread_id;
    if (mysql_ping(mysql) != 0) {
        // Explicit reconnect cleanly clears stale prepared statements
        return connect(cfg, error_out);
    }
    const unsigned long now_id = mysql_thread_id(mysql);
    if (now_id != prev_id) {
        clear_statements();
        thread_id = now_id;
    }
    return true;
}

CachedStmt* MariaDBConnection::get_or_prepare(const std::string& sql, std::string& error_out, unsigned int& err_no_out) {
    err_no_out = 0;
    auto it = stmt_cache.find(sql);
    if (it != stmt_cache.end() && it->second && it->second->stmt) {
        return it->second.get();
    }

    if (stmt_cache.size() >= kMaxCachedStmts) {
        stmt_cache.clear();
    }

    auto cached = std::make_unique<CachedStmt>();
    cached->stmt = mysql_stmt_init(mysql);
    if (!cached->stmt) {
        error_out = "mysql_stmt_init() failed (out of memory)";
        err_no_out = CR_OUT_OF_MEMORY;
        return nullptr;
    }

    if (mysql_stmt_prepare(cached->stmt, sql.c_str(), static_cast<unsigned long>(sql.size())) != 0) {
        err_no_out = mysql_stmt_errno(cached->stmt);
        error_out = mysql_stmt_error(cached->stmt);
        if (error_out.empty()) {
            err_no_out = mysql_errno(mysql);
            error_out = mysql_error(mysql);
        }
        return nullptr;
    }

    cached->param_count = mysql_stmt_param_count(cached->stmt);
    CachedStmt* raw = cached.get();
    stmt_cache.emplace(sql, std::move(cached));
    return raw;
}

MariaDBPool::MariaDBPool(Logger* logger) : logger_(logger) {}

MariaDBPool::~MariaDBPool() {
    shutdown();
}

bool MariaDBPool::init(const DbConfig& cfg, std::string& error_out) {
    ensure_mariadb_library_initialized();
    std::lock_guard<std::mutex> lock(mutex_);
    if (initialized_) {
        return true;
    }

    config_ = cfg;
    if (config_.max_connections == 0) config_.max_connections = 8;
    if (config_.min_connections > config_.max_connections) {
        config_.min_connections = config_.max_connections;
    }
    shutdown_ = false;

    // Validate credentials and warm up initial connection
    auto initial = std::make_unique<MariaDBConnection>();
    if (!initial->connect(config_, error_out)) {
        return false;
    }
    idle_.push_back(std::move(initial));
    initialized_ = true;

    if (logger_) {
        logger_->info("MariaDBPool connected: " + config_.username + "@" + config_.host +
                      ":" + std::to_string(config_.port) + "/" + config_.database +
                      " (charset=" + config_.charset + ", max_conn=" + std::to_string(config_.max_connections) + ")");
    }
    return true;
}

void MariaDBPool::shutdown() {
    std::lock_guard<std::mutex> lock(mutex_);
    shutdown_ = true;
    initialized_ = false;
    idle_.clear();
    cv_.notify_all();
}

MariaDBPool::Lease MariaDBPool::acquire(std::string& error_out) {
    std::unique_ptr<MariaDBConnection> conn;
    {
        std::unique_lock<std::mutex> lock(mutex_);
        if (!initialized_ || shutdown_) {
            error_out = "Database pool is not initialized";
            return Lease{};
        }

        // Wait if pool is at max_connections and no idle connection is available
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (!shutdown_ && idle_.empty() && active_count_ >= config_.max_connections) {
            if (cv_.wait_until(lock, deadline) == std::cv_status::timeout) {
                error_out = "Timed out waiting for available database connection (pool exhausted)";
                return Lease{};
            }
        }
        if (shutdown_) {
            error_out = "Database pool is shutting down";
            return Lease{};
        }

        if (!idle_.empty()) {
            conn = std::move(idle_.back());
            idle_.pop_back();
        }
        ++active_count_;
    }

    if (!conn) {
        conn = std::make_unique<MariaDBConnection>();
        if (!conn->connect(config_, error_out)) {
            notify_discarded();
            return Lease{};
        }
    }

    return Lease(this, std::move(conn));
}

void MariaDBPool::return_connection(std::unique_ptr<MariaDBConnection> conn) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (active_count_ > 0) --active_count_;
    if (!shutdown_ && conn && conn->connected) {
        conn->last_used = std::chrono::steady_clock::now();
        idle_.push_back(std::move(conn));
    }
    cv_.notify_one();
}

void MariaDBPool::notify_discarded() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (active_count_ > 0) --active_count_;
    cv_.notify_one();
}

bool MariaDBPool::ping(std::string& error_out) {
    auto lease = acquire(error_out);
    if (!lease) return false;
    if (!lease->ensure_alive(config_, error_out)) {
        lease.discard();
        return false;
    }
    return true;
}

std::string MariaDBPool::escape_string(std::string_view input, std::string& error_out) {
    auto lease = acquire(error_out);
    if (!lease) return {};
    if (!lease->ensure_alive(config_, error_out)) {
        lease.discard();
        return {};
    }
    std::string out(input.size() * 2 + 1, '\0');
    const unsigned long written = mysql_real_escape_string(
        lease->mysql, out.data(), input.data(), static_cast<unsigned long>(input.size()));
    out.resize(written);
    return out;
}

void MariaDBPool::idle_cleanup() {
    std::vector<std::unique_ptr<MariaDBConnection>> to_ping;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!initialized_ || shutdown_ || idle_.empty()) return;

        const auto now = std::chrono::steady_clock::now();
        const auto timeout = std::chrono::seconds(config_.idle_timeout_sec);

        // Drop excess idle connections past idle_timeout_sec while keeping min_connections warm
        std::deque<std::unique_ptr<MariaDBConnection>> survivors;
        while (!idle_.empty()) {
            auto c = std::move(idle_.front());
            idle_.pop_front();
            const bool expired = (now - c->last_used) > timeout;
            if (expired && (survivors.size() + idle_.size() >= config_.min_connections)) {
                c->close();
            } else {
                survivors.push_back(std::move(c));
            }
        }

        // Move survivors out of lock to ping without blocking worker threads
        while (!survivors.empty()) {
            to_ping.push_back(std::move(survivors.front()));
            survivors.pop_front();
            ++active_count_;
        }
    }

    for (auto& conn : to_ping) {
        std::string err;
        if (conn->ensure_alive(config_, err)) {
            return_connection(std::move(conn));
        } else {
            if (logger_) {
                logger_->warn("MariaDBPool idle_cleanup dropped dead connection: " + err);
            }
            conn->close();
            notify_discarded();
        }
    }
}

void MariaDBPool::record_query(bool ok, double latency_ms) {
    queries_total_.fetch_add(1, std::memory_order_relaxed);
    if (!ok) {
        queries_failed_.fetch_add(1, std::memory_order_relaxed);
    }
    std::lock_guard<std::mutex> lock(latency_mutex_);
    total_latency_ms_ += latency_ms;
}

PoolStats MariaDBPool::stats() const {
    PoolStats s;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        s.idle_connections = idle_.size();
        s.active_connections = active_count_;
        s.max_connections = config_.max_connections;
    }
    s.queries_total = queries_total_.load(std::memory_order_relaxed);
    s.queries_failed = queries_failed_.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(latency_mutex_);
        s.total_latency_ms = total_latency_ms_;
    }
    return s;
}

} // namespace extdb4
