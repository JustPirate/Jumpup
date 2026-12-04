#pragma once

#include "jumpup/steer/policy.hpp"

#include <array>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <functional>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

extern "C" {

struct JumpUpSteerCRequest {
    uint8_t hook;       // 0 = Connect, 1 = Bind, 2 = Close, 3 = RedirectRegister
    uint8_t family;     // 1 = IPv4, 2 = IPv6
    uint8_t protocol;   // 0 = Unknown, 1 = Tcp, 2 = Udp, 3 = Mptcp
    uint8_t reserved;
    uint16_t port;
    uint16_t local_bound_port;
    uint8_t addr_bytes[16];
    uint64_t sockfd_key;
};

struct JumpUpSteerCDecision {
    uint8_t allow;      // 1 = allow, 0 = deny
    uint8_t bypass;     // 1 = pass through untouched
    uint8_t mode;       // 0 = Mark, 1 = Bind, 2 = Both
    uint8_t allow_unpriv_fallback;
    uint32_t mark;
    int32_t deny_errno;
    char iface[16];
    char bind_ip[64];
    uint8_t redirect;
    uint16_t redirect_port;
};

using JumpUpSteerCallbackFn = void (*)(void* user_data,
                                       const JumpUpSteerCRequest* req,
                                       JumpUpSteerCDecision* out);

void jumpup_steer_bridge_set_callback(JumpUpSteerCallbackFn fn,
                                      void* user_data) noexcept;
void jumpup_steer_bridge_clear_callback() noexcept;

}  // extern "C"

namespace jumpup::steer {

enum class SteerProtocol : uint8_t {
    Unknown = 0,
    Tcp = 1,
    Udp = 2,
    Mptcp = 3
};

struct SteerRequest {
    HookKind hook = HookKind::Connect;
    AddressFamily family = AddressFamily::Any;
    SteerProtocol protocol = SteerProtocol::Unknown;
    std::array<uint8_t, 16> addr_bytes{};
    std::string addr_str{};
    uint16_t port = 0;
    uint64_t sockfd_key = 0;
    uint16_t local_bound_port = 0;

    bool operator==(const SteerRequest&) const = default;
};

struct BridgeDecision {
    bool allow = true;
    bool bypass = false;
    uint32_t mark = 0;
    std::string bind_ip{};
    std::string ifname{};
    int deny_errno = ENETUNREACH;
    bool redirect = false;
    uint16_t redirect_port = 0;

    bool operator==(const BridgeDecision&) const = default;
};

struct WanBindEntry {
    std::string ifname{};
    uint32_t fwmark = 0;
    std::string ipv4_addr{};
    std::string ipv6_addr{};

    bool operator==(const WanBindEntry&) const = default;
};

[[nodiscard]] bool is_loopback_address(AddressFamily family,
                                       const std::array<uint8_t, 16>& addr_bytes) noexcept;
[[nodiscard]] bool is_unspecified_address(AddressFamily family,
                                          const std::array<uint8_t, 16>& addr_bytes) noexcept;

class SteerPolicyBridge {
public:
    using PolicyResolver = std::function<std::optional<BridgeDecision>(const SteerRequest&)>;

    SteerPolicyBridge() = default;
    ~SteerPolicyBridge();

    SteerPolicyBridge(const SteerPolicyBridge&) = delete;
    SteerPolicyBridge& operator=(const SteerPolicyBridge&) = delete;
    SteerPolicyBridge(SteerPolicyBridge&&) = delete;
    SteerPolicyBridge& operator=(SteerPolicyBridge&&) = delete;

    void set_resolver(PolicyResolver resolver);
    void clear_resolver();

    void set_fallback_policy(SteerPolicy policy);
    void clear_fallback_policy();

    void update_wan_bindings(std::vector<WanBindEntry> entries);

    void set_mode(SteerMode mode);
    [[nodiscard]] SteerMode mode() const;

    void set_allow_unpriv_fallback(bool allow);
    [[nodiscard]] bool allow_unpriv_fallback() const;

    void set_deny_when_no_eligible(bool deny);
    [[nodiscard]] bool deny_when_no_eligible() const;

    void set_default_deny_errno(int err_no);
    [[nodiscard]] int default_deny_errno() const;

    [[nodiscard]] BridgeDecision evaluate(const SteerRequest& req) const;
    [[nodiscard]] BridgeDecision evaluate(const struct sockaddr* addr,
                                          socklen_t addrlen,
                                          HookKind hook,
                                          SteerProtocol protocol = SteerProtocol::Unknown,
                                          uint64_t sockfd_key = 0) const;

    [[nodiscard]] bool install_in_process();
    void uninstall_in_process();
    [[nodiscard]] bool is_installed_in_process() const noexcept;

private:
    struct ParsedWanBinding {
        WanBindEntry entry{};
        bool has_v4 = false;
        std::array<uint8_t, 4> v4_bytes{};
        bool has_v6 = false;
        std::array<uint8_t, 16> v6_bytes{};
    };

    static void c_bridge_trampoline(void* user_data,
                                    const JumpUpSteerCRequest* req,
                                    JumpUpSteerCDecision* out) noexcept;

    [[nodiscard]] std::string lookup_bind_ip_locked(std::string_view ifname,
                                                      AddressFamily family) const;

    mutable std::shared_mutex mutex_{};
    PolicyResolver resolver_{};
    SteerPolicy fallback_policy_{};
    std::vector<ParsedWanBinding> wan_bindings_{};
    SteerMode mode_ = SteerMode::Both;
    bool allow_unpriv_fallback_ = false;
    bool deny_when_no_eligible_ = true;
    int default_deny_errno_ = ENETUNREACH;
    std::atomic<bool> installed_{false};
};

}  // namespace jumpup::steer
