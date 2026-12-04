#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/config/config.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>

namespace jumpup::config {

struct InterfacePolicyPatch {
    std::optional<bool> enabled{};
    std::optional<bool> is_metered{};
    std::optional<uint64_t> metered_limit_bytes{};
    std::optional<double> cost_weight{};
    std::optional<uint32_t> max_peers{};
    std::optional<uint32_t> target_peers{};
    std::optional<bool> outbound_only{};
    std::optional<uint32_t> fwmark{};
    std::optional<common::RouteTableId> table_id{};

    bool operator==(const InterfacePolicyPatch&) const = default;
};

struct MptcpPolicyPatch {
    std::optional<bool> enabled{};
    std::optional<std::string> vps_host{};
    std::optional<uint16_t> vps_port{};
    std::optional<std::string> path_manager{};
    std::optional<uint32_t> fwmark{};

    bool operator==(const MptcpPolicyPatch&) const = default;
};

struct GeneralPolicyPatch {
    std::optional<std::string> save_dir{};
    std::optional<std::string> log_level{};
    std::optional<std::string> log_dir{};
    std::optional<uint16_t> listen_port{};
    std::optional<bool> enable_tcp{};
    std::optional<bool> enable_utp{};
    std::optional<bool> enable_dht{};
    std::optional<std::vector<std::string>> dht_bootstrap_nodes{};
    std::optional<bool> strict_unmarked{};
    std::optional<bool> block_dns_leaks{};
    std::optional<int64_t> max_download_rate_bps{};
    std::optional<int64_t> max_upload_rate_bps{};
    std::optional<int32_t> max_connections{};
    std::optional<int32_t> max_connections_per_torrent{};
    std::optional<bool> enable_pex{};
    std::optional<bool> enable_lsd{};

    bool operator==(const GeneralPolicyPatch&) const = default;
};

struct ConfigChangeEvent {
    uint64_t generation = 0;
    JumpUpConfig config{};
    std::optional<std::string> changed_interface{};

    bool operator==(const ConfigChangeEvent&) const = default;
};

class ConfigManager {
public:
    using SubscriptionId = uint64_t;
    using ConfigChangeCallback = std::function<void(const ConfigChangeEvent&)>;

    ConfigManager() = default;
    explicit ConfigManager(JumpUpConfig initial);

    [[nodiscard]] static common::Result<std::unique_ptr<ConfigManager>>
    create_validated(JumpUpConfig initial);

    [[nodiscard]] JumpUpConfig snapshot() const;
    [[nodiscard]] uint64_t generation() const noexcept;

    [[nodiscard]] std::optional<InterfacePolicyConfig> interface_policy(
        std::string_view ifname) const;
    [[nodiscard]] InterfacePolicyConfig effective_interface_policy(
        std::string_view ifname) const;

    common::Result<InterfacePolicyConfig> update_interface_policy(
        std::string_view ifname,
        const InterfacePolicyPatch& patch);

    common::Result<MptcpConfig> update_mptcp_config(
        const MptcpPolicyPatch& patch);

    common::Result<GeneralConfig> update_general_config(
        const GeneralPolicyPatch& patch);

    common::Result<void> replace_config(JumpUpConfig next);

    [[nodiscard]] SubscriptionId subscribe(ConfigChangeCallback cb);
    void unsubscribe(SubscriptionId id);

private:
    void notify_subscribers(const ConfigChangeEvent& event);

    mutable std::shared_mutex mutex_{};
    JumpUpConfig config_{};
    uint64_t generation_ = 1;

    mutable std::mutex sub_mutex_{};
    SubscriptionId next_sub_id_ = 1;
    std::map<SubscriptionId, ConfigChangeCallback> subscribers_{};
};

}  // namespace jumpup::config
