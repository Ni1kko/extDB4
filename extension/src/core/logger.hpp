#pragma once

#include "core/string_utils.hpp"

#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>

namespace extdb4 {

enum class LogLevel {
    Debug = 0,
    Info = 1,
    Warn = 2,
    Error = 3
};

class Logger {
public:
    Logger() = default;
    ~Logger() { close(); }

    bool init(const std::filesystem::path& base_dir, bool flush_each = true, LogLevel min_level = LogLevel::Info) {
        std::lock_guard<std::mutex> lock(mutex_);
        flush_ = flush_each;
        min_level_ = min_level;

        const std::time_t now = std::time(nullptr);
        const std::tm tm = safe_localtime(now);

        static constexpr const char* kMonths[12] = {
            "January", "February", "March", "April", "May", "June",
            "July", "August", "September", "October", "November", "December"
        };
        static constexpr const char* kDays[7] = {
            "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
        };

        std::filesystem::path dir = base_dir / "logs" /
            std::to_string(tm.tm_year + 1900) /
            kMonths[tm.tm_mon % 12] /
            (std::string(kDays[tm.tm_wday % 7]) + " (" + number_to_ordinal(static_cast<std::size_t>(tm.tm_mday)) + ")");

        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log_dir_ = dir;

        std::ostringstream fname;
        fname << "extDB4_"
              << std::setw(2) << std::setfill('0') << tm.tm_hour << "-"
              << std::setw(2) << std::setfill('0') << tm.tm_min << "-"
              << std::setw(2) << std::setfill('0') << tm.tm_sec << ".log";

        log_file_path_ = dir / fname.str();
        stream_.open(log_file_path_, std::ios::out | std::ios::app);
        return stream_.is_open();
    }

    void close() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stream_.is_open()) {
            stream_.flush();
            stream_.close();
        }
    }

    void set_level(LogLevel lvl) {
        std::lock_guard<std::mutex> lock(mutex_);
        min_level_ = lvl;
    }

    void set_flush(bool f) {
        std::lock_guard<std::mutex> lock(mutex_);
        flush_ = f;
    }

    std::filesystem::path log_dir() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return log_dir_;
    }

    std::filesystem::path log_file() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return log_file_path_;
    }

    void write(LogLevel level, std::string_view message) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (static_cast<int>(level) < static_cast<int>(min_level_)) return;
        if (!stream_.is_open()) return;

        const auto now = std::chrono::system_clock::now();
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
        const std::time_t t = std::chrono::system_clock::to_time_t(now);
        const std::tm tm = safe_localtime(t);

        const char* tag = "INFO ";
        switch (level) {
            case LogLevel::Debug: tag = "DEBUG"; break;
            case LogLevel::Info:  tag = "INFO "; break;
            case LogLevel::Warn:  tag = "WARN "; break;
            case LogLevel::Error: tag = "ERROR"; break;
        }

        stream_ << "["
                << (tm.tm_year + 1900) << "-"
                << std::setw(2) << std::setfill('0') << (tm.tm_mon + 1) << "-"
                << std::setw(2) << std::setfill('0') << tm.tm_mday << " "
                << std::setw(2) << std::setfill('0') << tm.tm_hour << ":"
                << std::setw(2) << std::setfill('0') << tm.tm_min << ":"
                << std::setw(2) << std::setfill('0') << tm.tm_sec << "."
                << std::setw(3) << std::setfill('0') << ms.count()
                << "] [" << tag << "] " << message << "\n";

        if (flush_ || level >= LogLevel::Warn) {
            stream_.flush();
        }
    }

    void debug(std::string_view m) { write(LogLevel::Debug, m); }
    void info(std::string_view m)  { write(LogLevel::Info, m); }
    void warn(std::string_view m)  { write(LogLevel::Warn, m); }
    void error(std::string_view m) { write(LogLevel::Error, m); }

private:
    mutable std::mutex mutex_;
    std::ofstream stream_;
    std::filesystem::path log_dir_;
    std::filesystem::path log_file_path_;
    bool flush_ = true;
    LogLevel min_level_ = LogLevel::Info;
};

} // namespace extdb4
