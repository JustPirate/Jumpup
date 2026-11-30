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
