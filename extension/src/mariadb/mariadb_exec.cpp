#include "mariadb/mariadb_exec.hpp"

#include <errmsg.h>
#include <mysqld_error.h>

#include <chrono>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>

namespace extdb4 {
namespace {

struct ScopeGuard {
    std::function<void()> fn;
    ~ScopeGuard() {
        if (fn) fn();
    }
};

struct ParamBuffer {
    int8_t tiny_val = 0;
    int64_t i64_val = 0;
    double dbl_val = 0.0;
    MYSQL_TIME time_val{};
    std::string str_val;
    unsigned long str_len = 0;
    my_bool is_null = 0;
};

struct ResultColumnBuffer {
    static constexpr std::size_t kInitialScratch = 256;

    enum class Kind {
        Tiny,
        Short,
        Long,
        LongLong,
        Float,
        Double,
        Time,
        Date,
        DateTime,
        DynamicString
    };

    Kind kind = Kind::DynamicString;
    bool is_unsigned = false;
    bool is_bit = false;
    bool is_bool_hint = false;

    int8_t i8_val = 0;
    uint8_t u8_val = 0;
    int16_t i16_val = 0;
    uint16_t u16_val = 0;
    int32_t i32_val = 0;
    uint32_t u32_val = 0;
    int64_t i64_val = 0;
    uint64_t u64_val = 0;
    float flt_val = 0.0f;
    double dbl_val = 0.0;
    MYSQL_TIME time_val{};
    std::vector<char> scratch;

    unsigned long actual_len = 0;
    my_bool is_null = 0;
    my_bool error = 0;
};

DbValue raw_field_to_value(const MYSQL_FIELD& field, const char* data, unsigned long len) {
    if (!data) {
        return DbValue::make_null();
    }
    const std::string_view sv(data, len);
    const bool is_unsigned = (field.flags & UNSIGNED_FLAG) != 0;

    switch (field.type) {
        case MYSQL_TYPE_NULL:
            return DbValue::make_null();
        case MYSQL_TYPE_TINY:
        case MYSQL_TYPE_SHORT:
        case MYSQL_TYPE_INT24:
        case MYSQL_TYPE_LONG:
        case MYSQL_TYPE_YEAR: {
            try {
                return DbValue::make_int(std::stoll(std::string(sv)));
            } catch (...) {
                return DbValue::make_string(std::string(sv));
            }
        }
        case MYSQL_TYPE_LONGLONG: {
            if (is_unsigned) {
                try {
                    const uint64_t u = std::stoull(std::string(sv));
                    if (u <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
                        return DbValue::make_int(static_cast<int64_t>(u));
                    }
                } catch (...) {
                }
                return DbValue::make_string(std::string(sv));
            }
            try {
                return DbValue::make_int(std::stoll(std::string(sv)));
            } catch (...) {
                return DbValue::make_string(std::string(sv));
            }
        }
        case MYSQL_TYPE_FLOAT:
        case MYSQL_TYPE_DOUBLE:
        case MYSQL_TYPE_DECIMAL:
        case MYSQL_TYPE_NEWDECIMAL: {
            try {
                return DbValue::make_double(std::stod(std::string(sv)));
            } catch (...) {
                return DbValue::make_string(std::string(sv));
            }
        }
        case MYSQL_TYPE_DATE:
        case MYSQL_TYPE_NEWDATE: {
            auto dt = parse_db_datetime(sv);
            if (dt) {
                dt->kind = DbDateTime::Kind::Date;
                return DbValue::make_datetime(*dt);
            }
            return DbValue::make_array();
        }
        case MYSQL_TYPE_TIME: {
            auto dt = parse_db_datetime(sv);
            if (dt) {
                dt->kind = DbDateTime::Kind::Time;
                return DbValue::make_datetime(*dt);
            }
            return DbValue::make_array();
        }
        case MYSQL_TYPE_DATETIME:
        case MYSQL_TYPE_TIMESTAMP: {
            auto dt = parse_db_datetime(sv);
            if (dt) {
                dt->kind = DbDateTime::Kind::DateTime;
                return DbValue::make_datetime(*dt);
            }
            return DbValue::make_array();
        }
        case MYSQL_TYPE_BIT: {
            uint64_t acc = 0;
            for (unsigned long b = 0; b < len && b < 8; ++b) {
                acc = (acc << 8) | static_cast<unsigned char>(data[b]);
            }
            if (field.length == 1) {
                return DbValue::make_bool(acc != 0);
            }
            return DbValue::make_int(static_cast<int64_t>(acc));
        }
        default:
            return DbValue::make_string(std::string(sv));
    }
}

} // namespace

bool MariaDBExecutor::is_retryable_error(unsigned int err_no) {
    return err_no == CR_SERVER_GONE_ERROR ||
           err_no == CR_SERVER_LOST ||
           err_no == CR_SERVER_LOST_EXTENDED ||
           err_no == CR_CONNECTION_ERROR ||
           err_no == ER_LOCK_DEADLOCK ||
           err_no == ER_LOCK_WAIT_TIMEOUT;
}

DbResult MariaDBExecutor::run_raw_on_conn(MariaDBConnection& conn, const std::string& sql, unsigned int& err_no_out) {
    err_no_out = 0;
    DbResult out;

    if (mysql_real_query(conn.mysql, sql.c_str(), static_cast<unsigned long>(sql.size())) != 0) {
        err_no_out = mysql_errno(conn.mysql);
        out.ok = false;
        out.error = mysql_error(conn.mysql);
        if (out.error.empty()) {
            out.error = "MariaDB query failed (errno " + std::to_string(err_no_out) + ")";
        }
        return out;
    }

    bool first_result = true;
    int next_rc = 0;
    do {
        MYSQL_RES* res = mysql_store_result(conn.mysql);
        if (res) {
            ScopeGuard free_res{[res] { mysql_free_result(res); }};
            const unsigned int num_fields = mysql_num_fields(res);
            MYSQL_FIELD* fields = mysql_fetch_fields(res);

            out.columns.clear();
            out.columns.reserve(num_fields);
            for (unsigned int i = 0; i < num_fields; ++i) {
                out.columns.emplace_back(fields[i].name ? fields[i].name : "");
            }

            out.rows.clear();
            MYSQL_ROW row = nullptr;
            while ((row = mysql_fetch_row(res)) != nullptr) {
                unsigned long* lengths = mysql_fetch_lengths(res);
                DbRow r;
                r.reserve(num_fields);
                for (unsigned int i = 0; i < num_fields; ++i) {
                    r.push_back(raw_field_to_value(fields[i], row[i], lengths ? lengths[i] : 0));
                }
                out.rows.push_back(std::move(r));
            }
        } else {
            const unsigned int err = mysql_errno(conn.mysql);
            if (err != 0) {
                err_no_out = err;
                out.ok = false;
                out.error = mysql_error(conn.mysql);
                return out;
            }
            const my_ulonglong aff = mysql_affected_rows(conn.mysql);
            if (aff != static_cast<my_ulonglong>(-1)) {
                out.affected_rows = static_cast<uint64_t>(aff);
            }
            const my_ulonglong ins = mysql_insert_id(conn.mysql);
            if (ins != 0 || first_result) {
                out.insert_id = static_cast<uint64_t>(ins);
            }
        }
        first_result = false;
        next_rc = mysql_next_result(conn.mysql);
        if (next_rc > 0) {
            err_no_out = mysql_errno(conn.mysql);
            out.ok = false;
            out.error = mysql_error(conn.mysql);
            return out;
        }
    } while (next_rc == 0);

    out.ok = true;
    return out;
}

DbResult MariaDBExecutor::run_prepared_on_conn(MariaDBConnection& conn, const std::string& sql,
                                               const std::vector<DbValue>& params, unsigned int& err_no_out) {
    err_no_out = 0;
    DbResult out;

    std::string prep_err;
    CachedStmt* cached = conn.get_or_prepare(sql, prep_err, err_no_out);
    if (!cached) {
        out.ok = false;
        out.error = prep_err;
        return out;
    }

    if (params.size() != cached->param_count) {
        out.ok = false;
        out.error = "Prepared statement parameter mismatch: got " +
                    std::to_string(params.size()) + ", expected " +
                    std::to_string(cached->param_count);
        return out;
    }

    MYSQL_STMT* stmt = cached->stmt;
    ScopeGuard cleanup_stmt{[stmt] {
        mysql_stmt_free_result(stmt);
        mysql_stmt_reset(stmt);
    }};

    // Bind input parameters
    std::vector<ParamBuffer> pbufs(params.size());
    std::vector<MYSQL_BIND> pbinds(params.size());
    if (!params.empty()) {
        std::memset(pbinds.data(), 0, sizeof(MYSQL_BIND) * pbinds.size());
        for (std::size_t i = 0; i < params.size(); ++i) {
            const DbValue& v = params[i];
            ParamBuffer& pb = pbufs[i];
            MYSQL_BIND& b = pbinds[i];

            switch (v.type) {
                case DbValue::Type::Null:
                    pb.is_null = 1;
                    b.buffer_type = MYSQL_TYPE_NULL;
                    b.is_null = &pb.is_null;
                    break;
                case DbValue::Type::Bool:
                    pb.tiny_val = v.bool_val ? 1 : 0;
                    b.buffer_type = MYSQL_TYPE_TINY;
                    b.buffer = &pb.tiny_val;
                    b.buffer_length = sizeof(pb.tiny_val);
                    break;
                case DbValue::Type::Int64:
                    pb.i64_val = v.int_val;
                    b.buffer_type = MYSQL_TYPE_LONGLONG;
                    b.buffer = &pb.i64_val;
                    b.buffer_length = sizeof(pb.i64_val);
                    break;
                case DbValue::Type::Double:
                    pb.dbl_val = v.double_val;
                    b.buffer_type = MYSQL_TYPE_DOUBLE;
                    b.buffer = &pb.dbl_val;
                    b.buffer_length = sizeof(pb.dbl_val);
                    break;
                case DbValue::Type::DateTime:
                    std::memset(&pb.time_val, 0, sizeof(MYSQL_TIME));
                    pb.time_val.year = static_cast<unsigned int>(v.dt_val.year);
                    pb.time_val.month = static_cast<unsigned int>(v.dt_val.month);
                    pb.time_val.day = static_cast<unsigned int>(v.dt_val.day);
                    pb.time_val.hour = static_cast<unsigned int>(v.dt_val.hour);
                    pb.time_val.minute = static_cast<unsigned int>(v.dt_val.minute);
                    pb.time_val.second = static_cast<unsigned int>(v.dt_val.second);
                    if (v.dt_val.kind == DbDateTime::Kind::Date) {
                        b.buffer_type = MYSQL_TYPE_DATE;
                    } else if (v.dt_val.kind == DbDateTime::Kind::Time) {
                        b.buffer_type = MYSQL_TYPE_TIME;
                    } else {
                        b.buffer_type = MYSQL_TYPE_DATETIME;
                    }
                    b.buffer = &pb.time_val;
                    b.buffer_length = sizeof(MYSQL_TIME);
                    break;
                case DbValue::Type::String:
                case DbValue::Type::Array:
                case DbValue::Type::Map:
                    pb.str_val = (v.type == DbValue::Type::String) ? v.str_val : v.to_sqf_literal();
                    pb.str_len = static_cast<unsigned long>(pb.str_val.size());
                    b.buffer_type = MYSQL_TYPE_STRING;
                    b.buffer = pb.str_val.empty() ? const_cast<char*>("") : pb.str_val.data();
                    b.buffer_length = pb.str_len;
                    b.length = &pb.str_len;
                    break;
            }
        }

        if (mysql_stmt_bind_param(stmt, pbinds.data()) != 0) {
            err_no_out = mysql_stmt_errno(stmt);
            out.ok = false;
            out.error = mysql_stmt_error(stmt);
            return out;
        }
    }

    if (mysql_stmt_execute(stmt) != 0) {
        err_no_out = mysql_stmt_errno(stmt);
        out.ok = false;
        out.error = mysql_stmt_error(stmt);
        return out;
    }

    MYSQL_RES* meta = mysql_stmt_result_metadata(stmt);
    ScopeGuard free_meta{[meta] {
        if (meta) mysql_free_result(meta);
    }};

    out.insert_id = static_cast<uint64_t>(mysql_stmt_insert_id(stmt));
    const my_ulonglong aff = mysql_stmt_affected_rows(stmt);
    if (aff != static_cast<my_ulonglong>(-1)) {
        out.affected_rows = static_cast<uint64_t>(aff);
    }

    if (!meta) {
        out.ok = true;
        return out;
    }

    if (mysql_stmt_store_result(stmt) != 0) {
        err_no_out = mysql_stmt_errno(stmt);
        out.ok = false;
        out.error = mysql_stmt_error(stmt);
        return out;
    }

    const unsigned int num_fields = mysql_num_fields(meta);
    MYSQL_FIELD* fields = mysql_fetch_fields(meta);

    out.columns.reserve(num_fields);
    std::vector<ResultColumnBuffer> cols(num_fields);
    std::vector<MYSQL_BIND> rbinds(num_fields);
    std::memset(rbinds.data(), 0, sizeof(MYSQL_BIND) * num_fields);

    for (unsigned int i = 0; i < num_fields; ++i) {
        out.columns.emplace_back(fields[i].name ? fields[i].name : "");
        ResultColumnBuffer& cb = cols[i];
        MYSQL_BIND& rb = rbinds[i];
        cb.is_unsigned = (fields[i].flags & UNSIGNED_FLAG) != 0;

        switch (fields[i].type) {
            case MYSQL_TYPE_TINY:
                cb.kind = ResultColumnBuffer::Kind::Tiny;
                rb.buffer_type = MYSQL_TYPE_TINY;
                rb.buffer = cb.is_unsigned ? static_cast<void*>(&cb.u8_val) : static_cast<void*>(&cb.i8_val);
                rb.buffer_length = sizeof(cb.i8_val);
                rb.is_unsigned = cb.is_unsigned ? 1 : 0;
                break;
            case MYSQL_TYPE_SHORT:
            case MYSQL_TYPE_YEAR:
                cb.kind = ResultColumnBuffer::Kind::Short;
                rb.buffer_type = MYSQL_TYPE_SHORT;
                rb.buffer = cb.is_unsigned ? static_cast<void*>(&cb.u16_val) : static_cast<void*>(&cb.i16_val);
                rb.buffer_length = sizeof(cb.i16_val);
                rb.is_unsigned = cb.is_unsigned ? 1 : 0;
                break;
            case MYSQL_TYPE_INT24:
            case MYSQL_TYPE_LONG:
                cb.kind = ResultColumnBuffer::Kind::Long;
                rb.buffer_type = MYSQL_TYPE_LONG;
                rb.buffer = cb.is_unsigned ? static_cast<void*>(&cb.u32_val) : static_cast<void*>(&cb.i32_val);
                rb.buffer_length = sizeof(cb.i32_val);
                rb.is_unsigned = cb.is_unsigned ? 1 : 0;
                break;
            case MYSQL_TYPE_LONGLONG:
                cb.kind = ResultColumnBuffer::Kind::LongLong;
                rb.buffer_type = MYSQL_TYPE_LONGLONG;
                rb.buffer = cb.is_unsigned ? static_cast<void*>(&cb.u64_val) : static_cast<void*>(&cb.i64_val);
                rb.buffer_length = sizeof(cb.i64_val);
                rb.is_unsigned = cb.is_unsigned ? 1 : 0;
                break;
            case MYSQL_TYPE_FLOAT:
                cb.kind = ResultColumnBuffer::Kind::Float;
                rb.buffer_type = MYSQL_TYPE_FLOAT;
                rb.buffer = &cb.flt_val;
                rb.buffer_length = sizeof(cb.flt_val);
                break;
            case MYSQL_TYPE_DOUBLE:
                cb.kind = ResultColumnBuffer::Kind::Double;
                rb.buffer_type = MYSQL_TYPE_DOUBLE;
                rb.buffer = &cb.dbl_val;
                rb.buffer_length = sizeof(cb.dbl_val);
                break;
            case MYSQL_TYPE_DATE:
            case MYSQL_TYPE_NEWDATE:
                cb.kind = ResultColumnBuffer::Kind::Date;
                rb.buffer_type = MYSQL_TYPE_DATE;
                rb.buffer = &cb.time_val;
                rb.buffer_length = sizeof(MYSQL_TIME);
                break;
            case MYSQL_TYPE_TIME:
                cb.kind = ResultColumnBuffer::Kind::Time;
                rb.buffer_type = MYSQL_TYPE_TIME;
                rb.buffer = &cb.time_val;
                rb.buffer_length = sizeof(MYSQL_TIME);
                break;
            case MYSQL_TYPE_DATETIME:
            case MYSQL_TYPE_TIMESTAMP:
                cb.kind = ResultColumnBuffer::Kind::DateTime;
                rb.buffer_type = MYSQL_TYPE_DATETIME;
                rb.buffer = &cb.time_val;
                rb.buffer_length = sizeof(MYSQL_TIME);
                break;
            default:
                // Handles VARCHAR, TEXT, MEDIUMTEXT, LONGTEXT, BLOB, LONGBLOB, JSON, DECIMAL, BIT, ENUM, SET
                // safely via small initial scratch buffer + dynamic mysql_stmt_fetch_column on truncation
                cb.kind = ResultColumnBuffer::Kind::DynamicString;
                cb.is_bit = (fields[i].type == MYSQL_TYPE_BIT);
                cb.is_bool_hint = cb.is_bit && (fields[i].length == 1);
                cb.scratch.resize(ResultColumnBuffer::kInitialScratch);
                rb.buffer_type = (fields[i].type == MYSQL_TYPE_BIT) ? MYSQL_TYPE_BIT : MYSQL_TYPE_STRING;
                rb.buffer = cb.scratch.data();
                rb.buffer_length = static_cast<unsigned long>(cb.scratch.size());
                break;
        }

        rb.length = &cb.actual_len;
        rb.is_null = &cb.is_null;
        rb.error = &cb.error;
    }

    if (mysql_stmt_bind_result(stmt, rbinds.data()) != 0) {
        err_no_out = mysql_stmt_errno(stmt);
        out.ok = false;
        out.error = mysql_stmt_error(stmt);
        return out;
    }

    const my_ulonglong num_rows = mysql_stmt_num_rows(stmt);
    if (num_rows > 0 && num_rows < 1000000) {
        out.rows.reserve(static_cast<std::size_t>(num_rows));
    }

    while (true) {
        const int rc = mysql_stmt_fetch(stmt);
        if (rc == MYSQL_NO_DATA) {
            break;
        }
        if (rc != 0 && rc != MYSQL_DATA_TRUNCATED) {
            err_no_out = mysql_stmt_errno(stmt);
            out.ok = false;
            out.error = mysql_stmt_error(stmt);
            return out;
        }

        DbRow row;
        row.reserve(num_fields);
        for (unsigned int i = 0; i < num_fields; ++i) {
            ResultColumnBuffer& cb = cols[i];
            if (cb.is_null) {
                row.push_back(DbValue::make_null());
                continue;
            }

            switch (cb.kind) {
                case ResultColumnBuffer::Kind::Tiny:
                    row.push_back(DbValue::make_int(cb.is_unsigned ? static_cast<int64_t>(cb.u8_val)
                                                                   : static_cast<int64_t>(cb.i8_val)));
                    break;
                case ResultColumnBuffer::Kind::Short:
                    row.push_back(DbValue::make_int(cb.is_unsigned ? static_cast<int64_t>(cb.u16_val)
                                                                   : static_cast<int64_t>(cb.i16_val)));
                    break;
                case ResultColumnBuffer::Kind::Long:
                    row.push_back(DbValue::make_int(cb.is_unsigned ? static_cast<int64_t>(cb.u32_val)
                                                                   : static_cast<int64_t>(cb.i32_val)));
                    break;
                case ResultColumnBuffer::Kind::LongLong:
                    if (cb.is_unsigned && cb.u64_val > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
                        row.push_back(DbValue::make_string(std::to_string(cb.u64_val)));
                    } else {
                        row.push_back(DbValue::make_int(cb.is_unsigned ? static_cast<int64_t>(cb.u64_val)
                                                                       : cb.i64_val));
                    }
                    break;
                case ResultColumnBuffer::Kind::Float:
                    row.push_back(DbValue::make_double(static_cast<double>(cb.flt_val)));
                    break;
                case ResultColumnBuffer::Kind::Double:
                    row.push_back(DbValue::make_double(cb.dbl_val));
                    break;
                case ResultColumnBuffer::Kind::Date: {
                    DbDateTime dt;
                    dt.kind = DbDateTime::Kind::Date;
                    dt.year = static_cast<int>(cb.time_val.year);
                    dt.month = static_cast<int>(cb.time_val.month);
                    dt.day = static_cast<int>(cb.time_val.day);
                    row.push_back(DbValue::make_datetime(dt));
                    break;
                }
                case ResultColumnBuffer::Kind::Time: {
                    DbDateTime dt;
                    dt.kind = DbDateTime::Kind::Time;
                    dt.hour = static_cast<int>(cb.time_val.hour);
                    dt.minute = static_cast<int>(cb.time_val.minute);
                    dt.second = static_cast<int>(cb.time_val.second);
                    row.push_back(DbValue::make_datetime(dt));
                    break;
                }
                case ResultColumnBuffer::Kind::DateTime: {
                    DbDateTime dt;
                    dt.kind = DbDateTime::Kind::DateTime;
                    dt.year = static_cast<int>(cb.time_val.year);
                    dt.month = static_cast<int>(cb.time_val.month);
                    dt.day = static_cast<int>(cb.time_val.day);
                    dt.hour = static_cast<int>(cb.time_val.hour);
                    dt.minute = static_cast<int>(cb.time_val.minute);
                    dt.second = static_cast<int>(cb.time_val.second);
                    row.push_back(DbValue::make_datetime(dt));
                    break;
                }
                case ResultColumnBuffer::Kind::DynamicString: {
                    std::string val;
                    if (cb.actual_len > 0) {
                        if (cb.actual_len <= cb.scratch.size()) {
                            val.assign(cb.scratch.data(), cb.actual_len);
                        } else {
                            // Dynamically fetch full LONGTEXT / MEDIUMTEXT / JSON payload with exact allocation
                            val.resize(cb.actual_len);
                            MYSQL_BIND fetch_bind{};
                            fetch_bind.buffer_type = cb.is_bit ? MYSQL_TYPE_BIT : MYSQL_TYPE_STRING;
                            fetch_bind.buffer = val.data();
                            fetch_bind.buffer_length = cb.actual_len;
                            unsigned long fetched_len = 0;
                            fetch_bind.length = &fetched_len;
                            if (mysql_stmt_fetch_column(stmt, &fetch_bind, i, 0) != 0) {
                                err_no_out = mysql_stmt_errno(stmt);
                                out.ok = false;
                                out.error = mysql_stmt_error(stmt);
                                return out;
                            }
                            if (fetched_len < val.size()) {
                                val.resize(fetched_len);
                            }
                        }
                    }

                    if (cb.is_bit) {
                        uint64_t acc = 0;
                        for (std::size_t b = 0; b < val.size() && b < 8; ++b) {
                            acc = (acc << 8) | static_cast<unsigned char>(val[b]);
                        }
                        if (cb.is_bool_hint) {
                            row.push_back(DbValue::make_bool(acc != 0));
                        } else {
                            row.push_back(DbValue::make_int(static_cast<int64_t>(acc)));
                        }
                    } else if (fields[i].type == MYSQL_TYPE_DECIMAL || fields[i].type == MYSQL_TYPE_NEWDECIMAL) {
                        try {
                            row.push_back(DbValue::make_double(std::stod(val)));
                        } catch (...) {
                            row.push_back(DbValue::make_string(std::move(val)));
                        }
                    } else {
                        row.push_back(DbValue::make_string(std::move(val)));
                    }
                    break;
                }
            }
        }

        out.rows.push_back(std::move(row));
    }

    out.ok = true;
    return out;
}

DbResult MariaDBExecutor::execute_raw(MariaDBPool& pool, const std::string& sql, int retries) {
    const auto t0 = std::chrono::steady_clock::now();
    if (retries < 0) retries = 0;

    DbResult res;
    for (int attempt = 0; attempt <= retries; ++attempt) {
        std::string acq_err;
        auto lease = pool.acquire(acq_err);
        if (!lease) {
            res = DbResult::failure(acq_err);
            break;
        }
        unsigned int err_no = 0;
        res = run_raw_on_conn(*lease, sql, err_no);
        if (res.ok) {
            break;
        }
        if (is_retryable_error(err_no) && attempt < retries) {
            std::string rec_err;
            if (!lease->connect(pool.config(), rec_err)) {
                lease.discard();
            }
            continue;
        }
        if (err_no == CR_SERVER_GONE_ERROR || err_no == CR_SERVER_LOST) {
            lease.discard();
        }
        break;
    }

    const auto t1 = std::chrono::steady_clock::now();
    res.duration_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    pool.record_query(res.ok, res.duration_ms);
    return res;
}

DbResult MariaDBExecutor::execute_prepared(MariaDBPool& pool, const std::string& sql,
                                           const std::vector<DbValue>& params, int retries) {
    const auto t0 = std::chrono::steady_clock::now();
    if (retries < 0) retries = 0;

    DbResult res;
    for (int attempt = 0; attempt <= retries; ++attempt) {
        std::string acq_err;
        auto lease = pool.acquire(acq_err);
        if (!lease) {
            res = DbResult::failure(acq_err);
            break;
        }
        unsigned int err_no = 0;
        res = run_prepared_on_conn(*lease, sql, params, err_no);
        if (res.ok) {
            break;
        }
        if (is_retryable_error(err_no) && attempt < retries) {
            std::string rec_err;
            if (!lease->connect(pool.config(), rec_err)) {
                lease.discard();
            }
            continue;
        }
        if (err_no == CR_SERVER_GONE_ERROR || err_no == CR_SERVER_LOST) {
            lease.discard();
        }
        break;
    }

    const auto t1 = std::chrono::steady_clock::now();
    res.duration_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    pool.record_query(res.ok, res.duration_ms);
    return res;
}

DbResult MariaDBExecutor::execute_batch(MariaDBPool& pool, const std::vector<StatementSpec>& statements,
                                        bool transactional, int retries) {
    const auto t0 = std::chrono::steady_clock::now();
    if (statements.empty()) {
        return DbResult::failure("Empty batch / transaction");
    }
    if (retries < 0) retries = 0;

    DbResult final_res;
    for (int attempt = 0; attempt <= retries; ++attempt) {
        std::string acq_err;
        auto lease = pool.acquire(acq_err);
        if (!lease) {
            final_res = DbResult::failure(acq_err);
            break;
        }

        unsigned int err_no = 0;
        bool failed = false;
        uint64_t total_affected = 0;
        uint64_t last_insert_id = 0;

        if (transactional) {
            DbResult begin_r = run_raw_on_conn(*lease, "START TRANSACTION", err_no);
            if (!begin_r.ok) {
                final_res = std::move(begin_r);
                failed = true;
            }
        }

        if (!failed) {
            for (const auto& st : statements) {
                DbResult step = st.use_prepared
                    ? run_prepared_on_conn(*lease, st.sql, st.params, err_no)
                    : run_raw_on_conn(*lease, st.sql, err_no);

                if (!step.ok) {
                    final_res = std::move(step);
                    failed = true;
                    break;
                }
                total_affected += step.affected_rows;
                if (step.insert_id != 0) last_insert_id = step.insert_id;
                final_res = std::move(step);
            }
        }

        if (!failed && transactional) {
            unsigned int commit_err = 0;
            DbResult commit_r = run_raw_on_conn(*lease, "COMMIT", commit_err);
            if (!commit_r.ok) {
                err_no = commit_err;
                final_res = std::move(commit_r);
                failed = true;
            }
        }

        if (!failed) {
            final_res.affected_rows = total_affected;
            if (last_insert_id != 0) final_res.insert_id = last_insert_id;
            break;
        }

        if (transactional && lease->connected) {
            unsigned int rb_err = 0;
            run_raw_on_conn(*lease, "ROLLBACK", rb_err);
        }

        if (is_retryable_error(err_no) && attempt < retries) {
            std::string rec_err;
            if (!lease->connect(pool.config(), rec_err)) {
                lease.discard();
            }
            continue;
        }
        if (err_no == CR_SERVER_GONE_ERROR || err_no == CR_SERVER_LOST) {
            lease.discard();
        }
        break;
    }

    const auto t1 = std::chrono::steady_clock::now();
    final_res.duration_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    pool.record_query(final_res.ok, final_res.duration_ms);
    return final_res;
}

} // namespace extdb4
