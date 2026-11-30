#include "jumpup/route/cli.hpp"
#include "jumpup/route/route_manager.hpp"

#include <iostream>
#include <string>
#include <variant>
#include <vector>

namespace {

template <class... Ts>
struct Overloaded : Ts... {
    using Ts::operator()...;
};
template <class... Ts>
Overloaded(Ts...) -> Overloaded<Ts...>;

int print_error(const jumpup::common::Error& err, bool json_mode) {
    if (json_mode) {
        std::cout << "{\"status\":\"error\",\"errno\":" << err.err_no
                  << ",\"message\":\"";
        for (const char ch : err.message) {
            if (ch == '"' || ch == '\\') {
                std::cout << '\\';
            }
            if (ch == '\n') {
                std::cout << "\\n";
            } else {
                std::cout << ch;
            }
        }
        std::cout << "\"}\n";
    } else {
        std::cerr << "jumpup_route_cli error (" << err.err_no
                  << "): " << err.message << "\n";
    }
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    const auto parsed = jumpup::route::parse_route_cli_args(argc, argv);
    if (!parsed) {
        bool want_json = false;
        for (int i = 1; i < argc; ++i) {
            if (argv[i] != nullptr &&
                std::string_view(argv[i]) == "--json") {
                want_json = true;
            }
        }
        return print_error(parsed.error(), want_json);
    }

    if (std::holds_alternative<jumpup::route::HelpCommand>(parsed.value())) {
        std::cout << jumpup::route::route_cli_usage();
        return 0;
    }

    auto mgr_res = jumpup::route::RouteManager::create_linux();
    if (!mgr_res) {
        return print_error(mgr_res.error(), false);
    }
    auto& mgr = *mgr_res.value();

    return std::visit(
        Overloaded{
            [&](const jumpup::route::UpCommand& cmd) -> int {
                std::vector<std::string> warnings;
                const auto res = mgr.up(cmd.config, &warnings);
                if (!res) {
                    return print_error(res.error(), cmd.json);
                }
                for (const auto& w : warnings) {
                    std::cerr << w << "\n";
                }
                if (cmd.json) {
                    std::cout << jumpup::route::format_up_json(res.value(),
                                                               warnings)
                              << "\n";
                } else {
                    std::cout << "Configured " << res.value().ifname
                              << " (ifindex=" << res.value().ifindex
                              << ", table=" << res.value().table_id
                              << ", mark="
                              << jumpup::route::format_hex_u32(
                                     res.value().fwmark)
                              << ", rp_filter=2)\n";
                }
                return 0;
            },
            [&](const jumpup::route::DisableCommand& cmd) -> int {
                const auto res = mgr.disable(cmd.ifname);
                if (!res) {
                    return print_error(res.error(), cmd.json);
                }
                if (cmd.json) {
                    std::cout << "{\"status\":\"ok\",\"disabled\":\""
                              << cmd.ifname << "\"}\n";
                } else {
                    std::cout << "Disabled " << cmd.ifname << "\n";
                }
                return 0;
            },
            [&](const jumpup::route::SyncAntileakCommand& cmd) -> int {
                const auto res = mgr.sync_antileak(cmd.request);
                if (!res) {
                    return print_error(res.error(), cmd.json);
                }
                if (cmd.json) {
                    std::cout
                        << jumpup::route::format_antileak_json(res.value())
                        << "\n";
                } else {
                    std::cout << "Synchronized table inet "
                              << jumpup::route::kAntileakTableName
                              << " (allowed="
                              << res.value().allowed_bindings.size()
                              << ", denied="
                              << res.value().denied_ifaces.size()
                              << ", strict_unmarked="
                              << (res.value().strict_unmarked ? "true"
                                                              : "false")
                              << ")\n";
                }
                return 0;
            },
            [&](const jumpup::route::TeardownCommand& cmd) -> int {
                const auto res = mgr.teardown();
                if (!res) {
                    return print_error(res.error(), cmd.json);
                }
                if (cmd.json) {
                    std::cout << "{\"status\":\"ok\",\"teardown\":true}\n";
                } else {
                    std::cout << "Teardown complete\n";
                }
                return 0;
            },
            [&](const jumpup::route::StatusCommand& cmd) -> int {
                const auto res = mgr.status();
                if (!res) {
                    return print_error(res.error(), cmd.json);
                }
                if (cmd.json) {
                    std::cout << jumpup::route::format_status_json(res.value())
                              << "\n";
                } else {
                    std::cout << jumpup::route::format_status_text(res.value());
                }
                return 0;
            },
            [](const jumpup::route::HelpCommand&) -> int {
                std::cout << jumpup::route::route_cli_usage();
                return 0;
            }},
        parsed.value());
}
