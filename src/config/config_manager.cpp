#include "jumpup/config/config_manager.hpp"

#include <cctype>
#include <cerrno>
#include <shared_mutex>
#include <utility>
#include <vector>

namespace jumpup::config {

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

}  // namespace

ConfigManager::ConfigManager(JumpUpConfig initial)
    : config_(std::move(initial)) {}

common::Result<std::unique_ptr<ConfigManager>> ConfigManager::create_validated(
    JumpUpConfig initial) {
    if (const auto valid = validate_config(initial); !valid) {
        return common::Result<std::unique_ptr<ConfigManager>>::err(
            valid.error());
    }
    return common::Result<std::unique_ptr<ConfigManager>>::ok(
        std::make_unique<ConfigManager>(std::move(initial)));
}

JumpUpConfig ConfigManager::snapshot() const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    return config_;
}

uint64_t ConfigManager::generation() const noexcept {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    return generation_;
}

std::optional<InterfacePolicyConfig> ConfigManager::interface_policy(
    std::string_view ifname) const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    const auto it = config_.interfaces.find(std::string(ifname));
    if (it == config_.interfaces.end()) {
        return std::nullopt;
    }
    return it->second;
}

InterfacePolicyConfig ConfigManager::effective_interface_policy(
    std::string_view ifname) const {
    if (const auto found = interface_policy(ifname)) {
        return *found;
    }
    return InterfacePolicyConfig{};
}

common::Result<InterfacePolicyConfig> ConfigManager::update_interface_policy(
    std::string_view ifname,
    const InterfacePolicyPatch& patch) {
    ConfigChangeEvent event{};
    InterfacePolicyConfig updated_policy{};

    {
        std::unique_lock<std::shared_mutex> lock(mutex_);
        const std::string key(ifname);
        InterfacePolicyConfig candidate{};
        if (const auto it = config_.interfaces.find(key);
            it != config_.interfaces.end()) {
            candidate = it->second;
        }

        if (patch.enabled.has_value()) {
            candidate.enabled = *patch.enabled;
        }
        if (patch.is_metered.has_value()) {
            candidate.is_metered = *patch.is_metered;
        }
        if (patch.metered_limit_bytes.has_value()) {
            candidate.metered_limit_bytes = *patch.metered_limit_bytes;
        }
        if (patch.cost_weight.has_value()) {
            candidate.cost_weight = *patch.cost_weight;
        }
        if (patch.max_peers.has_value()) {
            candidate.max_peers = *patch.max_peers;
        }
        if (patch.target_peers.has_value()) {
            candidate.target_peers = *patch.target_peers;
        }
        if (patch.outbound_only.has_value()) {
            candidate.outbound_only = *patch.outbound_only;
        }
        if (patch.fwmark.has_value()) {
            if (*patch.fwmark == 0u) {
                candidate.fwmark.reset();
            } else {
                candidate.fwmark = *patch.fwmark;
            }
        }
        if (patch.table_id.has_value()) {
            if (*patch.table_id == 0u) {
                candidate.table_id.reset();
            } else {
                candidate.table_id = *patch.table_id;
            }
        }

        if (const auto valid = validate_interface_policy(key, candidate);
            !valid) {
            return common::Result<InterfacePolicyConfig>::err(valid.error());
        }

        config_.interfaces[key] = candidate;
        ++generation_;
        updated_policy = candidate;
        event.generation = generation_;
        event.config = config_;
        event.changed_interface = key;
    }

    notify_subscribers(event);
    return common::Result<InterfacePolicyConfig>::ok(std::move(updated_policy));
}

common::Result<MptcpConfig> ConfigManager::update_mptcp_config(
    const MptcpPolicyPatch& patch) {
    ConfigChangeEvent event{};
    MptcpConfig updated{};

    {
        std::unique_lock<std::shared_mutex> lock(mutex_);
        JumpUpConfig next = config_;
        if (patch.enabled.has_value()) {
            next.mptcp.enabled = *patch.enabled;
        }
        if (patch.vps_host.has_value()) {
            next.mptcp.vps_host = *patch.vps_host;
        }
        if (patch.vps_port.has_value()) {
            next.mptcp.vps_port = *patch.vps_port;
        }
        if (patch.path_manager.has_value()) {
            next.mptcp.path_manager = to_lower_ascii(*patch.path_manager);
        }
        if (patch.fwmark.has_value()) {
            next.mptcp.fwmark = *patch.fwmark;
        }

        if (const auto valid = validate_config(next); !valid) {
            return common::Result<MptcpConfig>::err(valid.error());
        }

        config_ = std::move(next);
        ++generation_;
        updated = config_.mptcp;
        event.generation = generation_;
        event.config = config_;
    }

    notify_subscribers(event);
    return common::Result<MptcpConfig>::ok(std::move(updated));
}

common::Result<void> ConfigManager::replace_config(JumpUpConfig next) {
    if (const auto valid = validate_config(next); !valid) {
        return valid;
    }

    ConfigChangeEvent event{};
    {
        std::unique_lock<std::shared_mutex> lock(mutex_);
        config_ = std::move(next);
        ++generation_;
        event.generation = generation_;
        event.config = config_;
    }

    notify_subscribers(event);
    return common::Result<void>::ok();
}

ConfigManager::SubscriptionId ConfigManager::subscribe(
    ConfigChangeCallback cb) {
    if (!cb) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(sub_mutex_);
    const SubscriptionId id = next_sub_id_++;
    subscribers_.emplace(id, std::move(cb));
    return id;
}

void ConfigManager::unsubscribe(SubscriptionId id) {
    if (id == 0u) {
        return;
    }
    std::lock_guard<std::mutex> lock(sub_mutex_);
    subscribers_.erase(id);
}

void ConfigManager::notify_subscribers(const ConfigChangeEvent& event) {
    std::vector<ConfigChangeCallback> callbacks;
    {
        std::lock_guard<std::mutex> lock(sub_mutex_);
        callbacks.reserve(subscribers_.size());
        for (const auto& [id, cb] : subscribers_) {
            (void)id;
            if (cb) {
                callbacks.push_back(cb);
            }
        }
    }
    for (const auto& cb : callbacks) {
        cb(event);
    }
}

}  // namespace jumpup::config
