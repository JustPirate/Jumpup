#pragma once

#include "jumpup/common/types.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::diag {

enum class LogLevel : uint8_t {
    Trace,
    Debug,
    Info,
    Warn,
    Error,
    Critical
};

[[nodiscard]] std::string_view to_string(LogLevel level) noexcept;
[[nodiscard]] common::Result<LogLevel> parse_log_level(std::string_view text);

struct LogField {
    std::string key{};
    std::string value{};

    bool operator==(const LogField&) const = default;
};

struct LogRecord {
    std::chrono::system_clock::time_point timestamp{};
    LogLevel level = LogLevel::Info;
    std::string component{};
    std::string message{};
    std::vector<LogField> fields{};
};

[[nodiscard]] std::string format_log_record(const LogRecord& record);

class ILogSink {
public:
    virtual ~ILogSink() = default;
    virtual void write(const LogRecord& record) = 0;
};

class ConsoleLogSink final : public ILogSink {
public:
    ConsoleLogSink();
    explicit ConsoleLogSink(std::ostream& os);

    void write(const LogRecord& record) override;

private:
    std::ostream* os_;
    std::mutex mutex_{};
};

class RotatingFileLogSink final : public ILogSink {
public:
    [[nodiscard]] static common::Result<std::shared_ptr<RotatingFileLogSink>>
    create(const std::filesystem::path& path,
           std::size_t max_file_bytes = 5u * 1024u * 1024u,
           std::size_t max_files = 3u);

    void write(const LogRecord& record) override;

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    }

private:
    RotatingFileLogSink(std::filesystem::path path,
                        std::size_t max_file_bytes,
                        std::size_t max_files,
                        std::ofstream stream,
                        std::size_t initial_size);

    void rotate_locked();

    std::filesystem::path path_;
    std::size_t max_file_bytes_;
    std::size_t max_files_;
    std::mutex mutex_{};
    std::ofstream stream_;
    std::size_t current_size_ = 0;
};

[[nodiscard]] common::Result<std::shared_ptr<ILogSink>> create_journal_sink();

class Logger {
public:
    Logger() = default;

    void set_level(LogLevel level) noexcept;
    [[nodiscard]] LogLevel level() const noexcept;
    [[nodiscard]] bool should_log(LogLevel level) const noexcept;

    void add_sink(std::shared_ptr<ILogSink> sink);
    void clear_sinks();
    [[nodiscard]] std::size_t sink_count() const;

    void log(LogLevel level,
             std::string_view component,
             std::string_view message,
             std::vector<LogField> fields = {});

    void trace(std::string_view component,
               std::string_view message,
               std::vector<LogField> fields = {});
    void debug(std::string_view component,
               std::string_view message,
               std::vector<LogField> fields = {});
    void info(std::string_view component,
              std::string_view message,
              std::vector<LogField> fields = {});
    void warn(std::string_view component,
              std::string_view message,
              std::vector<LogField> fields = {});
    void error(std::string_view component,
               std::string_view message,
               std::vector<LogField> fields = {});
    void critical(std::string_view component,
                  std::string_view message,
                  std::vector<LogField> fields = {});

private:
    mutable std::mutex mutex_{};
    LogLevel min_level_ = LogLevel::Info;
    std::vector<std::shared_ptr<ILogSink>> sinks_{};
};

[[nodiscard]] Logger& default_logger();

}  // namespace jumpup::diag
