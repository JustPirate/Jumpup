#include "jumpup/bw_meter/bw_meter.hpp"
#include "jumpup/common/types.hpp"
#include "jumpup/config/config.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/logger.hpp"
#include "jumpup/health_mon/health_mon.hpp"
#include "jumpup/net_discover/net_discover.hpp"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

std::atomic<bool> g_stop_requested{false};

void handle_signal(int) {
    g_stop_requested.store(true, std::memory_order_release);
}

std::string json_escape(std::string_view sv) {
    std::string out;
    out.reserve(sv.size() + 8u);
    for (const char ch : sv) {
        const auto uc = static_cast<unsigned char>(ch);
        switch (ch) {
            case '"':
                out.append("\\\"");
                break;
            case '\\':
                out.append("\\\\");
                break;
            case '\b':
                out.append("\\b");
                break;
            case '\f':
                out.append("\\f");
                break;
            case '\n':
                out.append("\\n");
                break;
            case '\r':
                out.append("\\r");
                break;
            case '\t':
                out.append("\\t");
                break;
            default:
                if (uc < 0x20u) {
                    char buf[7]{};
                    std::snprintf(buf, sizeof(buf), "\\u%04x",
                                  static_cast<unsigned int>(uc));
                    out.append(buf);
                } else {
                    out.push_back(ch);
                }
                break;
        }
    }
    return out;
}

void write_json_str(std::ostringstream& os, std::string_view sv) {
    os << '"' << json_escape(sv) << '"';
}

std::string format_interfaces_json(
    const std::vector<jumpup::net_discover::DiscoveredInterface>& ifaces) {
    std::ostringstream os;
    os << '[';
    for (std::size_t i = 0; i < ifaces.size(); ++i) {
        if (i > 0u) {
            os << ',';
        }
        const auto& d = ifaces[i];
        const auto& p = d.platform_info;
        os << '{';
        os << "\"name\":";
        write_json_str(os, p.name);
        os << ",\"native_id\":";
        write_json_str(os, p.native_id);
        os << ",\"ifindex\":" << p.ifindex;
        os << ",\"type\":";
        write_json_str(os, jumpup::platform::to_string(p.type));
        os << ",\"admin_up\":" << (p.admin_up ? "true" : "false");
        os << ",\"carrier_up\":" << (p.carrier_up ? "true" : "false");
        os << ",\"ipv4_addrs\":[";
        for (std::size_t j = 0; j < p.ipv4_addrs.size(); ++j) {
            if (j > 0u) {
                os << ',';
            }
            os << "{\"address\":";
            write_json_str(os, p.ipv4_addrs[j].address);
            os << ",\"prefix_len\":"
               << static_cast<unsigned int>(p.ipv4_addrs[j].prefix_len) << '}';
        }
        os << "],\"ipv6_addrs\":[";
        for (std::size_t j = 0; j < p.ipv6_addrs.size(); ++j) {
            if (j > 0u) {
                os << ',';
            }
            os << "{\"address\":";
            write_json_str(os, p.ipv6_addrs[j].address);
            os << ",\"prefix_len\":"
               << static_cast<unsigned int>(p.ipv6_addrs[j].prefix_len) << '}';
        }
        os << "],\"mac_addr\":";
        write_json_str(os, p.mac_addr);
        os << ",\"gateway_v4\":";
        if (p.gateway_v4.has_value()) {
            write_json_str(os, *p.gateway_v4);
        } else {
            os << "null";
        }
        os << ",\"gateway_v6\":";
        if (p.gateway_v6.has_value()) {
            write_json_str(os, *p.gateway_v6);
        } else {
            os << "null";
        }
        os << ",\"mtu\":" << p.mtu;
        os << ",\"enabled\":" << (d.policy.enabled ? "true" : "false");
        os << ",\"effective_fwmark\":" << d.effective_fwmark;
        os << ",\"effective_table_id\":" << d.effective_table_id;
        os << ",\"is_eligible_wan\":" << (d.is_eligible_wan ? "true" : "false");
        os << ",\"manager_info\":{\"host_manager\":";
        write_json_str(
            os, jumpup::net_discover::to_string(d.manager_info.host_manager));
        os << ",\"managed_by_nm\":"
           << (d.manager_info.managed_by_nm ? "true" : "false");
        os << ",\"managed_by_networkd\":"
           << (d.manager_info.managed_by_networkd ? "true" : "false");
        os << ",\"state_detail\":";
        write_json_str(os, d.manager_info.state_detail);
        os << "}}";
    }
    os << ']';
    return os.str();
}

std::string format_health_json(
    const std::vector<jumpup::health_mon::InterfaceHealth>& health_list) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(4) << '[';
    for (std::size_t i = 0; i < health_list.size(); ++i) {
        if (i > 0u) {
            os << ',';
        }
        const auto& h = health_list[i];
        os << '{';
        os << "\"ifname\":";
        write_json_str(os, h.ifname);
        os << ",\"native_id\":";
        write_json_str(os, h.native_id);
        os << ",\"ifindex\":" << h.ifindex;
        os << ",\"state\":";
        write_json_str(os, jumpup::common::to_string(h.state));
        os << ",\"ewma_rtt_ms\":" << h.ewma_rtt_ms;
        os << ",\"ewma_jitter_ms\":" << h.ewma_jitter_ms;
        os << ",\"ewma_loss\":" << h.ewma_loss;
        os << ",\"last_rtt_ms\":" << h.last_rtt_ms;
        os << ",\"stability_score\":" << h.stability_score;
        os << ",\"consecutive_successes\":" << h.consecutive_successes;
        os << ",\"consecutive_failures\":" << h.consecutive_failures;
        os << ",\"consecutive_degraded\":" << h.consecutive_degraded;
        os << ",\"total_probes\":" << h.total_probes;
        os << ",\"total_failures\":" << h.total_failures;
        os << ",\"flap_count\":" << h.flap_count;
        os << ",\"last_err_no\":" << h.last_err_no;
        os << ",\"last_error\":";
        write_json_str(os, h.last_error);
        os << '}';
    }
    os << ']';
    return os.str();
}

std::string format_bw_json(
    const std::vector<jumpup::bw_meter::InterfaceBandwidth>& bw_list) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(4) << '[';
    for (std::size_t i = 0; i < bw_list.size(); ++i) {
        if (i > 0u) {
            os << ',';
        }
        const auto& b = bw_list[i];
        os << '{';
        os << "\"ifname\":";
        write_json_str(os, b.ifname);
        os << ",\"native_id\":";
        write_json_str(os, b.native_id);
        os << ",\"ifindex\":" << b.ifindex;
        os << ",\"rx_bps\":" << b.rx_bps;
        os << ",\"tx_bps\":" << b.tx_bps;
        os << ",\"total_rx_bytes\":" << b.total_rx_bytes;
        os << ",\"total_tx_bytes\":" << b.total_tx_bytes;
        os << ",\"rx_packets\":" << b.rx_packets;
        os << ",\"tx_packets\":" << b.tx_packets;
        os << ",\"torrent_rx_bytes\":" << b.torrent_rx_bytes;
        os << ",\"torrent_tx_bytes\":" << b.torrent_tx_bytes;
        os << ",\"torrent_rx_bps\":" << b.torrent_rx_bps;
        os << ",\"torrent_tx_bps\":" << b.torrent_tx_bps;
        os << ",\"background_rx_bps\":" << b.background_rx_bps;
        os << ",\"background_tx_bps\":" << b.background_tx_bps;
        os << ",\"ewma_dl_capacity_mbps\":" << b.ewma_dl_capacity_mbps;
        os << ",\"ewma_ul_capacity_mbps\":" << b.ewma_ul_capacity_mbps;
        os << ",\"available_dl_mbps\":" << b.available_dl_mbps;
        os << ",\"available_ul_mbps\":" << b.available_ul_mbps;
        os << ",\"dl_utilization\":" << b.dl_utilization;
        os << ",\"ul_utilization\":" << b.ul_utilization;
        os << ",\"is_metered\":" << (b.is_metered ? "true" : "false");
        os << ",\"metered_limit_bytes\":" << b.metered_limit_bytes;
        os << ",\"metered_bytes_used\":" << b.metered_bytes_used;
        os << ",\"metered_cap_reached\":"
           << (b.metered_cap_reached ? "true" : "false");
        os << '}';
    }
    os << ']';
    return os.str();
}

std::string format_alerts_json(
    const std::vector<jumpup::diag::AlertEntry>& alerts) {
    std::ostringstream os;
    os << '[';
    for (std::size_t i = 0; i < alerts.size(); ++i) {
        if (i > 0u) {
            os << ',';
        }
        const auto& a = alerts[i];
        os << '{';
        os << "\"id\":" << a.id;
        os << ",\"severity\":";
        write_json_str(os, jumpup::diag::to_string(a.severity));
        os << ",\"component\":";
        write_json_str(os, a.component);
        os << ",\"code\":";
        write_json_str(os, a.code);
        os << ",\"message\":";
        write_json_str(os, a.message);
        os << ",\"ifname\":";
        write_json_str(os, a.ifname);
        os << '}';
    }
    os << ']';
    return os.str();
}

bool write_file_atomic(const std::filesystem::path& target,
                       std::string_view content) {
    std::error_code ec;
    if (target.has_parent_path()) {
        std::filesystem::create_directories(target.parent_path(), ec);
    }
    std::filesystem::path tmp = target;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            return false;
        }
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.flush();
        if (!out.good()) {
            return false;
        }
    }
    std::filesystem::rename(tmp, target, ec);
    return !ec;
}

int cmd_discover(int argc, char** argv) {
    bool json = false;
    bool include_loopback = false;
    for (int i = 2; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--json") {
            json = true;
        } else if (arg == "--include-loopback") {
            include_loopback = true;
        } else {
            std::cerr << "Unknown discover option: " << arg << '\n';
            return 2;
        }
    }

    auto cfg_mgr = std::make_shared<jumpup::config::ConfigManager>();
    jumpup::net_discover::NetDiscoveryOptions opts{};
    opts.poll_interval_ms = 0;
    opts.include_loopback = include_loopback;
    opts.detect_host_manager = true;
    opts.run_initial_refresh_on_start = false;

    auto disc_res =
        jumpup::net_discover::NetDiscover::create(cfg_mgr, nullptr, nullptr, opts);
    if (!disc_res) {
        std::cerr << "Failed to create NetDiscover: "
                  << disc_res.error().message << '\n';
        return 1;
    }

    auto& disc = *disc_res.value();
    auto snap_res = disc.refresh();
    if (!snap_res) {
        std::cerr << "NetDiscover::refresh failed: "
                  << snap_res.error().message << '\n';
        return 1;
    }

    if (json) {
        std::ostringstream os;
        os << "{\"host_manager\":";
        write_json_str(os, jumpup::net_discover::to_string(disc.host_manager()));
        os << ",\"interfaces\":" << format_interfaces_json(snap_res.value())
           << "}\n";
        std::cout << os.str();
    } else {
        std::cout << "Host manager: "
                  << jumpup::net_discover::to_string(disc.host_manager())
                  << '\n';
        for (const auto& d : snap_res.value()) {
            std::cout << d.platform_info.name
                      << " ifindex=" << d.platform_info.ifindex
                      << " type="
                      << jumpup::platform::to_string(d.platform_info.type)
                      << " admin=" << (d.platform_info.admin_up ? "up" : "down")
                      << " carrier="
                      << (d.platform_info.carrier_up ? "up" : "down")
                      << " eligible=" << (d.is_eligible_wan ? "yes" : "no")
                      << '\n';
        }
    }
    return 0;
}

int cmd_run(int argc, char** argv) {
    std::filesystem::path config_path;
    std::filesystem::path status_path;
    std::filesystem::path ready_path;
    uint32_t interval_ms = 250;
    uint32_t bw_interval_ms = 250;
    uint32_t discover_poll_ms = 500;
    bool include_loopback = false;

    for (int i = 2; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        auto next_val = [&](std::string_view flag) -> std::optional<std::string_view> {
            if (i + 1 >= argc) {
                std::cerr << "Missing value for " << flag << '\n';
                return std::nullopt;
            }
            return std::string_view(argv[++i]);
        };

        if (arg == "--config") {
            auto v = next_val(arg);
            if (!v) return 2;
            config_path = std::string(*v);
        } else if (arg == "--status-file") {
            auto v = next_val(arg);
            if (!v) return 2;
            status_path = std::string(*v);
        } else if (arg == "--ready-file") {
            auto v = next_val(arg);
            if (!v) return 2;
            ready_path = std::string(*v);
        } else if (arg == "--interval-ms") {
            auto v = next_val(arg);
            if (!v) return 2;
            interval_ms = static_cast<uint32_t>(std::stoul(std::string(*v)));
        } else if (arg == "--bw-interval-ms") {
            auto v = next_val(arg);
            if (!v) return 2;
            bw_interval_ms = static_cast<uint32_t>(std::stoul(std::string(*v)));
        } else if (arg == "--discover-poll-ms") {
            auto v = next_val(arg);
            if (!v) return 2;
            discover_poll_ms =
                static_cast<uint32_t>(std::stoul(std::string(*v)));
        } else if (arg == "--include-loopback") {
            include_loopback = true;
        } else {
            std::cerr << "Unknown run option: " << arg << '\n';
            return 2;
        }
    }

    if (status_path.empty()) {
        std::cerr << "--status-file is required\n";
        return 2;
    }

    jumpup::config::JumpUpConfig initial_cfg{};
    std::optional<std::filesystem::file_time_type> last_cfg_mtime;
    if (!config_path.empty()) {
        auto cfg_res = jumpup::config::load_config(config_path);
        if (!cfg_res) {
            std::cerr << "Failed to load config: " << cfg_res.error().message
                      << '\n';
            return 1;
        }
        initial_cfg = std::move(cfg_res.value());
        std::error_code ec;
        last_cfg_mtime = std::filesystem::last_write_time(config_path, ec);
    }

    auto cfg_mgr_res =
        jumpup::config::ConfigManager::create_validated(initial_cfg);
    if (!cfg_mgr_res) {
        std::cerr << "Invalid configuration: " << cfg_mgr_res.error().message
                  << '\n';
        return 1;
    }
    std::shared_ptr<jumpup::config::ConfigManager> cfg_mgr(
        std::move(cfg_mgr_res.value()));

    jumpup::diag::Logger logger;
    jumpup::diag::AlertRingBuffer alerts(256);

    jumpup::net_discover::NetDiscoveryOptions disc_opts{};
    disc_opts.poll_interval_ms = discover_poll_ms;
    disc_opts.include_loopback = include_loopback;
    disc_opts.detect_host_manager = true;
    disc_opts.run_initial_refresh_on_start = true;

    auto disc_res = jumpup::net_discover::NetDiscover::create(
        cfg_mgr, &logger, &alerts, disc_opts);
    if (!disc_res) {
        std::cerr << "NetDiscover::create failed: "
                  << disc_res.error().message << '\n';
        return 1;
    }
    auto disc = std::move(disc_res.value());

    auto health_res = jumpup::health_mon::HealthMonitor::create(
        cfg_mgr, &logger, &alerts, {});
    if (!health_res) {
        std::cerr << "HealthMonitor::create failed: "
                  << health_res.error().message << '\n';
        return 1;
    }
    auto health = std::move(health_res.value());

    jumpup::bw_meter::BwMeterOptions bw_opts{};
    bw_opts.sample_interval_ms = bw_interval_ms;
    bw_opts.include_loopback = include_loopback;
    auto bw_res =
        jumpup::bw_meter::BwMeter::create(cfg_mgr, &logger, &alerts, bw_opts);
    if (!bw_res) {
        std::cerr << "BwMeter::create failed: " << bw_res.error().message
                  << '\n';
        return 1;
    }
    auto bw = std::move(bw_res.value());

    auto to_platform_vec =
        [](const std::vector<jumpup::net_discover::DiscoveredInterface>& snap) {
            std::vector<jumpup::platform::PlatformInterfaceInfo> out;
            out.reserve(snap.size());
            for (const auto& d : snap) {
                out.push_back(d.platform_info);
            }
            return out;
        };

    const auto sub_id = disc->subscribe(
        [&](const jumpup::net_discover::NetDiscoveryEvent& ev) {
            const auto infos = to_platform_vec(ev.snapshot);
            health->on_interfaces_updated(infos);
            bw->on_interfaces_updated(infos);
        });

    if (const auto sr = disc->start(); !sr) {
        std::cerr << "NetDiscover::start failed: " << sr.error().message
                  << '\n';
        return 1;
    }

    {
        const auto infos = to_platform_vec(disc->snapshot());
        health->on_interfaces_updated(infos);
        bw->on_interfaces_updated(infos);
    }

    (void)health->probe_once();
    (void)bw->sample_once();

    if (const auto hr = health->start(); !hr) {
        std::cerr << "HealthMonitor::start failed: " << hr.error().message
                  << '\n';
        disc->unsubscribe(sub_id);
        disc->stop();
        return 1;
    }
    if (const auto br = bw->start(); !br) {
        std::cerr << "BwMeter::start failed: " << br.error().message << '\n';
        health->stop();
        disc->unsubscribe(sub_id);
        disc->stop();
        return 1;
    }

    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    bool ready_written = false;
    while (!g_stop_requested.load(std::memory_order_acquire)) {
        if (!config_path.empty()) {
            std::error_code ec;
            const auto mt = std::filesystem::last_write_time(config_path, ec);
            if (!ec && (!last_cfg_mtime.has_value() || mt != *last_cfg_mtime)) {
                last_cfg_mtime = mt;
                auto reloaded = jumpup::config::load_config(config_path);
                if (reloaded) {
                    (void)cfg_mgr->replace_config(std::move(reloaded.value()));
                }
            }
        }

        std::ostringstream os;
        os << "{\"host_manager\":";
        write_json_str(os,
                       jumpup::net_discover::to_string(disc->host_manager()));
        os << ",\"interfaces\":" << format_interfaces_json(disc->snapshot());
        os << ",\"health\":" << format_health_json(health->snapshot());
        os << ",\"bandwidth\":" << format_bw_json(bw->snapshot());
        os << ",\"alerts\":" << format_alerts_json(alerts.recent_alerts(50));
        os << "}\n";

        if (!write_file_atomic(status_path, os.str())) {
            std::cerr << "Failed to write status file: " << status_path << '\n';
        } else if (!ready_written && !ready_path.empty()) {
            (void)write_file_atomic(ready_path, "ready\n");
            ready_written = true;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(interval_ms));
    }

    bw->stop();
    health->stop();
    disc->unsubscribe(sub_id);
    disc->stop();
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: jumpup_phase2_probe <discover|run> [options]\n";
        return 2;
    }
    const std::string_view cmd(argv[1]);
    if (cmd == "discover") {
        return cmd_discover(argc, argv);
    }
    if (cmd == "run") {
        return cmd_run(argc, argv);
    }
    std::cerr << "Unknown command: " << cmd << '\n';
    return 2;
}
