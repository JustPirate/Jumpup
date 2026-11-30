#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/platform/interfaces.hpp"
#include "jumpup/platform/types.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::diag {

struct CommandOutput {
    int exit_code = -1;
    std::string stdout_text{};
    std::string stderr_text{};

    bool operator==(const CommandOutput&) const = default;
};

class ICommandRunner {
public:
    virtual ~ICommandRunner() = default;

    [[nodiscard]] virtual common::Result<CommandOutput> run(
        const std::vector<std::string>& args,
        std::chrono::milliseconds timeout = std::chrono::milliseconds(2000)) = 0;
};

[[nodiscard]] std::shared_ptr<ICommandRunner> default_command_runner();

struct SocketDiagEntry {
    std::string proto{};
    std::string state{};
    std::string local_addr{};
    std::string remote_addr{};
    uint32_t fwmark = 0;
    uint32_t uid = 0;
    uint64_t inode = 0;
    std::string process{};

    bool operator==(const SocketDiagEntry&) const = default;
};

struct RouteRuleDiagEntry {
    uint32_t priority = 0;
    std::string selector{};
    std::optional<uint32_t> fwmark{};
    std::string table{};
    std::optional<uint32_t> proto{};
    std::string raw_line{};

    bool operator==(const RouteRuleDiagEntry&) const = default;
};

struct RouteTableDiagEntry {
    std::string destination{};
    std::optional<std::string> gateway{};
    std::string dev{};
    std::string table{};
    std::optional<uint32_t> proto{};
    std::optional<uint32_t> metric{};
    std::string raw_line{};

    bool operator==(const RouteTableDiagEntry&) const = default;
};

struct FirewallDiagSummary {
    bool available = false;
    bool active = false;
    bool enforced = false;
    std::string backend_name{};
    std::string detail{};
    std::string raw_output{};

    bool operator==(const FirewallDiagSummary&) const = default;
};

struct DiagnosticOptions {
    bool include_sockets = true;
    bool include_rules = true;
    bool include_routes = true;
    bool include_firewall = true;
    bool include_alerts = true;
    std::size_t alert_limit = 50;
    std::chrono::milliseconds command_timeout = std::chrono::milliseconds(2000);
};

struct DiagnosticSnapshot {
    std::chrono::system_clock::time_point timestamp{};
    std::vector<SocketDiagEntry> sockets{};
    std::vector<RouteRuleDiagEntry> rules{};
    std::vector<RouteTableDiagEntry> routes{};
    std::vector<platform::WanRouteStatus> route_statuses{};
    FirewallDiagSummary firewall{};
    std::vector<AlertEntry> recent_alerts{};
    std::vector<std::string> warnings{};

    [[nodiscard]] std::string summary_text() const;
};

[[nodiscard]] std::vector<SocketDiagEntry> parse_ss_output(
    std::string_view text,
    std::string_view default_proto = {});

[[nodiscard]] std::vector<RouteRuleDiagEntry> parse_ip_rule_output(
    std::string_view text);

[[nodiscard]] std::vector<RouteTableDiagEntry> parse_ip_route_output(
    std::string_view text);

class DiagnosticCollector {
public:
    DiagnosticCollector(
        AlertRingBuffer* alerts = nullptr,
        platform::IRouteController* route_ctrl = nullptr,
        platform::IAntiLeakController* antileak_ctrl = nullptr,
        std::shared_ptr<ICommandRunner> runner = nullptr);

    [[nodiscard]] common::Result<DiagnosticSnapshot> collect_snapshot(
        const DiagnosticOptions& opts = {}) const;

private:
    AlertRingBuffer* alerts_;
    platform::IRouteController* route_ctrl_;
    platform::IAntiLeakController* antileak_ctrl_;
    std::shared_ptr<ICommandRunner> runner_;
};

}  // namespace jumpup::diag
