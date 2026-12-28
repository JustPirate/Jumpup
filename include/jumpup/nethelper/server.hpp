#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/nethelper/protocol.hpp"
#include "jumpup/platform/types.hpp"
#include "jumpup/route/types.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace jumpup::nethelper {

class INethelperBackend {
public:
    virtual ~INethelperBackend() = default;

    [[nodiscard]] virtual bool has_cap_net_admin() const noexcept = 0;

    [[nodiscard]] virtual common::Result<ApplyWanRouteResult> apply_wan_route(
        const platform::WanRouteSpec& spec) = 0;

    [[nodiscard]] virtual common::Result<void> remove_wan_route(
        const RemoveWanRouteRequest& req) = 0;

    [[nodiscard]] virtual common::Result<route::AntileakPolicy> sync_antileak(
        const platform::AntileakPolicy& policy) = 0;

    [[nodiscard]] virtual common::Result<void> teardown() = 0;

    [[nodiscard]] virtual common::Result<route::RouteSystemStatus> status() = 0;

    [[nodiscard]] virtual common::Result<void> mptcp_sync_fwmark_rule(
        const MptcpFwmarkRuleSpec& spec) = 0;

    [[nodiscard]] virtual common::Result<void> mptcp_remove_fwmark_rule(
        const MptcpRemoveFwmarkRuleSpec& spec) = 0;

    [[nodiscard]] virtual common::Result<void> mptcp_sync_endpoints(
        const MptcpEndpointSyncSpec& spec) = 0;

    [[nodiscard]] virtual common::Result<void> mptcp_flush_endpoints() = 0;
};

struct GroupLookupResult {
    bool group_exists = false;
    uint32_t group_gid = 0;
    bool user_in_group = false;  // passwd primary GID or supplementary membership
};

using PeerGroupLookupFn = std::function<GroupLookupResult(
    std::string_view group_name,
    uint32_t peer_uid,
    std::optional<uint32_t> peer_gid)>;

struct NethelperServerOptions {
    enum class Mode : uint8_t {
        UnixSocket = 0,
        AdoptedSocket,
        Stdio
    };

    Mode mode = Mode::UnixSocket;
    std::filesystem::path socket_path = kDefaultSocketPath;
    int adopted_listen_fd = -1;
    int stdio_read_fd = -1;
    int stdio_write_fd = -1;
    bool unlink_socket_on_exit = true;
    bool enforce_peer_uid_policy = true;
    std::vector<uint32_t> allowed_uids{};
    std::string allowed_group = kDefaultSocketGroup;
    bool require_socket_group_chown = false;
    PeerGroupLookupFn group_lookup_fn{};
    std::optional<uint32_t> stdio_peer_uid{};
    uint32_t idle_exit_sec = 0;
    uint32_t partial_line_timeout_ms = 5000;
    uint32_t socket_mode = kDefaultSocketMode;
};

class NethelperServer {
public:
    static constexpr std::size_t kMaxClients = 8u;

    NethelperServer(std::shared_ptr<INethelperBackend> backend,
                    NethelperServerOptions options = {});
    ~NethelperServer();

    NethelperServer(const NethelperServer&) = delete;
    NethelperServer& operator=(const NethelperServer&) = delete;

    // Binds/adopts socket or configures stdio transport and wake pipe.
    // Fails synchronously with EADDRINUSE / EEXIST / EINVAL if setup fails.
    [[nodiscard]] common::Result<void> prepare();

    // Runs the non-blocking poll() event loop on the calling thread.
    // Calls prepare() if not already prepared. Returns 0 on clean exit.
    [[nodiscard]] int run();

    // Convenience for tests: calls prepare() synchronously and spawns loop thread.
    [[nodiscard]] common::Result<void> start();

    // Async-signal-safe / thread-safe stop wake.
    void request_stop() noexcept;

    // Requests stop, joins worker thread (if started), and releases FDs.
    void stop();

    [[nodiscard]] bool is_running() const noexcept {
        return running_.load(std::memory_order_acquire);
    }

    [[nodiscard]] const std::filesystem::path& socket_path() const noexcept {
        return options_.socket_path;
    }

    [[nodiscard]] int listen_fd() const noexcept { return listen_fd_; }

    // Peer authorization predicates (public for direct unit verification).
    [[nodiscard]] bool is_peer_authorized(
        uint32_t uid,
        std::optional<uint32_t> gid,
        bool is_socket = true) const noexcept;
    [[nodiscard]] bool is_peer_uid_authorized(uint32_t uid) const noexcept;

private:
    struct Impl;
    struct ClientConn;

    common::Result<void> prepare_unix_socket();
    common::Result<void> prepare_adopted_socket();
    common::Result<void> prepare_stdio();
    common::Result<void> create_wake_pipe();

    void run_loop();
    void accept_pending_clients();
    void handle_client_io(ClientConn& conn, short revents);
    void flush_client_tx(ClientConn& conn);
    ResponseMessage dispatch_request(ClientConn& conn,
                                     const RequestMessage& req,
                                     bool& close_after_flush);
    void close_client_at(std::size_t idx);
    void cleanup_resources() noexcept;

    std::shared_ptr<INethelperBackend> backend_;
    NethelperServerOptions options_;

    bool prepared_ = false;
    bool we_bound_socket_ = false;
    int listen_fd_ = -1;
    int wake_read_fd_ = -1;
    std::atomic<int> wake_write_fd_{-1};

    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> running_{false};
    std::thread worker_{};

    uint64_t next_conn_id_ = 1;
    uint64_t active_owner_id_ = 0;
    bool dirty_ = false;
    std::vector<std::unique_ptr<ClientConn>> clients_{};
};

}  // namespace jumpup::nethelper
