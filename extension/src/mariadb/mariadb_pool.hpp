#pragma once

#include "core/logger.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include <mysql.h>

namespace extdb4 {

struct DbConfig {
    std::string host = "127.0.0.1";
    unsigned int port = 3306;
    std::string username = "root";
    std::string password;
    std::string database;
    std::string charset = "utf8mb4";
    std::string unix_socket;

    unsigned int connect_timeout_sec = 10;
    unsigned int read_timeout_sec = 30;
    unsigned int write_timeout_sec = 30;
    std::size_t min_connections = 1;
    std::size_t max_connections = 16;
    unsigned int idle_timeout_sec = 600;

    bool use_ssl = false;
    bool ssl_verify_cert = false;
    std::string ssl_ca;
    std::string ssl_cert;
    std::string ssl_key;
};

struct CachedStmt {
    MYSQL_STMT* stmt = nullptr;
    unsigned long param_count = 0;

    CachedStmt() = default;
    ~CachedStmt() {
        if (stmt) {
            mysql_stmt_close(stmt);
            stmt = nullptr;
        }
    }
    CachedStmt(const CachedStmt&) = delete;
    CachedStmt& operator=(const CachedStmt&) = delete;
    CachedStmt(CachedStmt&& other) noexcept
        : stmt(other.stmt), param_count(other.param_count) {
        other.stmt = nullptr;
        other.param_count = 0;
    }
    CachedStmt& operator=(CachedStmt&& other) noexcept {
        if (this != &other) {
            if (stmt) mysql_stmt_close(stmt);
            stmt = other.stmt;
            param_count = other.param_count;
            other.stmt = nullptr;
            other.param_count = 0;
        }
        return *this;
    }
};

struct MariaDBConnection {
    static constexpr std::size_t kMaxCachedStmts = 256;

    MYSQL* mysql = nullptr;
    unsigned long thread_id = 0;
    bool connected = false;
    std::chrono::steady_clock::time_point last_used = std::chrono::steady_clock::now();
    std::unordered_map<std::string, std::unique_ptr<CachedStmt>> stmt_cache;

    MariaDBConnection() = default;
    ~MariaDBConnection() { close(); }

    MariaDBConnection(const MariaDBConnection&) = delete;
    MariaDBConnection& operator=(const MariaDBConnection&) = delete;

    bool connect(const DbConfig& cfg, std::string& error_out);
    void close();
    void clear_statements();
    bool ensure_alive(const DbConfig& cfg, std::string& error_out);
    CachedStmt* get_or_prepare(const std::string& sql, std::string& error_out, unsigned int& err_no_out);
};

struct PoolStats {
    std::size_t idle_connections = 0;
    std::size_t active_connections = 0;
    std::size_t max_connections = 0;
    uint64_t queries_total = 0;
    uint64_t queries_failed = 0;
    double total_latency_ms = 0.0;
};

class MariaDBPool {
public:
    class Lease {
    public:
        Lease() = default;
        Lease(MariaDBPool* pool, std::unique_ptr<MariaDBConnection> conn)
            : pool_(pool), conn_(std::move(conn)) {}
        ~Lease() { release(); }

        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        Lease(Lease&& other) noexcept : pool_(other.pool_), conn_(std::move(other.conn_)) {
            other.pool_ = nullptr;
        }
        Lease& operator=(Lease&& other) noexcept {
            if (this != &other) {
                release();
                pool_ = other.pool_;
                conn_ = std::move(other.conn_);
                other.pool_ = nullptr;
            }
            return *this;
        }

        explicit operator bool() const { return conn_ != nullptr; }
        MariaDBConnection* get() const { return conn_.get(); }
        MariaDBConnection* operator->() const { return conn_.get(); }
        MariaDBConnection& operator*() const { return *conn_; }

        void discard() {
            if (conn_) {
                conn_->close();
                conn_.reset();
                if (pool_) {
                    pool_->notify_discarded();
                    pool_ = nullptr;
                }
            }
        }

        void release() {
            if (conn_ && pool_) {
                pool_->return_connection(std::move(conn_));
                pool_ = nullptr;
            }
        }

    private:
        MariaDBPool* pool_ = nullptr;
        std::unique_ptr<MariaDBConnection> conn_;
    };

    explicit MariaDBPool(Logger* logger = nullptr);
    ~MariaDBPool();

    MariaDBPool(const MariaDBPool&) = delete;
    MariaDBPool& operator=(const MariaDBPool&) = delete;

    bool init(const DbConfig& cfg, std::string& error_out);
    void shutdown();

    Lease acquire(std::string& error_out);
    bool ping(std::string& error_out);
    std::string escape_string(std::string_view input, std::string& error_out);
    void idle_cleanup();

    void record_query(bool ok, double latency_ms);
    PoolStats stats() const;
    const DbConfig& config() const { return config_; }

private:
    void return_connection(std::unique_ptr<MariaDBConnection> conn);
    void notify_discarded();

    Logger* logger_ = nullptr;
    DbConfig config_;

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::unique_ptr<MariaDBConnection>> idle_;
    std::size_t active_count_ = 0;
    bool initialized_ = false;
    bool shutdown_ = false;

    std::atomic<uint64_t> queries_total_{0};
    std::atomic<uint64_t> queries_failed_{0};
    mutable std::mutex latency_mutex_;
    double total_latency_ms_ = 0.0;
};

// Ensures mysql_library_init() is called safely once outside DllMain
void ensure_mariadb_library_initialized();

} // namespace extdb4
