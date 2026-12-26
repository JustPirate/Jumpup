#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/nethelper/protocol.hpp"
#include "jumpup/platform/interfaces.hpp"
#include "jumpup/platform/types.hpp"
#include "jumpup/route/types.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <vector>

namespace jumpup::nethelper {

class NethelperClient {
public:
    ~NethelperClient();

    NethelperClient(const NethelperClient&) = delete;
    NethelperClient& operator=(const NethelperClient&) = delete;

    [[nodiscard]] static common::Result<std::shared_ptr<NethelperClient>>
    connect_unix(const std::filesystem::path& socket_path = kDefaultSocketPath,
                 std::chrono::milliseconds rpc_timeout = kDefaultRpcTimeout);

    [[nodiscard]] static common::Result<std::shared_ptr<NethelperClient>>
    spawn_stdio(const std::vector<std::string>& argv,
                std::chrono::milliseconds rpc_timeout = kDefaultRpcTimeout);

    [[nodiscard]] static common::Result<std::shared_ptr<NethelperClient>>
    from_fds(int read_fd,
             int write_fd,
             bool is_socket,
             std::chrono::milliseconds rpc_timeout = kDefaultRpcTimeout);

    [[nodiscard]] common::Result<PingResult> ping(
        std::optional<std::chrono::milliseconds> timeout_override = std::nullopt);

    [[nodiscard]] common::Result<ApplyWanRouteResult> apply_wan_route(
        const platform::WanRouteSpec& spec);

    [[nodiscard]] common::Result<void> remove_wan_route(
        std::string_view ifname,
        uint32_t ifindex = 0);

    [[nodiscard]] common::Result<route::AntileakPolicy> sync_antileak(
        const platform::AntileakPolicy& policy);

    [[nodiscard]] common::Result<void> teardown();

    [[nodiscard]] common::Result<route::RouteSystemStatus> status();

    [[nodiscard]] common::Result<void> sync_mptcp_fwmark_rule(
        uint32_t fwmark,
        uint32_t table_id,
        uint32_t priority,
        bool ipv4,
        bool ipv6);

    [[nodiscard]] common::Result<void> remove_mptcp_fwmark_rule(
        uint32_t fwmark,
        uint32_t priority);

    [[nodiscard]] common::Result<void> sync_mptcp_endpoints(
        const std::vector<MptcpEndpointItem>& endpoints,
        uint8_t max_subflows);

    [[nodiscard]] common::Result<void> flush_mptcp_endpoints();

    void close() noexcept;

    [[nodiscard]] bool is_connected() const noexcept;

private:
    NethelperClient(int read_fd,
                    int write_fd,
                    bool is_socket,
                    pid_t child_pid,
                    std::chrono::milliseconds rpc_timeout) noexcept;

    common::Result<ResponseMessage> call_rpc(
        Operation op,
        RequestParams params,
        std::optional<std::chrono::milliseconds> timeout_override = std::nullopt);

    void close_locked() noexcept;

    mutable std::mutex mu_{};
    int read_fd_ = -1;
    int write_fd_ = -1;
    bool is_socket_ = true;
    pid_t child_pid_ = -1;
    std::chrono::milliseconds rpc_timeout_;
    uint64_t next_id_ = 1;
    std::string rx_buf_{};
};

[[nodiscard]] common::Result<std::unique_ptr<platform::IRouteController>>
create_nethelper_route_controller(std::shared_ptr<NethelperClient> client);

[[nodiscard]] common::Result<std::unique_ptr<platform::IAntiLeakController>>
create_nethelper_antileak_controller(std::shared_ptr<NethelperClient> client);

// Locate jumpup-nethelper preferring JUMPUP_NETHELPER_INSTALL_PATH (for Polkit
// policy path matching), then sibling of daemon_executable_path, then PATH.
// When prefer_sibling is true (for elevated direct --stdio execution), checks
// sibling and relative prefix paths before system install paths.
[[nodiscard]] std::optional<std::filesystem::path> find_nethelper_binary(
    const std::filesystem::path& daemon_executable_path = {},
    bool prefer_sibling = false);

[[nodiscard]] std::optional<std::filesystem::path> find_pkexec_binary();

}  // namespace jumpup::nethelper
