#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/route/types.hpp"

#include <string>
#include <variant>

namespace jumpup::route {

struct UpCommand {
    WanRouteConfig config{};
    bool json = false;

    bool operator==(const UpCommand&) const = default;
};

struct DisableCommand {
    std::string ifname{};
    bool json = false;

    bool operator==(const DisableCommand&) const = default;
};

struct SyncAntileakCommand {
    SyncAntileakRequest request{};
    bool json = false;

    bool operator==(const SyncAntileakCommand&) const = default;
};

struct TeardownCommand {
    bool json = false;

    bool operator==(const TeardownCommand&) const = default;
};

struct StatusCommand {
    bool json = false;

    bool operator==(const StatusCommand&) const = default;
};

struct HelpCommand {
    bool json = false;

    bool operator==(const HelpCommand&) const = default;
};

using CliCommand = std::variant<UpCommand,
                                DisableCommand,
                                SyncAntileakCommand,
                                TeardownCommand,
                                StatusCommand,
                                HelpCommand>;

[[nodiscard]] common::Result<CliCommand> parse_route_cli_args(
    int argc, const char* const* argv);

[[nodiscard]] std::string route_cli_usage();

}  // namespace jumpup::route
