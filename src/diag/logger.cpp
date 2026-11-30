#include "jumpup/diag/logger.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <system_error>
#include <utility>

#if defined(__linux__) && JUMPUP_HAVE_SYSTEMD
#define SD_JOURNAL_SUPPRESS_LOCATION
#include <sys/uio.h>
#include <systemd/sd-journal.h>
#endif

namespace jumpup::diag {

namespace {

std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char ch : sv) {
        out.push_back(static_cast<char>(
            std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

std::string sanitize_single_line(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char ch : sv) {
        if (ch == '\n') {
            out.append("\\n");
        } else if (ch == '\r') {
            out.append("\\r");
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::string format_utc_timestamp(std::chrono::system_clock::time_point tp) {
    if (tp == std::chrono::system_clock::time_point{}) {
        tp = std::chrono::system_clock::now();
    }
    const auto ms_total = std::chrono::duration_cast<std::chrono::milliseconds>(
        tp.time_since_epoch());
    auto secs = std::chrono::duration_cast<std::chrono::seconds>(ms_total);
    auto ms = (ms_total - secs).count();
    if (ms < 0) {
        secs -= std::chrono::seconds(1);
        ms += 1000;
    }

    const std::time_t t = secs.count();
    std::tm tm_utc{};
#if defined(_WIN32)
    ::gmtime_s(&tm_utc, &t);
#else
    ::gmtime_r(&t, &tm_utc);
#endif

    char buf[128]{};
    const unsigned long long ms_u = static_cast<unsigned long long>(
        std::clamp<long long>(ms, 0, 999));
    std::snprintf(buf, sizeof(buf),
                  "%04d-%02d-%02dT%02d:%02d:%02d.%03lluZ",
                  tm_utc.tm_year + 1900, tm_utc.tm_mon + 1, tm_utc.tm_mday,
                  tm_utc.tm_hour, tm_utc.tm_min, tm_utc.tm_sec, ms_u);
    return std::string(buf);
}

#if defined(__linux__) && JUMPUP_HAVE_SYSTEMD
int syslog_priority_for(LogLevel lvl) noexcept {
    switch (lvl) {
        case LogLevel::Trace:
        case LogLevel::Debug:
            return 7;  // LOG_DEBUG
        case LogLevel::Info:
            return 6;  // LOG_INFO
        case LogLevel::Warn:
            return 4;  // LOG_WARNING
        case LogLevel::Error:
            return 3;  // LOG_ERR
        case LogLevel::Critical:
            return 2;  // LOG_CRIT
    }
    return 6;
}

std::string sanitize_journal_key(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (const char ch : raw) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if ((u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || u == '_') {
            out.push_back(ch);
        } else if (u >= 'a' && u <= 'z') {
            out.push_back(static_cast<char>(u - 'a' + 'A'));
        } else {
            out.push_back('_');
        }
    }
    if (out.empty()) {
        out = "FIELD";
    }
    return out;
}

class JournalLogSink final : public ILogSink {
public:
    void write(const LogRecord& record) override {
        std::vector<std::string> fields;
        fields.reserve(4 + record.fields.size());

        fields.push_back("PRIORITY=" +
                         std::to_string(syslog_priority_for(record.level)));
        fields.push_back("SYSLOG_IDENTIFIER=jumpup");
        fields.push_back("MESSAGE=" + record.message);
        if (!record.component.empty()) {
            fields.push_back("JUMPUP_COMPONENT=" + record.component);
        }
        for (const auto& f : record.fields) {
            fields.push_back("JUMPUP_FIELD_" + sanitize_journal_key(f.key) +
                             "=" + f.value);
        }

        std::vector<struct iovec> iov;
        iov.reserve(fields.size());
        for (auto& kv : fields) {
            struct iovec v {};
            v.iov_base = kv.data();
            v.iov_len = kv.size();
            iov.push_back(v);
        }

        // Treat missing /run/systemd/journal/socket as non-fatal.
        std::lock_guard<std::mutex> lock(mutex_);
        (void)::sd_journal_sendv(iov.data(), static_cast<int>(iov.size()));
    }

private:
    std::mutex mutex_{};
};
#endif

}  // namespace

std::string_view to_string(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Trace:
            return "TRACE";
        case LogLevel::Debug:
            return "DEBUG";
        case LogLevel::Info:
            return "INFO";
        case LogLevel::Warn:
            return "WARN";
        case LogLevel::Error:
            return "ERROR";
        case LogLevel::Critical:
            return "CRITICAL";
    }
    return "INFO";
}

common::Result<LogLevel> parse_log_level(std::string_view text) {
    const std::string lower = to_lower_ascii(text);
    if (lower == "trace") {
        return common::Result<LogLevel>::ok(LogLevel::Trace);
    }
    if (lower == "debug") {
        return common::Result<LogLevel>::ok(LogLevel::Debug);
    }
    if (lower == "info") {
        return common::Result<LogLevel>::ok(LogLevel::Info);
    }
    if (lower == "warn" || lower == "warning") {
        return common::Result<LogLevel>::ok(LogLevel::Warn);
    }
    if (lower == "error") {
        return common::Result<LogLevel>::ok(LogLevel::Error);
    }
    if (lower == "critical") {
        return common::Result<LogLevel>::ok(LogLevel::Critical);
    }
    return common::Result<LogLevel>::err(
        EINVAL, "unknown log level: '" + std::string(text) + "'");
}

std::string format_log_record(const LogRecord& record) {
    std::string out;
    out.reserve(128);
    out.append(format_utc_timestamp(record.timestamp));
    out.append(" [");
    out.append(to_string(record.level));
    out.push_back(']');
    if (!record.component.empty()) {
        out.append(" [");
        out.append(sanitize_single_line(record.component));
        out.push_back(']');
    }
    out.push_back(' ');
    out.append(sanitize_single_line(record.message));
    for (const auto& field : record.fields) {
        out.push_back(' ');
        out.append(sanitize_single_line(field.key));
        out.push_back('=');
        out.append(sanitize_single_line(field.value));
    }
    return out;
}

ConsoleLogSink::ConsoleLogSink() : os_(&std::cerr) {}

ConsoleLogSink::ConsoleLogSink(std::ostream& os) : os_(&os) {}

void ConsoleLogSink::write(const LogRecord& record) {
    const std::string line = format_log_record(record);
    std::lock_guard<std::mutex> lock(mutex_);
    if (os_ != nullptr) {
        (*os_) << line << '\n';
        os_->flush();
    }
}

RotatingFileLogSink::RotatingFileLogSink(std::filesystem::path path,
                                         std::size_t max_file_bytes,
                                         std::size_t max_files,
                                         std::ofstream stream,
                                         std::size_t initial_size)
    : path_(std::move(path)),
      max_file_bytes_(max_file_bytes),
      max_files_(max_files),
      stream_(std::move(stream)),
      current_size_(initial_size) {}

common::Result<std::shared_ptr<RotatingFileLogSink>>
RotatingFileLogSink::create(const std::filesystem::path& path,
                            std::size_t max_file_bytes,
                            std::size_t max_files) {
    if (path.empty()) {
        return common::Result<std::shared_ptr<RotatingFileLogSink>>::err(
            EINVAL, "log file path must not be empty");
    }
    if (max_file_bytes == 0u) {
        return common::Result<std::shared_ptr<RotatingFileLogSink>>::err(
            EINVAL, "max_file_bytes must be > 0");
    }
    if (max_files == 0u) {
        return common::Result<std::shared_ptr<RotatingFileLogSink>>::err(
            EINVAL, "max_files must be >= 1");
    }

    std::error_code ec;
    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            return common::Result<std::shared_ptr<RotatingFileLogSink>>::err(
                ec.value() != 0 ? ec.value() : EIO,
                "failed to create log directory '" + parent.string() +
                    "': " + ec.message());
        }
    }

    std::size_t initial_size = 0;
    if (std::filesystem::exists(path, ec) && !ec) {
        const auto fsz = std::filesystem::file_size(path, ec);
        if (!ec) {
            initial_size = static_cast<std::size_t>(fsz);
        }
    }

    std::ofstream ofs(path, std::ios::binary | std::ios::app);
    if (!ofs.is_open()) {
        const int err = errno != 0 ? errno : EIO;
        return common::Result<std::shared_ptr<RotatingFileLogSink>>::err(
            common::Error::from_errno(err, "open log file '" + path.string() + "'"));
    }

    return common::Result<std::shared_ptr<RotatingFileLogSink>>::ok(
        std::shared_ptr<RotatingFileLogSink>(new RotatingFileLogSink(
            path, max_file_bytes, max_files, std::move(ofs), initial_size)));
}

void RotatingFileLogSink::rotate_locked() {
    stream_.close();
    std::error_code ec;

    if (max_files_ > 1u) {
        const std::filesystem::path oldest(
            path_.string() + "." + std::to_string(max_files_ - 1u));
        std::filesystem::remove(oldest, ec);

        for (std::size_t idx = max_files_ - 1u; idx > 1u; --idx) {
            const std::filesystem::path src(path_.string() + "." +
                                            std::to_string(idx - 1u));
            const std::filesystem::path dst(path_.string() + "." +
                                            std::to_string(idx));
            if (std::filesystem::exists(src, ec) && !ec) {
                std::filesystem::rename(src, dst, ec);
            }
        }
        const std::filesystem::path first_backup(path_.string() + ".1");
        if (std::filesystem::exists(path_, ec) && !ec) {
            std::filesystem::rename(path_, first_backup, ec);
        }
    }

    stream_.open(path_, std::ios::binary | std::ios::trunc);
    current_size_ = 0;
}

void RotatingFileLogSink::write(const LogRecord& record) {
    std::string line = format_log_record(record);
    line.push_back('\n');

    std::lock_guard<std::mutex> lock(mutex_);
    if (current_size_ > 0u && current_size_ + line.size() > max_file_bytes_) {
        rotate_locked();
    }
    if (stream_.is_open()) {
        stream_.write(line.data(), static_cast<std::streamsize>(line.size()));
        stream_.flush();
        current_size_ += line.size();
    }
}

common::Result<std::shared_ptr<ILogSink>> create_journal_sink() {
#if defined(__linux__) && JUMPUP_HAVE_SYSTEMD
    return common::Result<std::shared_ptr<ILogSink>>::ok(
        std::make_shared<JournalLogSink>());
#else
    return common::Result<std::shared_ptr<ILogSink>>::err(
        ENOTSUP, "systemd sd-journal sink is not enabled in this build");
#endif
}

void Logger::set_level(LogLevel level) noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    min_level_ = level;
}

LogLevel Logger::level() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return min_level_;
}

bool Logger::should_log(LogLevel level) const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return static_cast<uint8_t>(level) >= static_cast<uint8_t>(min_level_);
}

void Logger::add_sink(std::shared_ptr<ILogSink> sink) {
    if (!sink) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    sinks_.push_back(std::move(sink));
}

void Logger::clear_sinks() {
    std::lock_guard<std::mutex> lock(mutex_);
    sinks_.clear();
}

std::size_t Logger::sink_count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return sinks_.size();
}

void Logger::log(LogLevel level,
                 std::string_view component,
                 std::string_view message,
                 std::vector<LogField> fields) {
    std::vector<std::shared_ptr<ILogSink>> sinks_copy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (static_cast<uint8_t>(level) < static_cast<uint8_t>(min_level_)) {
            return;
        }
        if (sinks_.empty()) {
            return;
        }
        sinks_copy = sinks_;
    }

    LogRecord rec{};
    rec.timestamp = std::chrono::system_clock::now();
    rec.level = level;
    rec.component = std::string(component);
    rec.message = std::string(message);
    rec.fields = std::move(fields);

    for (const auto& sink : sinks_copy) {
        if (sink) {
            sink->write(rec);
        }
    }
}

void Logger::trace(std::string_view component,
                   std::string_view message,
                   std::vector<LogField> fields) {
    log(LogLevel::Trace, component, message, std::move(fields));
}

void Logger::debug(std::string_view component,
                   std::string_view message,
                   std::vector<LogField> fields) {
    log(LogLevel::Debug, component, message, std::move(fields));
}

void Logger::info(std::string_view component,
                  std::string_view message,
                  std::vector<LogField> fields) {
    log(LogLevel::Info, component, message, std::move(fields));
}

void Logger::warn(std::string_view component,
                  std::string_view message,
                  std::vector<LogField> fields) {
    log(LogLevel::Warn, component, message, std::move(fields));
}

void Logger::error(std::string_view component,
                   std::string_view message,
                   std::vector<LogField> fields) {
    log(LogLevel::Error, component, message, std::move(fields));
}

void Logger::critical(std::string_view component,
                      std::string_view message,
                      std::vector<LogField> fields) {
    log(LogLevel::Critical, component, message, std::move(fields));
}

Logger& default_logger() {
    static Logger instance;
    return instance;
}

}  // namespace jumpup::diag
