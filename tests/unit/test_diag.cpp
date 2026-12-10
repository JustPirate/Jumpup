#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/diagnostics.hpp"
#include "jumpup/diag/error_formatter.hpp"
#include "jumpup/diag/logger.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using namespace jumpup::common;
using namespace jumpup::diag;
using namespace jumpup::platform;

struct DiagTempDirGuard {
    std::filesystem::path dir;
    explicit DiagTempDirGuard(std::string_view prefix) {
        const auto base = std::filesystem::temp_directory_path();
        const auto stamp =
            std::chrono::steady_clock::now().time_since_epoch().count();
        dir = base / (std::string(prefix) + "_" + std::to_string(stamp));
        std::filesystem::create_directories(dir);
    }
    ~DiagTempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
    DiagTempDirGuard(const DiagTempDirGuard&) = delete;
    DiagTempDirGuard& operator=(const DiagTempDirGuard&) = delete;
};

class MemorySink final : public ILogSink {
public:
    void write(const LogRecord& record) override {
        std::lock_guard<std::mutex> lock(mutex_);
        records.push_back(record);
    }
    std::vector<LogRecord> snapshot() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return records;
    }

private:
    mutable std::mutex mutex_{};
    std::vector<LogRecord> records{};
};

class MockCommandRunner final : public ICommandRunner {
public:
    std::vector<std::vector<std::string>> calls{};
    std::vector<Result<CommandOutput>> responses{};
    std::size_t cursor = 0;

    void push_ok(int exit_code, std::string out, std::string err = {}) {
        responses.push_back(Result<CommandOutput>::ok(
            CommandOutput{exit_code, std::move(out), std::move(err)}));
    }
    void push_err(int err_no, std::string msg) {
        responses.push_back(Result<CommandOutput>::err(err_no, std::move(msg)));
    }

    Result<CommandOutput> run(const std::vector<std::string>& args,
                              std::chrono::milliseconds timeout) override {
        (void)timeout;
        calls.push_back(args);
        if (cursor < responses.size()) {
            return responses[cursor++];
        }
        return Result<CommandOutput>::ok(CommandOutput{0, "", ""});
    }
};

class FakeRouteController final : public IRouteController {
public:
    Result<std::vector<WanRouteStatus>> next_status =
        Result<std::vector<WanRouteStatus>>::ok({});

    Result<WanRouteStatus> apply_wan_route(
        const WanRouteSpec&,
        std::vector<std::string>*) override {
        return Result<WanRouteStatus>::err(ENOTSUP, "not used");
    }
    Result<void> remove_wan_route(std::string_view, uint32_t) override {
        return Result<void>::err(ENOTSUP, "not used");
    }
    Result<void> teardown() override { return Result<void>::ok(); }
    Result<std::vector<WanRouteStatus>> status() override {
        return next_status;
    }
};

class FakeAntiLeakController final : public IAntiLeakController {
public:
    Result<AntileakStatus> next_status =
        Result<AntileakStatus>::ok(AntileakStatus{});

    Result<AntileakStatus> sync_antileak(const AntileakPolicy&) override {
        return Result<AntileakStatus>::err(ENOTSUP, "not used");
    }
    Result<void> disable_interface(std::string_view) override {
        return Result<void>::err(ENOTSUP, "not used");
    }
    Result<void> teardown() override { return Result<void>::ok(); }
    Result<AntileakStatus> status() override { return next_status; }
};

TEST(DiagLoggerTest, ParsesLevelsFormatsRecordsAndFiltersBySeverity) {
    EXPECT_EQ(to_string(LogLevel::Trace), "TRACE");
    EXPECT_EQ(to_string(LogLevel::Debug), "DEBUG");
    EXPECT_EQ(to_string(LogLevel::Info), "INFO");
    EXPECT_EQ(to_string(LogLevel::Warn), "WARN");
    EXPECT_EQ(to_string(LogLevel::Error), "ERROR");
    EXPECT_EQ(to_string(LogLevel::Critical), "CRITICAL");

    EXPECT_EQ(parse_log_level("TRACE").value(), LogLevel::Trace);
    EXPECT_EQ(parse_log_level("debug").value(), LogLevel::Debug);
    EXPECT_EQ(parse_log_level("Info").value(), LogLevel::Info);
    EXPECT_EQ(parse_log_level("warning").value(), LogLevel::Warn);
    EXPECT_EQ(parse_log_level("warn").value(), LogLevel::Warn);
    EXPECT_EQ(parse_log_level("error").value(), LogLevel::Error);
    EXPECT_EQ(parse_log_level("critical").value(), LogLevel::Critical);
    EXPECT_EQ(parse_log_level("bogus").error().err_no, EINVAL);

    LogRecord rec{};
    rec.level = LogLevel::Warn;
    rec.component = "route_mgr";
    rec.message = "line1\nline2";
    rec.fields = {{"iface", "wan0"}, {"fwmark", "0x1002"}};
    const std::string formatted = format_log_record(rec);
    EXPECT_NE(formatted.find("[WARN]"), std::string::npos);
    EXPECT_NE(formatted.find("[route_mgr]"), std::string::npos);
    EXPECT_NE(formatted.find("line1\\nline2"), std::string::npos);
    EXPECT_NE(formatted.find("iface=wan0 fwmark=0x1002"), std::string::npos);
    EXPECT_EQ(formatted.find('\n'), std::string::npos);

    Logger logger;
    auto mem = std::make_shared<MemorySink>();
    std::ostringstream oss;
    auto console = std::make_shared<ConsoleLogSink>(oss);
    logger.add_sink(mem);
    logger.add_sink(console);
    EXPECT_EQ(logger.sink_count(), 2u);

    logger.set_level(LogLevel::Warn);
    EXPECT_FALSE(logger.should_log(LogLevel::Info));
    EXPECT_TRUE(logger.should_log(LogLevel::Warn));

    logger.debug("cfg", "ignored debug");
    logger.info("cfg", "ignored info");
    logger.warn("cfg", "kept warn", {{"k", "v"}});
    logger.error("cfg", "kept error");

    const auto recs = mem->snapshot();
    ASSERT_EQ(recs.size(), 2u);
    EXPECT_EQ(recs[0].level, LogLevel::Warn);
    EXPECT_EQ(recs[0].message, "kept warn");
    EXPECT_EQ(recs[1].level, LogLevel::Error);
    EXPECT_NE(oss.str().find("kept warn k=v"), std::string::npos);

    // Concurrent logging across threads
    logger.set_level(LogLevel::Trace);
    std::vector<std::thread> workers;
    for (int t = 0; t < 4; ++t) {
        workers.emplace_back([&, t]() {
            for (int i = 0; i < 25; ++i) {
                logger.info("worker", "tick",
                            {{"t", std::to_string(t)}, {"i", std::to_string(i)}});
            }
        });
    }
    for (auto& w : workers) {
        w.join();
    }
    EXPECT_EQ(mem->snapshot().size(), 102u);

    logger.clear_sinks();
    EXPECT_EQ(logger.sink_count(), 0u);
    EXPECT_EQ(default_logger().level(), LogLevel::Info);
}

TEST(DiagRotatingFileSinkTest, ValidatesArgsAndRotatesLogFiles) {
    EXPECT_EQ(RotatingFileLogSink::create("").error().err_no, EINVAL);

    DiagTempDirGuard tmp("jumpup_diag_log");
    const auto log_path = tmp.dir / "logs" / "jumpup.log";
    EXPECT_EQ(RotatingFileLogSink::create(log_path, 0, 3).error().err_no,
              EINVAL);
    EXPECT_EQ(RotatingFileLogSink::create(log_path, 128, 0).error().err_no,
              EINVAL);

    auto sink_res = RotatingFileLogSink::create(log_path, 140, 3);
    ASSERT_TRUE(sink_res.has_value()) << sink_res.error().message;
    auto sink = sink_res.value();

    for (int i = 0; i < 10; ++i) {
        LogRecord r{};
        r.level = LogLevel::Info;
        r.component = "rot";
        r.message = "message_payload_0123456789_idx_" + std::to_string(i);
        sink->write(r);
    }

    EXPECT_TRUE(std::filesystem::exists(log_path));
    EXPECT_TRUE(std::filesystem::exists(log_path.string() + ".1"));
    EXPECT_TRUE(std::filesystem::exists(log_path.string() + ".2"));
    EXPECT_FALSE(std::filesystem::exists(log_path.string() + ".3"));

    // max_files = 1 truncates in place without creating .1
    const auto single_path = tmp.dir / "single.log";
    auto single_res = RotatingFileLogSink::create(single_path, 100, 1);
    ASSERT_TRUE(single_res.has_value());
    for (int i = 0; i < 6; ++i) {
        LogRecord r{};
        r.level = LogLevel::Warn;
        r.component = "single";
        r.message = "012345678901234567890123456789_" + std::to_string(i);
        single_res.value()->write(r);
    }
    EXPECT_TRUE(std::filesystem::exists(single_path));
    EXPECT_FALSE(std::filesystem::exists(single_path.string() + ".1"));
    EXPECT_LE(std::filesystem::file_size(single_path), 100u);
}

TEST(DiagJournalSinkTest, CreatesOrReportsEnotsupAndIsNonFatalOnWrite) {
    const auto sink_res = create_journal_sink();
    if (sink_res.has_value()) {
        LogRecord rec{};
        rec.level = LogLevel::Info;
        rec.component = "unit_test";
        rec.message = "non-fatal journal check";
        rec.fields = {{"ifname", "lo"}};
        sink_res.value()->write(rec);
    } else {
        EXPECT_EQ(sink_res.error().err_no, ENOTSUP);
    }
}

TEST(DiagAlertRingBufferTest, WrapsAroundFiltersAndIsThreadSafe) {
    EXPECT_EQ(to_string(AlertSeverity::Info), "INFO");
    EXPECT_EQ(to_string(AlertSeverity::Warning), "WARNING");
    EXPECT_EQ(to_string(AlertSeverity::Error), "ERROR");
    EXPECT_EQ(to_string(AlertSeverity::Critical), "CRITICAL");

    AlertRingBuffer buf(3);
    EXPECT_EQ(buf.capacity(), 3u);
    EXPECT_EQ(buf.size(), 0u);

    const auto id1 = buf.push_alert(AlertSeverity::Info, "health", "WAN_UP",
                                    "wan0 healthy", "wan0");
    const auto id2 = buf.push_alert(AlertSeverity::Warning, "health", "DEGRADED",
                                    "wan1 high rtt", "wan1");
    const auto id3 = buf.push_alert(AlertSeverity::Error, "verifier", "HASH_FAIL",
                                    "corrupt block", "wan0");
    const auto id4 = buf.push_alert(AlertSeverity::Critical, "route", "LEAK",
                                    "blocked unmarked", "wan2");

    EXPECT_EQ(id1, 1u);
    EXPECT_EQ(id2, 2u);
    EXPECT_EQ(id3, 3u);
    EXPECT_EQ(id4, 4u);
    EXPECT_EQ(buf.size(), 3u);
    EXPECT_EQ(buf.total_pushed(), 4u);

    const auto recent = buf.recent_alerts();
    ASSERT_EQ(recent.size(), 3u);
    EXPECT_EQ(recent[0].id, 4u);
    EXPECT_EQ(recent[1].id, 3u);
    EXPECT_EQ(recent[2].id, 2u);

    const auto top2 = buf.recent_alerts(2);
    ASSERT_EQ(top2.size(), 2u);
    EXPECT_EQ(top2[0].id, 4u);
    EXPECT_EQ(top2[1].id, 3u);

    const auto since2 = buf.alerts_since(2);
    ASSERT_EQ(since2.size(), 2u);
    EXPECT_EQ(since2[0].id, 3u);
    EXPECT_EQ(since2[1].id, 4u);

    buf.clear();
    EXPECT_EQ(buf.size(), 0u);
    EXPECT_TRUE(buf.recent_alerts().empty());

    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t]() {
            for (int i = 0; i < 40; ++i) {
                (void)buf.push_alert(AlertSeverity::Info, "t", "C",
                                     "msg " + std::to_string(t));
                (void)buf.recent_alerts(2);
            }
        });
    }
    for (auto& th : threads) {
        th.join();
    }
    EXPECT_EQ(buf.size(), 3u);
    EXPECT_EQ(buf.total_pushed(), 164u);
}

TEST(DiagParsersTest, ParsesSsIpRuleAndIpRouteOutputs) {
    const std::string_view ss_text =
        "State Recv-Q Send-Q Local Address:Port Peer Address:Port Process\n"
        "ESTAB 0 0 10.201.0.2:45678 198.51.100.10:19050 users:((\"jumpup\",pid=1234,fd=9))\n"
        "\t uid:1000 ino:98765 sk:12 <-> fwmark:0x1002\n"
        "tcp SYN-SENT 0 1 10.202.0.2:34567 198.51.100.11:6881 uid:1000 ino:54321 fwmark:0x1003\n";

    const auto sockets = parse_ss_output(ss_text, "tcp");
    ASSERT_EQ(sockets.size(), 2u);
    EXPECT_EQ(sockets[0].proto, "tcp");
    EXPECT_EQ(sockets[0].state, "ESTAB");
    EXPECT_EQ(sockets[0].local_addr, "10.201.0.2:45678");
    EXPECT_EQ(sockets[0].remote_addr, "198.51.100.10:19050");
    EXPECT_EQ(sockets[0].process, "jumpup");
    EXPECT_EQ(sockets[0].uid, 1000u);
    EXPECT_EQ(sockets[0].inode, 98765u);
    EXPECT_EQ(sockets[0].fwmark, 0x1002u);

    EXPECT_EQ(sockets[1].proto, "tcp");
    EXPECT_EQ(sockets[1].state, "SYN-SENT");
    EXPECT_EQ(sockets[1].fwmark, 0x1003u);

    const std::string_view rule_text =
        "0:\tfrom all lookup local\n"
        "10001:\tfrom all fwmark 0x1002 lookup 1002 proto 208\n"
        "15001:\tfrom 10.201.0.2 lookup 1002 proto 208\n"
        "32766:\tfrom all lookup main\n";

    const auto rules = parse_ip_rule_output(rule_text);
    ASSERT_EQ(rules.size(), 4u);
    EXPECT_EQ(rules[1].priority, 10001u);
    EXPECT_EQ(rules[1].fwmark, 0x1002u);
    EXPECT_EQ(rules[1].table, "1002");
    EXPECT_EQ(rules[1].proto, 208u);
    EXPECT_EQ(rules[2].priority, 15001u);
    EXPECT_FALSE(rules[2].fwmark.has_value());
    EXPECT_EQ(rules[2].selector, "from 10.201.0.2");
    EXPECT_EQ(rules[3].table, "main");

    const std::string_view route_text =
        "default via 10.201.0.1 dev wan0 table 1002 proto 208\n"
        "10.201.0.0/24 dev wan0 proto kernel scope link src 10.201.0.2 table 1002\n"
        "default via 192.168.1.1 dev wlan0 proto dhcp src 192.168.1.50 metric 600\n";

    const auto routes = parse_ip_route_output(route_text);
    ASSERT_EQ(routes.size(), 3u);
    EXPECT_EQ(routes[0].destination, "default");
    EXPECT_EQ(routes[0].gateway, std::optional<std::string>("10.201.0.1"));
    EXPECT_EQ(routes[0].dev, "wan0");
    EXPECT_EQ(routes[0].table, "1002");
    EXPECT_EQ(routes[0].proto, 208u);
    EXPECT_EQ(routes[1].destination, "10.201.0.0/24");
    EXPECT_FALSE(routes[1].gateway.has_value());
    EXPECT_EQ(routes[2].table, "main");
    EXPECT_EQ(routes[2].metric, 600u);
}

TEST(DiagParsersTest, ParsesHeaderlessUdpSsSpaceProcessNamesAndNumericRoutes) {
    // Real `ss -H -unemp` format omits both Netid and State.
    const std::string_view ss_unemp =
        "Recv-Q Send-Q Local Address:Port Peer Address:PortProcess\n"
        "0      0                   10.181.86.143%enp0s20f0u2:68                 10.181.86.161:67  ino:21194358 sk:3766 cgroup:/system.slice/NetworkManager.service <->\n"
        "\t skmem:(r0,rb212992,t0,tb212992,f4096,w0,o520,bl0,d0)\n"
        "0      0      [2409:40f3:1b:525f:a713:3b34:2d1:eda3]:56208 [2404:6800:4007:83f::200a]:443 users:((\"Web Content\",pid=100,fd=5)) uid:1000 ino:19689418 sk:1de1 fwmark:0x1004\n";

    const auto udp_connected = parse_ss_output(ss_unemp, "udp");
    ASSERT_EQ(udp_connected.size(), 2u);
    EXPECT_EQ(udp_connected[0].proto, "udp");
    EXPECT_EQ(udp_connected[0].state, "ESTAB");
    EXPECT_EQ(udp_connected[0].local_addr, "10.181.86.143%enp0s20f0u2:68");
    EXPECT_EQ(udp_connected[0].remote_addr, "10.181.86.161:67");
    EXPECT_EQ(udp_connected[0].inode, 21194358u);

    EXPECT_EQ(udp_connected[1].proto, "udp");
    EXPECT_EQ(udp_connected[1].state, "ESTAB");
    EXPECT_EQ(udp_connected[1].local_addr,
              "[2409:40f3:1b:525f:a713:3b34:2d1:eda3]:56208");
    EXPECT_EQ(udp_connected[1].remote_addr, "[2404:6800:4007:83f::200a]:443");
    EXPECT_EQ(udp_connected[1].process, "Web Content");
    EXPECT_EQ(udp_connected[1].uid, 1000u);
    EXPECT_EQ(udp_connected[1].inode, 19689418u);
    EXPECT_EQ(udp_connected[1].fwmark, 0x1004u);

    // Real `ss -H -aunemp` format includes State (UNCONN & ESTAB) + continuation metadata.
    const std::string_view ss_aunemp =
        "UNCONN 0      0                                 0.0.0.0:6881                     0.0.0.0:*\n"
        "\t users:((\"JumpUp Worker\",pid=222,fd=12)) uid:1000 ino:4444 fwmark:0x1002\n"
        "ESTAB  0      0                           176.20.2.97%wlan0:68                    176.20.0.1:67  ino:19848079 sk:3767\n";

    const auto udp_all = parse_ss_output(ss_aunemp, "udp");
    ASSERT_EQ(udp_all.size(), 2u);
    EXPECT_EQ(udp_all[0].proto, "udp");
    EXPECT_EQ(udp_all[0].state, "UNCONN");
    EXPECT_EQ(udp_all[0].local_addr, "0.0.0.0:6881");
    EXPECT_EQ(udp_all[0].remote_addr, "0.0.0.0:*");
    EXPECT_EQ(udp_all[0].process, "JumpUp Worker");
    EXPECT_EQ(udp_all[0].uid, 1000u);
    EXPECT_EQ(udp_all[0].inode, 4444u);
    EXPECT_EQ(udp_all[0].fwmark, 0x1002u);
    EXPECT_EQ(udp_all[1].state, "ESTAB");
    EXPECT_EQ(udp_all[1].inode, 19848079u);

    // Numeric rtm_type prefixes emitted by `ip -N route show table all` & named types
    const std::string_view route_numeric_and_named =
        "2 10.107.131.41 dev wlan0 table 255 proto 2 scope 254 src 10.107.131.41\n"
        "3 10.107.131.255 dev wlan0 table 255 proto 2 scope 253 src 10.107.131.41\n"
        "2 ::1 dev lo table 255 proto 2 metric 0 pref medium\n"
        "5 ff00::/8 dev docker0 table 255 proto 2 metric 256 linkdown pref medium\n"
        "multicast 224.0.0.0/4 dev wan0 table 254 proto 2\n"
        "anycast 192.0.2.1 dev wan0 table 255\n"
        "throw 198.51.100.0/24 table 1002\n"
        "nat 203.0.113.0/24 dev wan0\n"
        "xresolve 10.99.0.0/16 dev wan0\n";

    const auto routes = parse_ip_route_output(route_numeric_and_named);
    ASSERT_EQ(routes.size(), 9u);
    EXPECT_EQ(routes[0].destination, "10.107.131.41");
    EXPECT_EQ(routes[0].dev, "wlan0");
    EXPECT_EQ(routes[0].table, "255");
    EXPECT_EQ(routes[0].proto, 2u);

    EXPECT_EQ(routes[1].destination, "10.107.131.255");
    EXPECT_EQ(routes[2].destination, "::1");
    EXPECT_EQ(routes[2].dev, "lo");
    EXPECT_EQ(routes[2].metric, 0u);

    EXPECT_EQ(routes[3].destination, "ff00::/8");
    EXPECT_EQ(routes[3].dev, "docker0");
    EXPECT_EQ(routes[3].metric, 256u);

    EXPECT_EQ(routes[4].destination, "224.0.0.0/4");
    EXPECT_EQ(routes[5].destination, "192.0.2.1");
    EXPECT_EQ(routes[6].destination, "198.51.100.0/24");
    EXPECT_EQ(routes[6].table, "1002");
    EXPECT_EQ(routes[7].destination, "203.0.113.0/24");
    EXPECT_EQ(routes[8].destination, "10.99.0.0/16");
}

TEST(DiagCommandRunnerTest, ExecutesPosixCommandsHandlesErrorsAndTimeouts) {
    auto runner = default_command_runner();
    ASSERT_NE(runner, nullptr);

#if !defined(_WIN32)
    EXPECT_EQ(runner->run({}, std::chrono::milliseconds(500)).error().err_no,
              EINVAL);
    EXPECT_EQ(
        runner->run({"true"}, std::chrono::milliseconds(0)).error().err_no,
        EINVAL);

    const auto ok_res = runner->run({"echo", "jumpup_diag_ok"});
    ASSERT_TRUE(ok_res.has_value()) << ok_res.error().message;
    EXPECT_EQ(ok_res.value().exit_code, 0);
    EXPECT_EQ(ok_res.value().stdout_text, "jumpup_diag_ok\n");

    const auto false_res = runner->run({"false"});
    ASSERT_TRUE(false_res.has_value());
    EXPECT_NE(false_res.value().exit_code, 0);

    const auto missing_res = runner->run({"jumpup_no_such_binary_12345"});
    ASSERT_TRUE(missing_res.has_value());
    EXPECT_EQ(missing_res.value().exit_code, 127);

    const auto timeout_res =
        runner->run({"sleep", "2"}, std::chrono::milliseconds(60));
    ASSERT_FALSE(timeout_res.has_value());
    EXPECT_EQ(timeout_res.error().err_no, ETIMEDOUT);
#else
    const auto res = runner->run({"echo", "jumpup_diag_ok"});
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().err_no, ENOTSUP);
#endif
}

TEST(DiagCollectorTest, CollectsSnapshotsWithMocksAndHandlesNonFatalErrors) {
    AlertRingBuffer alerts(16);
    alerts.push_alert(AlertSeverity::Warning, "verifier", "HASH_FAIL",
                      "corrupt piece 3", "wan0");

    FakeRouteController fake_rc;
    WanRouteStatus st0{};
    st0.native_id = "wan0";
    st0.ifindex = 2;
    st0.active = true;
    st0.fwmark = 0x1002u;
    st0.table_id = 1002u;
    fake_rc.next_status = Result<std::vector<WanRouteStatus>>::ok({st0});

    FakeAntiLeakController fake_ac;
    AntileakStatus fw_st{};
    fw_st.active = true;
    fw_st.enforced = true;
    fw_st.backend_name = "nftables";
    fw_st.detail = "table inet jumpup_antileak active";
    fake_ac.next_status = Result<AntileakStatus>::ok(fw_st);

    auto mock_runner = std::make_shared<MockCommandRunner>();
    mock_runner->push_ok(
        0,
        "ESTAB 0 0 10.201.0.2:40000 198.51.100.10:19050 users:((\"Web Content\",pid=100,fd=5)) uid:1000 ino:11 fwmark:0x1002\n");
    mock_runner->push_ok(
        0,
        "UNCONN 0 0 0.0.0.0:6881 0.0.0.0:* uid:1000 ino:12 fwmark:0x1002\n");
    mock_runner->push_ok(
        0, "10001:\tfrom all fwmark 0x1002 lookup 1002 proto 208\n");
    mock_runner->push_ok(0, "");  // v6 rules
    mock_runner->push_ok(
        0,
        "default via 10.201.0.1 dev wan0 table 1002 proto 208\n"
        "2 10.201.0.2 dev wan0 table 255 proto 2 scope 254 src 10.201.0.2\n");
    mock_runner->push_ok(
        0, "2 ::1 dev lo table 255 proto 2 metric 0 pref medium\n");  // v6 routes

    DiagnosticCollector collector(&alerts, &fake_rc, &fake_ac, mock_runner);
    const auto snap_res = collector.collect_snapshot();
    ASSERT_TRUE(snap_res.has_value()) << snap_res.error().message;
    const auto& snap = snap_res.value();

#if defined(__linux__)
    EXPECT_TRUE(snap.warnings.empty());
    ASSERT_EQ(mock_runner->calls.size(), 6u);
    EXPECT_EQ(mock_runner->calls[0],
              (std::vector<std::string>{"ss", "-H", "-atnemp"}));
    EXPECT_EQ(mock_runner->calls[1],
              (std::vector<std::string>{"ss", "-H", "-aunemp"}));
    EXPECT_EQ(mock_runner->calls[2],
              (std::vector<std::string>{"ip", "-N", "rule", "show"}));
    EXPECT_EQ(mock_runner->calls[3],
              (std::vector<std::string>{"ip", "-6", "-N", "rule", "show"}));
    EXPECT_EQ(mock_runner->calls[4],
              (std::vector<std::string>{"ip", "-4", "-N", "route", "show",
                                        "table", "all"}));
    EXPECT_EQ(mock_runner->calls[5],
              (std::vector<std::string>{"ip", "-6", "-N", "route", "show",
                                        "table", "all"}));
    ASSERT_EQ(snap.sockets.size(), 2u);
    EXPECT_EQ(snap.sockets[0].proto, "tcp");
    EXPECT_EQ(snap.sockets[0].process, "Web Content");
    EXPECT_EQ(snap.sockets[0].fwmark, 0x1002u);
    EXPECT_EQ(snap.sockets[1].proto, "udp");
    EXPECT_EQ(snap.sockets[1].state, "UNCONN");
    EXPECT_EQ(snap.sockets[1].fwmark, 0x1002u);
    ASSERT_EQ(snap.rules.size(), 1u);
    EXPECT_EQ(snap.rules[0].proto, 208u);
    ASSERT_EQ(snap.routes.size(), 3u);
    EXPECT_EQ(snap.routes[0].dev, "wan0");
    EXPECT_EQ(snap.routes[1].destination, "10.201.0.2");
    EXPECT_EQ(snap.routes[1].table, "255");
    EXPECT_EQ(snap.routes[2].destination, "::1");
    EXPECT_EQ(snap.routes[2].dev, "lo");
    EXPECT_EQ(snap.routes[2].table, "255");
    EXPECT_EQ(snap.routes[2].metric, 0u);
#else
    ASSERT_EQ(snap.warnings.size(), 1u);
    EXPECT_NE(snap.warnings[0].find("Linux ip/ss"), std::string::npos);
    EXPECT_NE(snap.warnings[0].find("not applicable on this OS"),
              std::string::npos);
#endif
    ASSERT_EQ(snap.route_statuses.size(), 1u);
    EXPECT_TRUE(snap.firewall.available);
    EXPECT_TRUE(snap.firewall.active);
    EXPECT_EQ(snap.firewall.backend_name, "nftables");
    ASSERT_EQ(snap.recent_alerts.size(), 1u);
    EXPECT_EQ(snap.recent_alerts[0].code, "HASH_FAIL");
    EXPECT_NE(snap.summary_text().find("firewall=active(nftables)"),
              std::string::npos);

    // Non-fatal fallback when runner & controllers fail (e.g. unprivileged nft)
    auto err_runner = std::make_shared<MockCommandRunner>();
    err_runner->push_err(ENOENT, "ss missing");
    err_runner->push_err(ENOENT, "ss missing");
    err_runner->push_ok(0, "");
    err_runner->push_ok(0, "");
    err_runner->push_ok(0, "");
    err_runner->push_ok(0, "");
    err_runner->push_ok(1, "", "Operation not permitted");

    FakeRouteController bad_rc;
    bad_rc.next_status = Result<std::vector<WanRouteStatus>>::err(EPERM, "denied");
    DiagnosticCollector fallback_col(&alerts, &bad_rc, nullptr, err_runner);
    const auto fb_res = fallback_col.collect_snapshot();
    ASSERT_TRUE(fb_res.has_value());
    EXPECT_FALSE(fb_res.value().firewall.available);
    EXPECT_FALSE(fb_res.value().warnings.empty());

    // Real unprivileged host snapshot smoke check
    DiagnosticCollector live_col;
    const auto live_res = live_col.collect_snapshot();
    ASSERT_TRUE(live_res.has_value());
    using RouteKey = std::tuple<std::string,
                                std::optional<std::string>,
                                std::string,
                                std::string,
                                std::optional<uint32_t>,
                                std::string>;
    std::set<RouteKey> seen_routes;
    for (const auto& rt : live_res.value().routes) {
        const bool all_digits = !rt.destination.empty() &&
                                std::all_of(rt.destination.begin(),
                                            rt.destination.end(),
                                            [](unsigned char c) {
                                                return c >= '0' && c <= '9';
                                            });
        EXPECT_FALSE(all_digits)
            << "Unexpected numeric route type parsed as destination: "
            << rt.raw_line;

        const bool inserted =
            seen_routes
                .emplace(rt.destination, rt.gateway, rt.dev, rt.table,
                         rt.metric, rt.raw_line)
                .second;
        EXPECT_TRUE(inserted)
            << "Duplicate route entry in live snapshot: " << rt.raw_line;
    }
}

TEST(DiagErrorFormatterTest, ScrubsUnmappedErrnoTokensAndPreservesNormalText) {
    struct ErrCase {
        int err_no;
        std::string_view raw;
        std::string_view leaked_token;
    };

    const std::vector<ErrCase> raw_cases = {
        {EIO, "EIO", "EIO"},
        {EBUSY, "EBUSY", "EBUSY"},
        {EXDEV, "EXDEV", "EXDEV"},
        {ENOMEM, "ENOMEM", "ENOMEM"},
        {EMFILE, "EMFILE", "EMFILE"},
        {EEXIST, "EEXIST", "EEXIST"},
        {ENODEV, "ENODEV", "ENODEV"},
        {ESRCH, "ESRCH", "ESRCH"},
        {EIO, "EIO: read failure", "EIO"},
        {EBUSY, "(EBUSY)", "EBUSY"},
        {ECONNRESET, "ECONNRESET during peer read", "ECONNRESET"},
        {E2BIG, "E2BIG argument list", "E2BIG"},
        {EINVAL, "EINVAL: bad argument", "EINVAL"},
    };

    for (const auto& c : raw_cases) {
        const FriendlyError fe = translate_error(c.err_no, c.raw);
        EXPECT_FALSE(fe.code.empty()) << "raw=" << c.raw;
        EXPECT_FALSE(fe.summary.empty()) << "raw=" << c.raw;
        EXPECT_FALSE(fe.hint.empty()) << "raw=" << c.raw;
        EXPECT_EQ(fe.summary.find(c.leaked_token), std::string::npos)
            << "translate_error leaked '" << c.leaked_token
            << "' in summary: " << fe.summary;

        for (const std::string_view ui_code :
             {std::string_view(""), std::string_view("internal_error"),
              std::string_view("custom_error")}) {
            const FriendlyError ufe = translate_ui_error(ui_code, c.raw);
            EXPECT_FALSE(ufe.code.empty()) << "raw=" << c.raw;
            EXPECT_FALSE(ufe.summary.empty()) << "raw=" << c.raw;
            EXPECT_FALSE(ufe.hint.empty()) << "raw=" << c.raw;
            EXPECT_EQ(ufe.summary.find(c.leaked_token), std::string::npos)
                << "translate_ui_error leaked '" << c.leaked_token
                << "' in summary: " << ufe.summary;
        }
    }

    // EIO, EBUSY, EISDIR map to dedicated friendly codes and summaries.
    {
        const FriendlyError fe_io = translate_error(EIO, "EIO: read failure");
        EXPECT_EQ(fe_io.code, "io_error");
        EXPECT_EQ(fe_io.summary.find("EIO"), std::string::npos);

        const FriendlyError fe_busy = translate_error(EBUSY, "(EBUSY)");
        EXPECT_EQ(fe_busy.code, "resource_busy");
        EXPECT_EQ(fe_busy.summary.find("EBUSY"), std::string::npos);

        const FriendlyError fe_dir = translate_error(EISDIR, "EISDIR: path");
        EXPECT_EQ(fe_dir.code, "is_directory");
        EXPECT_EQ(fe_dir.summary.find("EISDIR"), std::string::npos);
    }

    const std::vector<std::string_view> normal_messages = {
        "Invalid JSON payload",
        "Enable notifications",
        "Error connecting to tracker",
        "Engine is busy processing torrent",
    };

    for (const auto msg : normal_messages) {
        const FriendlyError fe_val = translate_error(EINVAL, msg);
        EXPECT_EQ(fe_val.summary, msg);

        const FriendlyError fe_unmapped = translate_error(EXDEV, msg);
        EXPECT_EQ(fe_unmapped.summary, msg);

        const FriendlyError ufe = translate_ui_error("bad_request", msg);
        EXPECT_EQ(ufe.summary, msg);
    }
}

}  // namespace
