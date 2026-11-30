#include "jumpup/route/cli.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <sstream>
#include <string_view>
#include <vector>

namespace jumpup::route {

namespace {

common::Result<std::string_view> next_arg(int argc,
                                          const char* const* argv,
                                          int& idx,
                                          std::string_view flag) {
    if (idx + 1 >= argc || argv[idx + 1] == nullptr) {
        return common::Result<std::string_view>::err(
            EINVAL, "missing argument value for " + std::string(flag));
    }
    ++idx;
    return common::Result<std::string_view>::ok(std::string_view(argv[idx]));
}

void append_csv_ifaces(std::string_view csv, std::vector<std::string>& out) {
    std::size_t start = 0;
    while (start <= csv.size()) {
        const std::size_t comma = csv.find(',', start);
        const std::string_view part =
            (comma == std::string_view::npos) ? csv.substr(start)
                                              : csv.substr(start, comma - start);
        out.emplace_back(part);
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1;
    }
}

common::Result<CliCommand> parse_up(int argc, const char* const* argv) {
    UpCommand cmd{};
    bool has_iface = false;

    for (int i = 2; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--json") {
            cmd.json = true;
        } else if (arg == "--iface") {
            const auto v = next_arg(argc, argv, i, arg);
            if (!v) {
                return common::Result<CliCommand>::err(v.error());
            }
            if (const auto ok = common::validate_ifname(v.value()); !ok) {
                return common::Result<CliCommand>::err(ok.error());
            }
            cmd.config.ifname = std::string(v.value());
            has_iface = true;
        } else if (arg == "--cidr") {
            const auto v = next_arg(argc, argv, i, arg);
            if (!v) {
                return common::Result<CliCommand>::err(v.error());
            }
            const auto cidr = parse_cidr(v.value(), AF_INET);
            if (!cidr) {
                return common::Result<CliCommand>::err(cidr.error());
            }
            cmd.config.ipv4_cidr = cidr.value();
        } else if (arg == "--gateway") {
            const auto v = next_arg(argc, argv, i, arg);
            if (!v) {
                return common::Result<CliCommand>::err(v.error());
            }
            const auto gw = parse_ip(v.value(), AF_INET);
            if (!gw) {
                return common::Result<CliCommand>::err(gw.error());
            }
            cmd.config.ipv4_gateway = gw.value();
        } else if (arg == "--ipv6-cidr") {
            const auto v = next_arg(argc, argv, i, arg);
            if (!v) {
                return common::Result<CliCommand>::err(v.error());
            }
            const auto cidr6 = parse_cidr(v.value(), AF_INET6);
            if (!cidr6) {
                return common::Result<CliCommand>::err(cidr6.error());
            }
            cmd.config.ipv6_cidr = cidr6.value();
        } else if (arg == "--ipv6-gateway") {
            const auto v = next_arg(argc, argv, i, arg);
            if (!v) {
                return common::Result<CliCommand>::err(v.error());
            }
            const auto gw6 = parse_ip(v.value(), AF_INET6);
            if (!gw6) {
                return common::Result<CliCommand>::err(gw6.error());
            }
            cmd.config.ipv6_gateway = gw6.value();
        } else if (arg == "--table") {
            const auto v = next_arg(argc, argv, i, arg);
            if (!v) {
                return common::Result<CliCommand>::err(v.error());
            }
            const auto tid = parse_table_id(v.value());
            if (!tid) {
                return common::Result<CliCommand>::err(tid.error());
            }
            cmd.config.table_id = tid.value();
        } else if (arg == "--mark") {
            const auto v = next_arg(argc, argv, i, arg);
            if (!v) {
                return common::Result<CliCommand>::err(v.error());
            }
            const auto mk = parse_fwmark(v.value());
            if (!mk) {
                return common::Result<CliCommand>::err(mk.error());
            }
            cmd.config.fwmark = mk.value();
        } else if (arg == "--priority") {
            const auto v = next_arg(argc, argv, i, arg);
            if (!v) {
                return common::Result<CliCommand>::err(v.error());
            }
            const auto pr = parse_rule_priority(v.value());
            if (!pr) {
                return common::Result<CliCommand>::err(pr.error());
            }
            cmd.config.priority = pr.value();
        } else if (arg == "--uid") {
            const auto v = next_arg(argc, argv, i, arg);
            if (!v) {
                return common::Result<CliCommand>::err(v.error());
            }
            const auto u = parse_uid(v.value());
            if (!u) {
                return common::Result<CliCommand>::err(u.error());
            }
            cmd.config.uid = u.value();
        } else if (arg == "--help" || arg == "-h") {
            return common::Result<CliCommand>::ok(HelpCommand{cmd.json});
        } else {
            return common::Result<CliCommand>::err(
                EINVAL, "unknown option for 'up': " + std::string(arg));
        }
    }

    if (!has_iface) {
        return common::Result<CliCommand>::err(EINVAL,
                                               "'up' requires --iface <name>");
    }
    if (!cmd.config.ipv4_cidr.has_value() &&
        !cmd.config.ipv6_cidr.has_value()) {
        return common::Result<CliCommand>::err(
            EINVAL, "'up' requires --cidr or --ipv6-cidr");
    }
    if (cmd.config.ipv4_gateway.has_value() &&
        !cmd.config.ipv4_cidr.has_value()) {
        return common::Result<CliCommand>::err(
            EINVAL, "--gateway requires --cidr");
    }
    if (cmd.config.ipv6_gateway.has_value() &&
        !cmd.config.ipv6_cidr.has_value()) {
        return common::Result<CliCommand>::err(
            EINVAL, "--ipv6-gateway requires --ipv6-cidr");
    }

    return common::Result<CliCommand>::ok(std::move(cmd));
}

common::Result<CliCommand> parse_disable(int argc, const char* const* argv) {
    DisableCommand cmd{};
    bool has_iface = false;

    for (int i = 2; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--json") {
            cmd.json = true;
        } else if (arg == "--iface") {
            const auto v = next_arg(argc, argv, i, arg);
            if (!v) {
                return common::Result<CliCommand>::err(v.error());
            }
            if (const auto ok = common::validate_ifname(v.value()); !ok) {
                return common::Result<CliCommand>::err(ok.error());
            }
            cmd.ifname = std::string(v.value());
            has_iface = true;
        } else if (arg == "--help" || arg == "-h") {
            return common::Result<CliCommand>::ok(HelpCommand{cmd.json});
        } else {
            return common::Result<CliCommand>::err(
                EINVAL, "unknown option for 'disable': " + std::string(arg));
        }
    }

    if (!has_iface) {
        return common::Result<CliCommand>::err(
            EINVAL, "'disable' requires --iface <name>");
    }
    return common::Result<CliCommand>::ok(std::move(cmd));
}

common::Result<CliCommand> parse_sync_antileak(int argc,
                                               const char* const* argv) {
    SyncAntileakCommand cmd{};

    for (int i = 2; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--json") {
            cmd.json = true;
        } else if (arg == "--uid") {
            const auto v = next_arg(argc, argv, i, arg);
            if (!v) {
                return common::Result<CliCommand>::err(v.error());
            }
            const auto u = parse_uid(v.value());
            if (!u) {
                return common::Result<CliCommand>::err(u.error());
            }
            cmd.request.uid = u.value();
        } else if (arg == "--allow") {
            const auto v = next_arg(argc, argv, i, arg);
            if (!v) {
                return common::Result<CliCommand>::err(v.error());
            }
            if (!v.value().empty()) {
                append_csv_ifaces(v.value(), cmd.request.allow_ifaces);
            }
        } else if (arg == "--deny") {
            const auto v = next_arg(argc, argv, i, arg);
            if (!v) {
                return common::Result<CliCommand>::err(v.error());
            }
            if (!v.value().empty()) {
                append_csv_ifaces(v.value(), cmd.request.deny_ifaces);
            }
        } else if (arg == "--strict-unmarked") {
            cmd.request.strict_unmarked = true;
        } else if (arg == "--help" || arg == "-h") {
            return common::Result<CliCommand>::ok(HelpCommand{cmd.json});
        } else {
            return common::Result<CliCommand>::err(
                EINVAL,
                "unknown option for 'sync-antileak': " + std::string(arg));
        }
    }

    for (const auto& iface : cmd.request.allow_ifaces) {
        if (const auto ok = common::validate_ifname(iface); !ok) {
            return common::Result<CliCommand>::err(ok.error());
        }
    }
    for (const auto& iface : cmd.request.deny_ifaces) {
        if (const auto ok = common::validate_ifname(iface); !ok) {
            return common::Result<CliCommand>::err(ok.error());
        }
    }

    return common::Result<CliCommand>::ok(std::move(cmd));
}

template <typename Cmd>
common::Result<CliCommand> parse_simple_cmd(int argc,
                                            const char* const* argv,
                                            std::string_view name) {
    Cmd cmd{};
    for (int i = 2; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--json") {
            cmd.json = true;
        } else if (arg == "--help" || arg == "-h") {
            return common::Result<CliCommand>::ok(HelpCommand{cmd.json});
        } else {
            return common::Result<CliCommand>::err(
                EINVAL, "unknown option for '" + std::string(name) +
                            "': " + std::string(arg));
        }
    }
    return common::Result<CliCommand>::ok(std::move(cmd));
}

}  // namespace

common::Result<CliCommand> parse_route_cli_args(int argc,
                                                const char* const* argv) {
    if (argc < 2 || argv == nullptr || argv[1] == nullptr) {
        return common::Result<CliCommand>::err(
            EINVAL, "missing subcommand (expected up|disable|sync-antileak|teardown|status)");
    }

    const std::string_view subcmd(argv[1]);
    if (subcmd == "--help" || subcmd == "-h" || subcmd == "help") {
        return common::Result<CliCommand>::ok(HelpCommand{false});
    }
    if (subcmd == "up") {
        return parse_up(argc, argv);
    }
    if (subcmd == "disable") {
        return parse_disable(argc, argv);
    }
    if (subcmd == "sync-antileak") {
        return parse_sync_antileak(argc, argv);
    }
    if (subcmd == "teardown") {
        return parse_simple_cmd<TeardownCommand>(argc, argv, "teardown");
    }
    if (subcmd == "status") {
        return parse_simple_cmd<StatusCommand>(argc, argv, "status");
    }

    return common::Result<CliCommand>::err(
        EINVAL, "unknown subcommand: " + std::string(subcmd));
}

std::string route_cli_usage() {
    std::ostringstream oss;
    oss << "Usage: jumpup_route_cli <subcommand> [options]\n"
        << "Subcommands:\n"
        << "  up --iface <name> --cidr <ip/prefix> [--gateway <ip>] "
        << "[--ipv6-cidr <ip6/prefix>] [--ipv6-gateway <ip6>] [--table <id>] "
        << "[--mark <val>] [--priority <n>] [--uid <uid>] [--json]\n"
        << "  disable --iface <name> [--json]\n"
        << "  sync-antileak [--uid <uid>] [--allow <ifaces>] [--deny <ifaces>] "
        << "[--strict-unmarked] [--json]\n"
        << "  teardown [--json]\n"
        << "  status [--json]\n";
    return oss.str();
}

}  // namespace jumpup::route
