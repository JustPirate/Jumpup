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

common::Result<GeneralConfig> ConfigManager::update_general_config(
    const GeneralPolicyPatch& patch) {
    ConfigChangeEvent event{};
    GeneralConfig updated{};

    {
        std::unique_lock<std::shared_mutex> lock(mutex_);
        JumpUpConfig next = config_;
        if (patch.save_dir.has_value()) {
            next.general.save_dir = *patch.save_dir;
        }
        if (patch.log_level.has_value()) {
            next.general.log_level = to_lower_ascii(*patch.log_level);
        }
        if (patch.log_dir.has_value()) {
            next.general.log_dir = *patch.log_dir;
        }
        if (patch.listen_port.has_value()) {
            next.general.listen_port = *patch.listen_port;
        }
        if (patch.enable_tcp.has_value()) {
            next.general.enable_tcp = *patch.enable_tcp;
        }
        if (patch.enable_utp.has_value()) {
            next.general.enable_utp = *patch.enable_utp;
        }
        if (patch.enable_dht.has_value()) {
            next.general.enable_dht = *patch.enable_dht;
        }
        if (patch.dht_bootstrap_nodes.has_value()) {
            next.general.dht_bootstrap_nodes = *patch.dht_bootstrap_nodes;
        }
        if (patch.strict_unmarked.has_value()) {
            next.general.strict_unmarked = *patch.strict_unmarked;
        }
        if (patch.block_dns_leaks.has_value()) {
            next.general.block_dns_leaks = *patch.block_dns_leaks;
        }
        if (patch.max_download_rate_bps.has_value()) {
            next.general.max_download_rate_bps = *patch.max_download_rate_bps;
        }
        if (patch.max_upload_rate_bps.has_value()) {
            next.general.max_upload_rate_bps = *patch.max_upload_rate_bps;
        }
        if (patch.max_connections.has_value()) {
            next.general.max_connections = *patch.max_connections;
        }
        if (patch.max_connections_per_torrent.has_value()) {
            next.general.max_connections_per_torrent =
                *patch.max_connections_per_torrent;
        }
        if (patch.enable_pex.has_value()) {
            next.general.enable_pex = *patch.enable_pex;
        }
        if (patch.enable_lsd.has_value()) {
            next.general.enable_lsd = *patch.enable_lsd;
        }
        if (patch.enable_upnp.has_value()) {
            next.general.enable_upnp = *patch.enable_upnp;
        }
        if (patch.enable_natpmp.has_value()) {
            next.general.enable_natpmp = *patch.enable_natpmp;
        }
        if (patch.onboarding_completed.has_value()) {
            next.general.onboarding_completed = *patch.onboarding_completed;
        }
        if (patch.enable_notifications.has_value()) {
            next.general.enable_notifications = *patch.enable_notifications;
        }
        if (patch.disk_warn_free_bytes.has_value()) {
            next.general.disk_warn_free_bytes = *patch.disk_warn_free_bytes;
        }
        if (patch.pause_on_disk_full.has_value()) {
            next.general.pause_on_disk_full = *patch.pause_on_disk_full;
        }

        if (const auto valid = validate_config(next); !valid) {
            return common::Result<GeneralConfig>::err(valid.error());
        }

        config_ = std::move(next);
        ++generation_;
        updated = config_.general;
        event.generation = generation_;
        event.config = config_;
    }

    notify_subscribers(event);
    return common::Result<GeneralConfig>::ok(std::move(updated));
}

common::Result<UiConfig> ConfigManager::update_ui_config(
    const UiPolicyPatch& patch) {
    ConfigChangeEvent event{};
    UiConfig updated{};

    {
        std::unique_lock<std::shared_mutex> lock(mutex_);
        JumpUpConfig next = config_;
        if (patch.bind.has_value()) {
            next.ui.bind = *patch.bind;
        }
        if (patch.port.has_value()) {
            next.ui.port = *patch.port;
        }
        if (patch.auth_enabled.has_value()) {
            next.ui.auth_enabled = *patch.auth_enabled;
        }
        if (patch.auth_username.has_value()) {
            next.ui.auth_username = *patch.auth_username;
        }
        if (patch.enable_tray.has_value()) {
            next.ui.enable_tray = *patch.enable_tray;
        }
        if (patch.allowed_origins.has_value()) {
            next.ui.allowed_origins = *patch.allowed_origins;
        }

        if (const auto valid = validate_config(next); !valid) {
            return common::Result<UiConfig>::err(valid.error());
        }

        config_ = std::move(next);
        ++generation_;
        updated = config_.ui;
        event.generation = generation_;
        event.config = config_;
    }

    notify_subscribers(event);
    return common::Result<UiConfig>::ok(std::move(updated));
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

ConfigAutoSaver::ConfigAutoSaver(std::shared_ptr<ConfigManager> mgr,
                                 std::filesystem::path target_path,
                                 ErrorCallback on_error,
                                 BeforeSaveTransform before_save)
    : mgr_(std::move(mgr)),
      state_(std::make_shared<State>()) {
    state_->target_path = std::move(target_path);
    state_->on_error = std::move(on_error);
    state_->before_save = std::move(before_save);

    if (mgr_ && !state_->target_path.empty()) {
        std::weak_ptr<State> weak_state(state_);
        sub_id_ = mgr_->subscribe([weak_state](const ConfigChangeEvent& ev) {
            if (auto st = weak_state.lock()) {
                ConfigAutoSaver::on_change(st, ev);
            }
        });
    }
}

ConfigAutoSaver::~ConfigAutoSaver() {
    detach();
}

void ConfigAutoSaver::detach() noexcept {
    if (state_) {
        std::lock_guard<std::mutex> lock(state_->save_mutex);
        state_->detached = true;
    }
    if (mgr_ && sub_id_ != 0u) {
        try {
            mgr_->unsubscribe(sub_id_);
        } catch (...) {
        }
        sub_id_ = 0;
    }
}

const std::filesystem::path& ConfigAutoSaver::path() const noexcept {
    return state_->target_path;
}

uint64_t ConfigAutoSaver::last_saved_generation() const noexcept {
    if (!state_) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(state_->save_mutex);
    return state_->last_saved_generation;
}

void ConfigAutoSaver::on_change(const std::shared_ptr<State>& st,
                                const ConfigChangeEvent& ev) {
    if (!st || st->target_path.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(st->save_mutex);
    if (st->detached || ev.generation <= st->last_saved_generation) {
        return;
    }
    JumpUpConfig cfg_to_write = ev.config;
    if (st->before_save) {
        cfg_to_write = st->before_save(std::move(cfg_to_write));
    }
    const auto res = save_config(st->target_path, cfg_to_write);
    if (!res) {
        if (st->on_error) {
            st->on_error(res.error());
        }
        return;
    }
    st->last_saved_generation = ev.generation;
}

}  // namespace jumpup::config
