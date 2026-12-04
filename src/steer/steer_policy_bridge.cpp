#include "jumpup/steer/steer_policy_bridge.hpp"

#include <arpa/inet.h>
#include <cstring>
#include <dlfcn.h>
#include <mutex>
#include <netinet/in.h>

namespace jumpup::steer {

namespace {

bool is_v4_mapped_v6(const std::array<uint8_t, 16>& bytes) noexcept {
    for (std::size_t i = 0; i < 10; ++i) {
        if (bytes[i] != 0) {
            return false;
        }
    }
    return bytes[10] == 0xFFu && bytes[11] == 0xFFu;
}

std::string format_bytes(AddressFamily family, const std::array<uint8_t, 16>& bytes) {
    if (family == AddressFamily::IPv4) {
        char buf[INET_ADDRSTRLEN]{};
        struct in_addr in {};
        std::memcpy(&in, bytes.data(), 4);
        if (::inet_ntop(AF_INET, &in, buf, sizeof(buf)) != nullptr) {
            return std::string(buf);
        }
    } else if (family == AddressFamily::IPv6) {
        char buf[INET6_ADDRSTRLEN]{};
        struct in6_addr in6 {};
        std::memcpy(&in6, bytes.data(), 16);
        if (::inet_ntop(AF_INET6, &in6, buf, sizeof(buf)) != nullptr) {
            return std::string(buf);
        }
    }
    return {};
}

bool parse_sockaddr_to_request(const struct sockaddr* addr,
                               socklen_t addrlen,
                               HookKind hook,
                               SteerProtocol protocol,
                               uint64_t sockfd_key,
                               SteerRequest& out) {
    if (addr == nullptr || addrlen < static_cast<socklen_t>(sizeof(sa_family_t))) {
        return false;
    }

    out = SteerRequest{};
    out.hook = hook;
    out.protocol = protocol;
    out.sockfd_key = sockfd_key;

    if (addr->sa_family == AF_INET) {
        if (addrlen < static_cast<socklen_t>(sizeof(struct sockaddr_in))) {
            return false;
        }
        struct sockaddr_in sin {};
        std::memcpy(&sin, addr, sizeof(sin));
        out.family = AddressFamily::IPv4;
        std::memcpy(out.addr_bytes.data(), &sin.sin_addr, 4);
        out.port = ntohs(sin.sin_port);
        out.addr_str = format_bytes(AddressFamily::IPv4, out.addr_bytes);
        return true;
    }

    if (addr->sa_family == AF_INET6) {
        if (addrlen < static_cast<socklen_t>(sizeof(struct sockaddr_in6))) {
            return false;
        }
        struct sockaddr_in6 sin6 {};
        std::memcpy(&sin6, addr, sizeof(sin6));
        std::array<uint8_t, 16> raw6{};
        std::memcpy(raw6.data(), &sin6.sin6_addr, 16);
        out.port = ntohs(sin6.sin6_port);

        if (is_v4_mapped_v6(raw6)) {
            out.family = AddressFamily::IPv4;
            std::memcpy(out.addr_bytes.data(), raw6.data() + 12, 4);
        } else {
            out.family = AddressFamily::IPv6;
            out.addr_bytes = raw6;
        }
        out.addr_str = format_bytes(out.family, out.addr_bytes);
        return true;
    }

    return false;
}

bool build_sockaddr_from_request(const SteerRequest& req,
                                 struct sockaddr_storage& ss,
                                 socklen_t& len) noexcept {
    std::memset(&ss, 0, sizeof(ss));
    if (req.family == AddressFamily::IPv4) {
        auto* sin = reinterpret_cast<struct sockaddr_in*>(&ss);
        sin->sin_family = AF_INET;
        sin->sin_port = htons(req.port);
        std::memcpy(&sin->sin_addr, req.addr_bytes.data(), 4);
        len = static_cast<socklen_t>(sizeof(struct sockaddr_in));
        return true;
    }
    if (req.family == AddressFamily::IPv6) {
        auto* sin6 = reinterpret_cast<struct sockaddr_in6*>(&ss);
        sin6->sin6_family = AF_INET6;
        sin6->sin6_port = htons(req.port);
        std::memcpy(&sin6->sin6_addr, req.addr_bytes.data(), 16);
        len = static_cast<socklen_t>(sizeof(struct sockaddr_in6));
        return true;
    }
    return false;
}

void copy_cstr_bounded(char* dst, std::size_t cap, std::string_view src) noexcept {
    if (cap == 0) {
        return;
    }
    const std::size_t n = std::min(cap - 1, src.size());
    if (n > 0) {
        std::memcpy(dst, src.data(), n);
    }
    dst[n] = '\0';
}

}  // namespace

bool is_loopback_address(AddressFamily family,
                         const std::array<uint8_t, 16>& addr_bytes) noexcept {
    if (family == AddressFamily::IPv4) {
        return addr_bytes[0] == 127u;
    }
    if (family == AddressFamily::IPv6) {
        if (is_v4_mapped_v6(addr_bytes)) {
            return addr_bytes[12] == 127u;
        }
        for (std::size_t i = 0; i < 15; ++i) {
            if (addr_bytes[i] != 0u) {
                return false;
            }
        }
        return addr_bytes[15] == 1u;
    }
    return false;
}

bool is_unspecified_address(AddressFamily family,
                            const std::array<uint8_t, 16>& addr_bytes) noexcept {
    if (family == AddressFamily::IPv4) {
        return addr_bytes[0] == 0u && addr_bytes[1] == 0u &&
               addr_bytes[2] == 0u && addr_bytes[3] == 0u;
    }
    if (family == AddressFamily::IPv6) {
        if (is_v4_mapped_v6(addr_bytes)) {
            return addr_bytes[12] == 0u && addr_bytes[13] == 0u &&
                   addr_bytes[14] == 0u && addr_bytes[15] == 0u;
        }
        for (std::size_t i = 0; i < 16; ++i) {
            if (addr_bytes[i] != 0u) {
                return false;
            }
        }
        return true;
    }
    return false;
}

SteerPolicyBridge::~SteerPolicyBridge() {
    uninstall_in_process();
}

void SteerPolicyBridge::set_resolver(PolicyResolver resolver) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    resolver_ = std::move(resolver);
}

void SteerPolicyBridge::clear_resolver() {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    resolver_ = nullptr;
}

void SteerPolicyBridge::set_fallback_policy(SteerPolicy policy) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    fallback_policy_ = std::move(policy);
}

void SteerPolicyBridge::clear_fallback_policy() {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    fallback_policy_ = SteerPolicy{};
}

void SteerPolicyBridge::update_wan_bindings(std::vector<WanBindEntry> entries) {
    std::vector<ParsedWanBinding> parsed;
    parsed.reserve(entries.size());
    for (auto& e : entries) {
        ParsedWanBinding pb{};
        if (!e.ipv4_addr.empty()) {
            struct in_addr in {};
            if (::inet_pton(AF_INET, e.ipv4_addr.c_str(), &in) == 1) {
                pb.has_v4 = true;
                std::memcpy(pb.v4_bytes.data(), &in, 4);
            }
        }
        if (!e.ipv6_addr.empty()) {
            struct in6_addr in6 {};
            if (::inet_pton(AF_INET6, e.ipv6_addr.c_str(), &in6) == 1) {
                pb.has_v6 = true;
                std::memcpy(pb.v6_bytes.data(), &in6, 16);
            }
        }
        pb.entry = std::move(e);
        parsed.push_back(std::move(pb));
    }

    std::unique_lock<std::shared_mutex> lock(mutex_);
    wan_bindings_ = std::move(parsed);
}

void SteerPolicyBridge::set_mode(SteerMode mode) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    mode_ = mode;
}

SteerMode SteerPolicyBridge::mode() const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    return mode_;
}

void SteerPolicyBridge::set_allow_unpriv_fallback(bool allow) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    allow_unpriv_fallback_ = allow;
}

bool SteerPolicyBridge::allow_unpriv_fallback() const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    return allow_unpriv_fallback_;
}

void SteerPolicyBridge::set_deny_when_no_eligible(bool deny) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    deny_when_no_eligible_ = deny;
}

bool SteerPolicyBridge::deny_when_no_eligible() const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    return deny_when_no_eligible_;
}

void SteerPolicyBridge::set_default_deny_errno(int err_no) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    default_deny_errno_ = (err_no != 0) ? err_no : ENETUNREACH;
}

int SteerPolicyBridge::default_deny_errno() const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    return default_deny_errno_;
}

std::string SteerPolicyBridge::lookup_bind_ip_locked(std::string_view ifname,
                                                     AddressFamily family) const {
    for (const auto& b : wan_bindings_) {
        if (b.entry.ifname == ifname) {
            if (family == AddressFamily::IPv4 && b.has_v4) {
                return b.entry.ipv4_addr;
            }
            if (family == AddressFamily::IPv6 && b.has_v6) {
                return b.entry.ipv6_addr;
            }
            if (family == AddressFamily::Any) {
                if (b.has_v4) {
                    return b.entry.ipv4_addr;
                }
                if (b.has_v6) {
                    return b.entry.ipv6_addr;
                }
            }
        }
    }
    return {};
}

BridgeDecision SteerPolicyBridge::evaluate(const SteerRequest& req_in) const {
    SteerRequest req = req_in;
    if (req.hook == HookKind::Close || req.hook == HookKind::RedirectRegister) {
        if (req.addr_str.empty() && req.family != AddressFamily::Any) {
            req.addr_str = format_bytes(req.family, req.addr_bytes);
        }
        PolicyResolver resolver_copy;
        {
            std::shared_lock<std::shared_mutex> lock(mutex_);
            resolver_copy = resolver_;
        }
        if (resolver_copy) {
            (void)resolver_copy(req);
        }
        return BridgeDecision{.allow = true, .bypass = true};
    }

    if (req.family == AddressFamily::Any) {
        return BridgeDecision{.allow = true, .bypass = true};
    }

    if (!req.addr_str.empty()) {
        bool all_zero = true;
        for (const auto b : req.addr_bytes) {
            if (b != 0u) {
                all_zero = false;
                break;
            }
        }
        if (all_zero) {
            if (req.family == AddressFamily::IPv4) {
                struct in_addr in {};
                if (::inet_pton(AF_INET, req.addr_str.c_str(), &in) == 1) {
                    std::memcpy(req.addr_bytes.data(), &in, 4);
                }
            } else if (req.family == AddressFamily::IPv6) {
                struct in6_addr in6 {};
                if (::inet_pton(AF_INET6, req.addr_str.c_str(), &in6) == 1) {
                    std::memcpy(req.addr_bytes.data(), &in6, 16);
                }
            }
        }
    }

    if (is_loopback_address(req.family, req.addr_bytes) ||
        is_unspecified_address(req.family, req.addr_bytes)) {
        return BridgeDecision{.allow = true, .bypass = true};
    }

    if (req.hook == HookKind::Bind) {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        for (const auto& b : wan_bindings_) {
            if (req.family == AddressFamily::IPv4 && b.has_v4 &&
                std::memcmp(req.addr_bytes.data(), b.v4_bytes.data(), 4) == 0) {
                return BridgeDecision{
                    .allow = true,
                    .bypass = false,
                    .mark = b.entry.fwmark,
                    .bind_ip = {},
                    .ifname = b.entry.ifname,
                };
            }
            if (req.family == AddressFamily::IPv6 && b.has_v6 &&
                std::memcmp(req.addr_bytes.data(), b.v6_bytes.data(), 16) == 0) {
                return BridgeDecision{
                    .allow = true,
                    .bypass = false,
                    .mark = b.entry.fwmark,
                    .bind_ip = {},
                    .ifname = b.entry.ifname,
                };
            }
        }
        if (!fallback_policy_.empty()) {
            struct sockaddr_storage ss {};
            socklen_t slen = 0;
            if (build_sockaddr_from_request(req, ss, slen)) {
                const auto matched =
                    fallback_policy_.match(reinterpret_cast<const struct sockaddr*>(&ss),
                                           slen,
                                           HookKind::Bind);
                if (matched) {
                    return BridgeDecision{
                        .allow = true,
                        .bypass = false,
                        .mark = matched->mark,
                        .bind_ip = {},
                        .ifname = matched->iface,
                    };
                }
            }
        }
        return BridgeDecision{.allow = true, .bypass = true};
    }

    // HookKind::Connect
    PolicyResolver resolver_copy;
    SteerPolicy fallback_copy;
    bool deny_no_eligible = true;
    int deny_err = ENETUNREACH;
    {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        resolver_copy = resolver_;
        fallback_copy = fallback_policy_;
        deny_no_eligible = deny_when_no_eligible_;
        deny_err = default_deny_errno_;
    }

    if (resolver_copy) {
        auto resolved = resolver_copy(req);
        if (resolved.has_value()) {
            if (resolved->allow && !resolved->bypass && resolved->bind_ip.empty() &&
                !resolved->ifname.empty()) {
                std::shared_lock<std::shared_mutex> lock(mutex_);
                resolved->bind_ip = lookup_bind_ip_locked(resolved->ifname, req.family);
            }
            return *resolved;
        }
        if (deny_no_eligible) {
            return BridgeDecision{
                .allow = false,
                .bypass = false,
                .deny_errno = deny_err,
            };
        }
        return BridgeDecision{.allow = true, .bypass = true};
    }

    if (!fallback_copy.empty()) {
        struct sockaddr_storage ss {};
        socklen_t slen = 0;
        if (build_sockaddr_from_request(req, ss, slen)) {
            const auto matched =
                fallback_copy.match(reinterpret_cast<const struct sockaddr*>(&ss),
                                    slen,
                                    HookKind::Connect);
            if (matched) {
                std::shared_lock<std::shared_mutex> lock(mutex_);
                return BridgeDecision{
                    .allow = true,
                    .bypass = false,
                    .mark = matched->mark,
                    .bind_ip = lookup_bind_ip_locked(matched->iface, req.family),
                    .ifname = matched->iface,
                };
            }
        }
    }

    if (deny_no_eligible) {
        return BridgeDecision{
            .allow = false,
            .bypass = false,
            .deny_errno = deny_err,
        };
    }
    return BridgeDecision{.allow = true, .bypass = true};
}

BridgeDecision SteerPolicyBridge::evaluate(const struct sockaddr* addr,
                                           socklen_t addrlen,
                                           HookKind hook,
                                           SteerProtocol protocol,
                                           uint64_t sockfd_key) const {
    SteerRequest req{};
    if (!parse_sockaddr_to_request(addr, addrlen, hook, protocol, sockfd_key, req)) {
        return BridgeDecision{.allow = true, .bypass = true};
    }
    return evaluate(req);
}

void SteerPolicyBridge::c_bridge_trampoline(void* user_data,
                                            const JumpUpSteerCRequest* creq,
                                            JumpUpSteerCDecision* out) noexcept {
    if (out == nullptr) {
        return;
    }
    std::memset(out, 0, sizeof(*out));
    out->allow = 1;
    out->bypass = 1;
    out->deny_errno = ENETUNREACH;

    if (user_data == nullptr || creq == nullptr) {
        return;
    }

    const auto* self = static_cast<const SteerPolicyBridge*>(user_data);

    SteerRequest req{};
    if (creq->hook == 3u) {
        req.hook = HookKind::RedirectRegister;
    } else if (creq->hook == 2u) {
        req.hook = HookKind::Close;
    } else if (creq->hook == 1u) {
        req.hook = HookKind::Bind;
    } else {
        req.hook = HookKind::Connect;
    }
    if (creq->family == 1u) {
        req.family = AddressFamily::IPv4;
    } else if (creq->family == 2u) {
        req.family = AddressFamily::IPv6;
    } else {
        req.family = AddressFamily::Any;
    }
    switch (creq->protocol) {
        case 1u:
            req.protocol = SteerProtocol::Tcp;
            break;
        case 2u:
            req.protocol = SteerProtocol::Udp;
            break;
        case 3u:
            req.protocol = SteerProtocol::Mptcp;
            break;
        default:
            req.protocol = SteerProtocol::Unknown;
            break;
    }
    req.port = creq->port;
    req.local_bound_port = creq->local_bound_port;
    std::memcpy(req.addr_bytes.data(), creq->addr_bytes, 16);
    req.addr_str = format_bytes(req.family, req.addr_bytes);
    req.sockfd_key = creq->sockfd_key;

    BridgeDecision dec{};
    SteerMode cur_mode = SteerMode::Both;
    bool allow_fallback = false;
    try {
        dec = self->evaluate(req);
        cur_mode = self->mode();
        allow_fallback = self->allow_unpriv_fallback();
    } catch (...) {
        out->allow = 0;
        out->bypass = 0;
        out->deny_errno = ENETUNREACH;
        return;
    }

    out->allow = dec.allow ? 1u : 0u;
    out->bypass = dec.bypass ? 1u : 0u;
    switch (cur_mode) {
        case SteerMode::Mark:
            out->mode = 0u;
            break;
        case SteerMode::Bind:
            out->mode = 1u;
            break;
        case SteerMode::Both:
            out->mode = 2u;
            break;
    }
    out->allow_unpriv_fallback = allow_fallback ? 1u : 0u;
    out->mark = dec.mark;
    out->deny_errno = (dec.deny_errno != 0) ? dec.deny_errno : ENETUNREACH;
    copy_cstr_bounded(out->iface, sizeof(out->iface), dec.ifname);
    copy_cstr_bounded(out->bind_ip, sizeof(out->bind_ip), dec.bind_ip);
    out->redirect = dec.redirect ? 1u : 0u;
    out->redirect_port = dec.redirect_port;
}

bool SteerPolicyBridge::install_in_process() {
    using SetFn = void (*)(JumpUpSteerCallbackFn, void*) noexcept;
    void* sym = ::dlsym(RTLD_DEFAULT, "jumpup_steer_bridge_set_callback");
    if (sym == nullptr) {
        return false;
    }
    auto set_fn = reinterpret_cast<SetFn>(sym);
    set_fn(&SteerPolicyBridge::c_bridge_trampoline, this);
    installed_.store(true, std::memory_order_release);
    return true;
}

void SteerPolicyBridge::uninstall_in_process() {
    if (!installed_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    using ClearFn = void (*)() noexcept;
    void* sym = ::dlsym(RTLD_DEFAULT, "jumpup_steer_bridge_clear_callback");
    if (sym != nullptr) {
        auto clear_fn = reinterpret_cast<ClearFn>(sym);
        clear_fn();
    }
}

bool SteerPolicyBridge::is_installed_in_process() const noexcept {
    return installed_.load(std::memory_order_acquire);
}

}  // namespace jumpup::steer
