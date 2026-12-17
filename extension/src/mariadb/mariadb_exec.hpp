#pragma once

#include "core/db_value.hpp"
#include "mariadb/mariadb_pool.hpp"

#include <string>
#include <vector>

namespace extdb4 {

struct StatementSpec {
    std::string sql;
    std::vector<DbValue> params;
    bool use_prepared = true;
};

class MariaDBExecutor {
public:
    // Executes a single raw SQL query (no bound parameters)
    static DbResult execute_raw(MariaDBPool& pool, const std::string& sql, int retries = 1);

    // Executes a single prepared statement with native DbValue parameter bindings
    static DbResult execute_prepared(MariaDBPool& pool, const std::string& sql,
                                     const std::vector<DbValue>& params, int retries = 1);

    // Executes multiple statements sequentially on a single connection, optionally wrapped in a transaction
    static DbResult execute_batch(MariaDBPool& pool, const std::vector<StatementSpec>& statements,
                                  bool transactional, int retries = 1);

    // Lower-level execution on an already acquired connection (used by SQL_CUSTOM and transactions)
    static DbResult run_raw_on_conn(MariaDBConnection& conn, const std::string& sql, unsigned int& err_no_out);
    static DbResult run_prepared_on_conn(MariaDBConnection& conn, const std::string& sql,
                                         const std::vector<DbValue>& params, unsigned int& err_no_out);

    static bool is_retryable_error(unsigned int err_no);
};

} // namespace extdb4
