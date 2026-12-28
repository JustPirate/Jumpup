#include "jumpup/nethelper/client.hpp"
#include "jumpup/nethelper/protocol.hpp"
#include "jumpup/nethelper/server.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <grp.h>
#include <memory>
#include <mutex>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

using namespace jumpup;
using namespace jumpup::nethelper;

struct ScopedTempDir {
    std::filesystem::path path;
    explicit ScopedTempDir(const std::string& tag) {
        const auto pid = static_cast<unsigned long>(::getpid());
        path = std::filesystem::temp_directory_path() /
               ("jumpup_nh_test_" + tag + "_" + std::to_string(pid));
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }
    ~ScopedTempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    ScopedTempDir(const ScopedTempDir&) = delete;
    ScopedTempDir& operator=(const ScopedTempDir&) = delete;
};

class MockNethelperBackend final : public INethelperBackend {
public:
    bool cap_net_admin = true;
    std::mutex mu{};
    int apply_count = 0;
    int remove_count = 0;
    int sync_antileak_count = 0;
    int teardown_count = 0;
    int status_count = 0;
    int mptcp_sync_rule_count = 0;
    int mptcp_remove_rule_count = 0;
    int mptcp_sync_ep_count = 0;
    int mptcp_flush_ep_count = 0;

    std::optional<platform::WanRouteSpec> last_wan_spec{};
    std::optional<RemoveWanRouteRequest> last_remove_req{};
    std::optional<platform::AntileakPolicy> last_antileak{};
    std::optional<MptcpFwmarkRuleSpec> last_mptcp_rule{};
    std::optional<MptcpRemoveFwmarkRuleSpec> last_mptcp_rm_rule{};
    std::optional<MptcpEndpointSyncSpec> last_mptcp_eps{};
    std::optional<common::Error> inject_mptcp_flush_error{};
    std::optional<common::Error> inject_teardown_error{};

    bool has_cap_net_admin() const noexcept override { return cap_net_admin; }

    common::Result<ApplyWanRouteResult> apply_wan_route(
        const platform::WanRouteSpec& spec) override {
        std::lock_guard<std::mutex> lock(mu);
        ++apply_count;
        last_wan_spec = spec;
        ApplyWanRouteResult out{};
        out.route_status.native_id = spec.native_id;
        out.route_status.ifindex = spec.ifindex != 0u ? spec.ifindex : 7u;
        out.route_status.active = true;
        out.route_status.link_up = true;
        out.route_status.fwmark = spec.fwmark.value_or(0x1007u);
        out.route_status.table_id = spec.table_id.value_or(1007u);
        out.route_status.rp_filter = 2;
        out.route_status.ipv4_rules = spec.ipv4_cidr.has_value() ? 2u : 0u;
        out.route_status.ipv4_routes = spec.ipv4_cidr.has_value() ? 2u : 0u;
        out.warnings.push_back("mock-warning");
        return common::Result<ApplyWanRouteResult>::ok(std::move(out));
    }

    common::Result<void> remove_wan_route(
        const RemoveWanRouteRequest& req) override {
        std::lock_guard<std::mutex> lock(mu);
        ++remove_count;
        last_remove_req = req;
        return common::Result<void>::ok();
    }

    common::Result<route::AntileakPolicy> sync_antileak(
        const platform::AntileakPolicy& policy) override {
        std::lock_guard<std::mutex> lock(mu);
        ++sync_antileak_count;
        last_antileak = policy;
        route::AntileakPolicy res{};
        res.uid = policy.uid;
        res.strict_unmarked = policy.strict_unmarked;
        res.block_dns_leaks = policy.block_dns_leaks;
        for (const auto& w : policy.allowed_wans) {
            res.allowed_bindings.push_back(
                route::AllowedBinding{w.fwmark != 0u ? w.fwmark : 0x1007u,
                                      w.native_id});
        }
        res.denied_ifaces = policy.denied_native_ids;
        return common::Result<route::AntileakPolicy>::ok(std::move(res));
    }

    common::Result<void> teardown() override {
        std::lock_guard<std::mutex> lock(mu);
        ++teardown_count;
        if (inject_teardown_error.has_value()) {
            return common::Result<void>::err(*inject_teardown_error);
        }
        return common::Result<void>::ok();
    }

    common::Result<route::RouteSystemStatus> status() override {
        std::lock_guard<std::mutex> lock(mu);
        ++status_count;
        route::RouteSystemStatus st{};
        st.all_rp_filter = 2;
        st.antileak_active = true;
        route::InterfaceRouteStatus ifs{};
        ifs.ifname = "wan0";
        ifs.ifindex = 7;
        ifs.link_up = true;
        ifs.table_id = 1007;
        ifs.fwmark = 0x1007;
        ifs.rp_filter = 2;
        ifs.ipv4_rules = 2;
        ifs.ipv4_routes = 2;
        st.interfaces.push_back(ifs);
        return common::Result<route::RouteSystemStatus>::ok(std::move(st));
    }

    common::Result<void> mptcp_sync_fwmark_rule(
        const MptcpFwmarkRuleSpec& spec) override {
        std::lock_guard<std::mutex> lock(mu);
        ++mptcp_sync_rule_count;
        last_mptcp_rule = spec;
        return common::Result<void>::ok();
    }

    common::Result<void> mptcp_remove_fwmark_rule(
        const MptcpRemoveFwmarkRuleSpec& spec) override {
        std::lock_guard<std::mutex> lock(mu);
        ++mptcp_remove_rule_count;
        last_mptcp_rm_rule = spec;
        return common::Result<void>::ok();
    }

    common::Result<void> mptcp_sync_endpoints(
        const MptcpEndpointSyncSpec& spec) override {
        std::lock_guard<std::mutex> lock(mu);
        ++mptcp_sync_ep_count;
        last_mptcp_eps = spec;
        return common::Result<void>::ok();
    }

    common::Result<void> mptcp_flush_endpoints() override {
        std::lock_guard<std::mutex> lock(mu);
        ++mptcp_flush_ep_count;
        if (inject_mptcp_flush_error.has_value()) {
            return common::Result<void>::err(*inject_mptcp_flush_error);
        }
        return common::Result<void>::ok();
    }
};

platform::WanRouteSpec sample_wan_spec() {
    platform::WanRouteSpec spec{};
    spec.native_id = "wan0";
    spec.display_name = "WAN 0";
    spec.ifindex = 7;
    spec.ipv4_cidr = platform::IpPrefix{"192.0.2.10", 24};
    spec.gateway_v4 = "192.0.2.1";
    spec.fwmark = 0x1007u;
    spec.table_id = 1007u;
    spec.priority = 10000u;
    spec.preserve_fwmarks = {0x2000u};
    return spec;
}

int connect_raw_unix(const std::filesystem::path& sock_path) {
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return -1;
    }
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    const std::string p = sock_path.string();
    std::memcpy(addr.sun_path, p.data(), p.size());
    if (::connect(fd, reinterpret_cast<const struct sockaddr*>(&addr),
                  sizeof(addr)) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

TEST(NethelperProtocolTest, JsonDepthAndBoundsAndNulRejection) {
    // Exactly 32 nested arrays must succeed; 33 must fail.
    std::string depth32 = std::string(32, '[') + "1" + std::string(32, ']');
    EXPECT_TRUE(parse_json(depth32, kMaxJsonDepth).has_value());

    std::string depth33 = std::string(33, '[') + "1" + std::string(33, ']');
    const auto d33_res = parse_json(depth33, kMaxJsonDepth);
    EXPECT_FALSE(d33_res.has_value());
    EXPECT_EQ(d33_res.error().err_no, EINVAL);

    // Embedded NUL byte must be rejected.
    std::string with_nul = "{\"id\":1,\"op\":\"ping\"}";
    with_nul.insert(5, 1, '\0');
    const auto nul_res = parse_request_line(with_nul);
    EXPECT_FALSE(nul_res.has_value());
    EXPECT_EQ(nul_res.error().err_no, EINVAL);

    // Line > 65536 bytes must return EMSGSIZE.
    std::string oversized(kMaxMessageBytes + 10u, ' ');
    oversized[0] = '{';
    oversized.back() = '}';
    const auto big_res = parse_request_line(oversized);
    EXPECT_FALSE(big_res.has_value());
    EXPECT_EQ(big_res.error().err_no, EMSGSIZE);

    // Malformed RFC 8259 JSON edge cases.
    EXPECT_FALSE(parse_json("{\"a\":01}").has_value());
    EXPECT_FALSE(parse_json("{\"a\":1,}").has_value());
    EXPECT_FALSE(parse_json("{\"a\":\"\\uD800\"}").has_value());
    EXPECT_FALSE(parse_json("{\"a\":\"x\ny\"}").has_value());
    EXPECT_FALSE(parse_json("{} trailing").has_value());
}

TEST(NethelperProtocolTest, StrictInputValidationRejectsInvalidPayloads) {
    // apply_wan_route checks
    {
        auto s = sample_wan_spec();
        s.native_id = "lo";
        EXPECT_FALSE(validate_wan_route_spec(s).has_value());
    }
    {
        auto s = sample_wan_spec();
        s.native_id = "wan0;id";
        EXPECT_FALSE(validate_wan_route_spec(s).has_value());
    }
    {
        auto s = sample_wan_spec();
        s.ipv4_cidr.reset();
        s.gateway_v4.reset();
        EXPECT_FALSE(validate_wan_route_spec(s).has_value());
    }
    {
        auto s = sample_wan_spec();
        s.table_id = 254u;
        EXPECT_FALSE(validate_wan_route_spec(s).has_value());
    }
    {
        auto s = sample_wan_spec();
        s.fwmark = 0u;
        EXPECT_FALSE(validate_wan_route_spec(s).has_value());
    }
    {
        auto s = sample_wan_spec();
        s.priority = 32766u;
        const auto res = validate_wan_route_spec(s);
        EXPECT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, ERANGE);
    }
    {
        auto s = sample_wan_spec();
        s.preserve_fwmarks.assign(33u, 0x2000u);
        EXPECT_FALSE(validate_wan_route_spec(s).has_value());
    }

    // remove_wan_route checks
    EXPECT_FALSE(validate_remove_wan_route_request({"", 0u}).has_value());
    EXPECT_FALSE(validate_remove_wan_route_request({"lo", 0u}).has_value());
    EXPECT_TRUE(validate_remove_wan_route_request({"wan0", 0u}).has_value());
    EXPECT_TRUE(validate_remove_wan_route_request({"", 3u}).has_value());

    // sync_antileak checks
    {
        platform::AntileakPolicy p{};
        for (int i = 0; i < 65; ++i) {
            platform::AllowedWanBinding w{};
            w.native_id = "wan" + std::to_string(i);
            p.allowed_wans.push_back(w);
        }
        EXPECT_FALSE(validate_antileak_policy(p).has_value());
    }
    {
        platform::AntileakPolicy p{};
        p.denied_native_ids.push_back("lo");
        EXPECT_FALSE(validate_antileak_policy(p).has_value());
    }
    {
        platform::AntileakPolicy p{};
        platform::AllowedWanBinding eb{};
        eb.native_id = "wan0";
        eb.fwmark = 0u;
        p.extra_bindings.push_back(eb);
        EXPECT_FALSE(validate_antileak_policy(p).has_value());
    }

    // MPTCP validation checks
    EXPECT_FALSE(validate_mptcp_fwmark_rule_spec({0u, 1007u, 20000u, true, false})
                     .has_value());
    EXPECT_FALSE(validate_mptcp_fwmark_rule_spec({0x2000u, 254u, 20000u, true, false})
                     .has_value());
    EXPECT_FALSE(validate_mptcp_fwmark_rule_spec({0x2000u, 1007u, 32766u, true, false})
                     .has_value());
    EXPECT_FALSE(validate_mptcp_fwmark_rule_spec({0x2000u, 1007u, 20000u, false, false})
                     .has_value());
    EXPECT_TRUE(validate_mptcp_fwmark_rule_spec({0x2000u, 1007u, 20000u, true, true})
                    .has_value());

    {
        MptcpEndpointSyncSpec eps{};
        eps.max_subflows = 33;
        EXPECT_FALSE(validate_mptcp_endpoint_sync_spec(eps).has_value());
    }
    {
        MptcpEndpointSyncSpec eps{};
        eps.max_subflows = 4;
        eps.endpoints.push_back({"wan0", "192.0.2.10", true, 1, 1007});
        EXPECT_FALSE(validate_mptcp_endpoint_sync_spec(eps).has_value());
    }

    // Unsupported operation on wire
    const auto bad_op =
        parse_request_line(R"({"id":1,"op":"shell_exec","params":{}})");
    EXPECT_FALSE(bad_op.has_value());
    EXPECT_EQ(bad_op.error().err_no, ENOSYS);

    // Out-of-range error.errno in response must return ERANGE
    const auto err_overflow = parse_response_line(
        R"({"id":1,"ok":false,"error":{"errno":2147483648,"message":"overflow"}})");
    EXPECT_FALSE(err_overflow.has_value());
    EXPECT_EQ(err_overflow.error().err_no, ERANGE);

    const auto err_underflow = parse_response_line(
        R"({"id":1,"ok":false,"error":{"errno":-2147483649,"message":"underflow"}})");
    EXPECT_FALSE(err_underflow.has_value());
    EXPECT_EQ(err_underflow.error().err_no, ERANGE);

    const auto err_ok = parse_response_line(
        R"({"id":1,"ok":false,"error":{"errno":1,"message":"perm"}})");
    ASSERT_TRUE(err_ok.has_value());
    EXPECT_FALSE(err_ok.value().ok);
    EXPECT_EQ(err_ok.value().error.err_no, 1);
}

TEST(NethelperServerClientTest, RoundtripRoutesAntileakAndMptcp) {
    ScopedTempDir tmp("roundtrip");
    const auto sock_path = tmp.path / "nh.sock";

    auto backend = std::make_shared<MockNethelperBackend>();
    NethelperServerOptions opts{};
    opts.socket_path = sock_path;
    opts.enforce_peer_uid_policy = false;
    NethelperServer server(backend, opts);
    ASSERT_TRUE(server.start().has_value());

    auto client_res = NethelperClient::connect_unix(sock_path);
    ASSERT_TRUE(client_res.has_value()) << client_res.error().message;
    auto client = client_res.value();

    const auto ping_res = client->ping();
    ASSERT_TRUE(ping_res.has_value()) << ping_res.error().message;
    EXPECT_EQ(ping_res.value().protocol_version, kProtocolVersion);
    EXPECT_TRUE(ping_res.value().has_cap_net_admin);

    auto rc_res = create_nethelper_route_controller(client);
    ASSERT_TRUE(rc_res.has_value());
    auto& rc = *rc_res.value();

    std::vector<std::string> warnings;
    const auto up_res = rc.apply_wan_route(sample_wan_spec(), &warnings);
    ASSERT_TRUE(up_res.has_value()) << up_res.error().message;
    EXPECT_EQ(up_res.value().native_id, "wan0");
    EXPECT_EQ(up_res.value().fwmark, 0x1007u);
    ASSERT_EQ(warnings.size(), 1u);
    EXPECT_EQ(warnings[0], "mock-warning");

    const auto rstat = rc.status();
    ASSERT_TRUE(rstat.has_value()) << rstat.error().message;
    ASSERT_EQ(rstat.value().size(), 1u);
    EXPECT_EQ(rstat.value()[0].native_id, "wan0");

    auto ac_res = create_nethelper_antileak_controller(client);
    ASSERT_TRUE(ac_res.has_value());
    auto& ac = *ac_res.value();

    platform::AntileakPolicy al_pol{};
    platform::AllowedWanBinding wb{};
    wb.native_id = "wan0";
    wb.fwmark = 0x1007u;
    al_pol.allowed_wans.push_back(wb);
    al_pol.denied_native_ids.push_back("wan1");
    al_pol.strict_unmarked = true;  // Defensively clamped when unprivileged
    al_pol.block_dns_leaks = true;

    const auto al_res = ac.sync_antileak(al_pol);
    ASSERT_TRUE(al_res.has_value()) << al_res.error().message;
    EXPECT_TRUE(al_res.value().active);
    EXPECT_TRUE(al_res.value().policy.block_dns_leaks);
    if (backend->last_antileak.has_value()) {
        EXPECT_TRUE(backend->last_antileak->block_dns_leaks);
    }
    if (::geteuid() != 0) {
        EXPECT_FALSE(al_res.value().policy.strict_unmarked);
    }

    const auto astat = ac.status();
    ASSERT_TRUE(astat.has_value()) << astat.error().message;
    EXPECT_TRUE(astat.value().active);

    EXPECT_TRUE(ac.disable_interface("wan0").has_value());
    EXPECT_TRUE(rc.remove_wan_route("wan0", 0).has_value());

    EXPECT_TRUE(
        client->sync_mptcp_fwmark_rule(0x2000u, 1007u, 20000u, true, true)
            .has_value());
    EXPECT_TRUE(client
                    ->sync_mptcp_endpoints(
                        {MptcpEndpointItem{"wan0", "192.0.2.10", false, 1, 1007}},
                        4)
                    .has_value());
    EXPECT_TRUE(client->flush_mptcp_endpoints().has_value());
    EXPECT_TRUE(client->remove_mptcp_fwmark_rule(0x2000u, 20000u).has_value());

    EXPECT_TRUE(rc.teardown().has_value());
    client->close();
    server.stop();

    // Clean teardown before disconnect -> teardown_count == 1 (no redundant call)
    EXPECT_EQ(backend->teardown_count, 1);
    EXPECT_EQ(backend->apply_count, 1);
    EXPECT_EQ(backend->remove_count, 2);
    EXPECT_EQ(backend->sync_antileak_count, 1);
    EXPECT_EQ(backend->mptcp_sync_rule_count, 1);
    EXPECT_EQ(backend->mptcp_remove_rule_count, 1);
    EXPECT_EQ(backend->mptcp_sync_ep_count, 1);
    EXPECT_EQ(backend->mptcp_flush_ep_count, 1);
    EXPECT_FALSE(std::filesystem::exists(sock_path));
}

TEST(NethelperSecurityTest, RejectsStrictUnmarkedAndUidSpoofAndLowSystemUids) {
    auto backend = std::make_shared<MockNethelperBackend>();

    // Verify UID/group policy predicate directly (hermetic missing-group mock)
    {
        NethelperServerOptions pol_opts{};
        pol_opts.enforce_peer_uid_policy = true;
        pol_opts.allowed_uids = {420u};
        pol_opts.group_lookup_fn = [](std::string_view,
                                      uint32_t,
                                      std::optional<uint32_t>) {
            return GroupLookupResult{false, 0u, false};
        };
        NethelperServer srv(backend, pol_opts);
        EXPECT_TRUE(srv.is_peer_uid_authorized(0u));
        EXPECT_TRUE(srv.is_peer_uid_authorized(420u));
        EXPECT_FALSE(srv.is_peer_uid_authorized(1000u));
        EXPECT_TRUE(srv.is_peer_authorized(1000u, std::nullopt, false));
        EXPECT_FALSE(srv.is_peer_uid_authorized(1u));
        EXPECT_FALSE(srv.is_peer_uid_authorized(500u));
        EXPECT_FALSE(srv.is_peer_uid_authorized(999u));
    }

    // Reject UID < 1000 over stdio pipe transport with EPERM
    {
        int c2s[2]{-1, -1};
        int s2c[2]{-1, -1};
        ASSERT_EQ(::pipe2(c2s, O_CLOEXEC), 0);
        ASSERT_EQ(::pipe2(s2c, O_CLOEXEC), 0);

        NethelperServerOptions opts{};
        opts.mode = NethelperServerOptions::Mode::Stdio;
        opts.stdio_read_fd = c2s[0];
        opts.stdio_write_fd = s2c[1];
        opts.stdio_peer_uid = 500u;
        opts.enforce_peer_uid_policy = true;

        NethelperServer server(backend, opts);
        ASSERT_TRUE(server.start().has_value());

        auto client_res = NethelperClient::from_fds(s2c[0], c2s[1], false);
        ASSERT_TRUE(client_res.has_value());
        const auto ping_res = client_res.value()->ping();
        EXPECT_FALSE(ping_res.has_value());
        EXPECT_EQ(ping_res.error().err_no, EPERM);
        client_res.value()->close();
        server.stop();
    }

    // Reject strict_unmarked == true and uid != peer_uid for non-root peer_uid == 1000
    {
        int c2s[2]{-1, -1};
        int s2c[2]{-1, -1};
        ASSERT_EQ(::pipe2(c2s, O_CLOEXEC), 0);
        ASSERT_EQ(::pipe2(s2c, O_CLOEXEC), 0);

        NethelperServerOptions opts{};
        opts.mode = NethelperServerOptions::Mode::Stdio;
        opts.stdio_read_fd = c2s[0];
        opts.stdio_write_fd = s2c[1];
        opts.stdio_peer_uid = 1000u;
        opts.enforce_peer_uid_policy = true;

        NethelperServer server(backend, opts);
        ASSERT_TRUE(server.start().has_value());

        auto client_res = NethelperClient::from_fds(s2c[0], c2s[1], false);
        ASSERT_TRUE(client_res.has_value());
        auto client = client_res.value();

        platform::AntileakPolicy strict_pol{};
        strict_pol.strict_unmarked = true;
        const auto r1 = client->sync_antileak(strict_pol);
        EXPECT_FALSE(r1.has_value());
        EXPECT_EQ(r1.error().err_no, EPERM);

        platform::AntileakPolicy spoof_pol{};
        spoof_pol.uid = 2000u;
        const auto r2 = client->sync_antileak(spoof_pol);
        EXPECT_FALSE(r2.has_value());
        EXPECT_EQ(r2.error().err_no, EPERM);

        platform::AntileakPolicy own_pol{};
        own_pol.uid = 1000u;
        const auto r3 = client->sync_antileak(own_pol);
        EXPECT_TRUE(r3.has_value()) << r3.error().message;

        client->close();
        server.stop();
        EXPECT_EQ(backend->sync_antileak_count, 1);
    }

    // Reject ApplyWanRoute uid != peer_uid for non-root peer_uid == 1000,
    // while allowing uid == peer_uid or unset uid.
    {
        int c2s[2]{-1, -1};
        int s2c[2]{-1, -1};
        ASSERT_EQ(::pipe2(c2s, O_CLOEXEC), 0);
        ASSERT_EQ(::pipe2(s2c, O_CLOEXEC), 0);

        NethelperServerOptions opts{};
        opts.mode = NethelperServerOptions::Mode::Stdio;
        opts.stdio_read_fd = c2s[0];
        opts.stdio_write_fd = s2c[1];
        opts.stdio_peer_uid = 1000u;
        opts.enforce_peer_uid_policy = true;

        NethelperServer server(backend, opts);
        ASSERT_TRUE(server.start().has_value());

        auto client_res = NethelperClient::from_fds(s2c[0], c2s[1], false);
        ASSERT_TRUE(client_res.has_value());
        auto client = client_res.value();

        const int baseline_apply = backend->apply_count;

        auto spoof_root = sample_wan_spec();
        spoof_root.uid = 0u;
        const auto w1 = client->apply_wan_route(spoof_root);
        EXPECT_FALSE(w1.has_value());
        EXPECT_EQ(w1.error().err_no, EPERM);

        auto spoof_other = sample_wan_spec();
        spoof_other.uid = 2000u;
        const auto w2 = client->apply_wan_route(spoof_other);
        EXPECT_FALSE(w2.has_value());
        EXPECT_EQ(w2.error().err_no, EPERM);

        EXPECT_EQ(backend->apply_count, baseline_apply);

        auto own_spec = sample_wan_spec();
        own_spec.uid = 1000u;
        const auto w3 = client->apply_wan_route(own_spec);
        EXPECT_TRUE(w3.has_value()) << w3.error().message;

        auto unset_spec = sample_wan_spec();
        unset_spec.uid.reset();
        const auto w4 = client->apply_wan_route(unset_spec);
        EXPECT_TRUE(w4.has_value()) << w4.error().message;

        client->close();
        server.stop();
        EXPECT_EQ(backend->apply_count, baseline_apply + 2);
    }
}

TEST(NethelperSecurityTest, SocketGroupAuthorizationPolicyAndFailClosed) {
    auto backend = std::make_shared<MockNethelperBackend>();

    // 1. Missing 'jumpup' group -> fail-closed for UID >= 1000, allow root/allowed_uids
    {
        NethelperServerOptions opts{};
        opts.enforce_peer_uid_policy = true;
        opts.allowed_group = "jumpup";
        opts.allowed_uids = {420u};
        opts.group_lookup_fn = [](std::string_view,
                                  uint32_t,
                                  std::optional<uint32_t>) {
            return GroupLookupResult{false, 0u, false};
        };
        NethelperServer srv(backend, opts);
        EXPECT_TRUE(srv.is_peer_authorized(0u, 0u, true));
        EXPECT_TRUE(srv.is_peer_authorized(420u, std::nullopt, true));
        EXPECT_FALSE(srv.is_peer_authorized(1000u, 1000u, true));
        EXPECT_FALSE(srv.is_peer_uid_authorized(1000u));
    }

    // 2. is_peer_uid_authorized(uid) must pass std::nullopt for peer_gid
    //    (must never collide with group_gid == 0).
    {
        std::optional<uint32_t> observed_gid = 12345u;
        NethelperServerOptions opts{};
        opts.enforce_peer_uid_policy = true;
        opts.allowed_group = "root";
        opts.group_lookup_fn = [&](std::string_view,
                                   uint32_t,
                                   std::optional<uint32_t> peer_gid) {
            observed_gid = peer_gid;
            return GroupLookupResult{true, 0u, false};
        };
        NethelperServer srv(backend, opts);
        EXPECT_FALSE(srv.is_peer_uid_authorized(1000u));
        EXPECT_FALSE(observed_gid.has_value());
    }

    // 3. Empty allowed_group is fail-closed for sockets when policy enforced.
    {
        NethelperServerOptions opts{};
        opts.enforce_peer_uid_policy = true;
        opts.allowed_group.clear();
        NethelperServer srv(backend, opts);
        EXPECT_FALSE(srv.is_peer_authorized(1000u, 1000u, true));
        EXPECT_TRUE(srv.is_peer_authorized(0u, 0u, true));
    }

    // 4. Hermetic AF_UNIX socket tests via group_lookup_fn
    if (::geteuid() != 0) {
        // 4a. Missing group over real AF_UNIX socket -> EPERM + close
        {
            ScopedTempDir tmp("sec_missing_grp");
            const auto sock_path = tmp.path / "nh.sock";
            NethelperServerOptions opts{};
            opts.socket_path = sock_path;
            opts.enforce_peer_uid_policy = true;
            opts.allowed_group = "jumpup_nonexistent_group_verify_failclosed";
            opts.group_lookup_fn = [](std::string_view,
                                      uint32_t,
                                      std::optional<uint32_t>) {
                return GroupLookupResult{false, 0u, false};
            };
            NethelperServer srv(backend, opts);
            ASSERT_TRUE(srv.start().has_value());

            auto c_res = NethelperClient::connect_unix(sock_path);
            ASSERT_TRUE(c_res.has_value()) << c_res.error().message;
            auto client = c_res.value();
            const auto p = client->ping();
            EXPECT_FALSE(p.has_value());
            EXPECT_EQ(p.error().err_no, EPERM);
            client->close();
            srv.stop();
        }

        // 4b. Non-member over real AF_UNIX socket -> EPERM + close
        {
            ScopedTempDir tmp("sec_nonmember");
            const auto sock_path = tmp.path / "nh.sock";
            NethelperServerOptions opts{};
            opts.socket_path = sock_path;
            opts.enforce_peer_uid_policy = true;
            opts.allowed_group = "jumpup";
            opts.group_lookup_fn = [](std::string_view,
                                      uint32_t,
                                      std::optional<uint32_t>) {
                return GroupLookupResult{true, 99999u, false};
            };
            NethelperServer srv(backend, opts);
            ASSERT_TRUE(srv.start().has_value());

            auto c_res = NethelperClient::connect_unix(sock_path);
            ASSERT_TRUE(c_res.has_value()) << c_res.error().message;
            auto client = c_res.value();
            const auto p = client->ping();
            EXPECT_FALSE(p.has_value());
            EXPECT_EQ(p.error().err_no, EPERM);
            client->close();
            srv.stop();
        }

        // 4c. Authorized member via primary GID (cred.gid == group_gid)
        {
            ScopedTempDir tmp("sec_primary_gid");
            const auto sock_path = tmp.path / "nh.sock";
            const uint32_t my_gid = static_cast<uint32_t>(::getgid());
            NethelperServerOptions opts{};
            opts.socket_path = sock_path;
            opts.enforce_peer_uid_policy = true;
            opts.allowed_group = "jumpup";
            opts.group_lookup_fn = [my_gid](std::string_view,
                                            uint32_t,
                                            std::optional<uint32_t>) {
                return GroupLookupResult{true, my_gid, false};
            };
            NethelperServer srv(backend, opts);
            ASSERT_TRUE(srv.start().has_value());

            auto c_res = NethelperClient::connect_unix(sock_path);
            ASSERT_TRUE(c_res.has_value()) << c_res.error().message;
            const auto p = c_res.value()->ping();
            EXPECT_TRUE(p.has_value()) << p.error().message;
            c_res.value()->close();
            srv.stop();
        }

        // 4d. Authorized member via supplementary group (peer_gid != group_gid)
        {
            ScopedTempDir tmp("sec_supp_grp");
            const auto sock_path = tmp.path / "nh.sock";
            const uint32_t diff_gid = static_cast<uint32_t>(::getgid()) + 123u;
            NethelperServerOptions opts{};
            opts.socket_path = sock_path;
            opts.enforce_peer_uid_policy = true;
            opts.allowed_group = "jumpup";
            opts.group_lookup_fn = [diff_gid](std::string_view,
                                              uint32_t,
                                              std::optional<uint32_t>) {
                return GroupLookupResult{true, diff_gid, true};
            };
            NethelperServer srv(backend, opts);
            ASSERT_TRUE(srv.start().has_value());

            auto c_res = NethelperClient::connect_unix(sock_path);
            ASSERT_TRUE(c_res.has_value()) << c_res.error().message;
            const auto p = c_res.value()->ping();
            EXPECT_TRUE(p.has_value()) << p.error().message;
            c_res.value()->close();
            srv.stop();
        }
    }

    // 5. Real POSIX getgrnam_r / getgrouplist over real AF_UNIX socket (no mock)
    {
        struct group* my_grp = ::getgrgid(::getgid());
        if (my_grp != nullptr && my_grp->gr_name != nullptr) {
            ScopedTempDir tmp("sec_posix_own_grp");
            const auto sock_path = tmp.path / "nh.sock";
            NethelperServerOptions opts{};
            opts.socket_path = sock_path;
            opts.enforce_peer_uid_policy = true;
            opts.allowed_group = my_grp->gr_name;
            opts.require_socket_group_chown = true;
            NethelperServer srv(backend, opts);
            ASSERT_TRUE(srv.start().has_value());

            struct stat st{};
            ASSERT_EQ(::stat(sock_path.c_str(), &st), 0);
            EXPECT_EQ(st.st_mode & 0777, 0660);

            auto c_res = NethelperClient::connect_unix(sock_path);
            ASSERT_TRUE(c_res.has_value()) << c_res.error().message;
            EXPECT_TRUE(c_res.value()->ping().has_value());
            c_res.value()->close();
            srv.stop();
        }
    }

    // 6. Real POSIX missing group clamps socket to 0600 and denies non-root peer
    {
        ScopedTempDir tmp("sec_posix_missing");
        const auto sock_path = tmp.path / "nh.sock";
        NethelperServerOptions opts{};
        opts.socket_path = sock_path;
        opts.enforce_peer_uid_policy = true;
        opts.allowed_group = "jumpup_nonexistent_group_verify_failclosed";
        opts.require_socket_group_chown = false;
        NethelperServer srv(backend, opts);
        ASSERT_TRUE(srv.start().has_value());

        struct stat st{};
        ASSERT_EQ(::stat(sock_path.c_str(), &st), 0);
        EXPECT_EQ(st.st_mode & 0777, 0600);

        if (::geteuid() != 0) {
            auto c_res = NethelperClient::connect_unix(sock_path);
            ASSERT_TRUE(c_res.has_value()) << c_res.error().message;
            const auto p = c_res.value()->ping();
            EXPECT_FALSE(p.has_value());
            EXPECT_EQ(p.error().err_no, EPERM);
            c_res.value()->close();
        } else {
            const pid_t child = ::fork();
            ASSERT_GE(child, 0);
            if (child == 0) {
                if (::setgid(65534) != 0 || ::setuid(65534) != 0) {
                    ::_exit(126);
                }
                auto c_res = NethelperClient::connect_unix(sock_path);
                if (!c_res) {
                    ::_exit(c_res.error().err_no == EACCES ? 0 : 2);
                }
                const auto p = c_res.value()->ping();
                ::_exit((!p && p.error().err_no == EPERM) ? 0 : 3);
            }
            int st_child = 0;
            ASSERT_EQ(::waitpid(child, &st_child, 0), child);
            ASSERT_TRUE(WIFEXITED(st_child));
            EXPECT_EQ(WEXITSTATUS(st_child), 0);
        }
        srv.stop();
    }

    // 7. Non-root against existing 'root' group: unprivileged lchown fails ->
    //    socket clamped to 0600 and ping() rejected with EPERM.
    if (::geteuid() != 0) {
        ScopedTempDir tmp("sec_posix_root_grp");
        const auto sock_path = tmp.path / "nh.sock";
        NethelperServerOptions opts{};
        opts.socket_path = sock_path;
        opts.enforce_peer_uid_policy = true;
        opts.allowed_group = "root";
        opts.require_socket_group_chown = false;
        NethelperServer srv(backend, opts);
        ASSERT_TRUE(srv.start().has_value());

        struct stat st{};
        ASSERT_EQ(::stat(sock_path.c_str(), &st), 0);
        EXPECT_EQ(st.st_mode & 0777, 0600);

        auto c_res = NethelperClient::connect_unix(sock_path);
        ASSERT_TRUE(c_res.has_value()) << c_res.error().message;
        const auto p = c_res.value()->ping();
        EXPECT_FALSE(p.has_value());
        EXPECT_EQ(p.error().err_no, EPERM);
        c_res.value()->close();
        srv.stop();
    }
}

TEST(NethelperServerLifecycleTest, SingleOwnerEbusyAndSigkillAutoTeardown) {
    ScopedTempDir tmp("ebusy_sigkill");
    const auto sock_path = tmp.path / "nh.sock";

    auto backend = std::make_shared<MockNethelperBackend>();
    NethelperServerOptions opts{};
    opts.socket_path = sock_path;
    opts.enforce_peer_uid_policy = false;
    NethelperServer server(backend, opts);
    ASSERT_TRUE(server.start().has_value());

    // Fork a child that connects, claims ownership via apply_wan_route, and waits
    // to be killed by SIGKILL without calling teardown().
    int ready_pipe[2]{-1, -1};
    ASSERT_EQ(::pipe2(ready_pipe, O_CLOEXEC), 0);

    const pid_t child = ::fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        ::close(ready_pipe[0]);
        auto c_res = NethelperClient::connect_unix(sock_path);
        uint8_t status_byte = 0;
        if (c_res && c_res.value()->apply_wan_route(sample_wan_spec())) {
            status_byte = 1;
        }
        const ssize_t wr = ::write(ready_pipe[1], &status_byte, 1);
        (void)wr;
        ::close(ready_pipe[1]);
        while (true) {
            ::pause();
        }
        ::_exit(0);
    }
    ::close(ready_pipe[1]);
    uint8_t ready = 0;
    ASSERT_EQ(::read(ready_pipe[0], &ready, 1), 1);
    ::close(ready_pipe[0]);
    ASSERT_EQ(ready, 1u);

    // Second client receives EBUSY on mutating ops, but ping & status succeed.
    auto c2_res = NethelperClient::connect_unix(sock_path);
    ASSERT_TRUE(c2_res.has_value());
    auto c2 = c2_res.value();
    EXPECT_TRUE(c2->ping().has_value());
    EXPECT_TRUE(c2->status().has_value());

    const auto busy_res = c2->apply_wan_route(sample_wan_spec());
    EXPECT_FALSE(busy_res.has_value());
    EXPECT_EQ(busy_res.error().err_no, EBUSY);
    EXPECT_EQ(backend->teardown_count, 0);

    // SIGKILL the owning child -> server must detect EOF and auto-teardown!
    ASSERT_EQ(::kill(child, SIGKILL), 0);
    int st = 0;
    while (::waitpid(child, &st, 0) < 0 && errno == EINTR) {
    }

    // Poll briefly until server processes EOF and releases ownership.
    bool took_ownership = false;
    for (int i = 0; i < 40; ++i) {
        const auto try_up = c2->apply_wan_route(sample_wan_spec());
        if (try_up.has_value()) {
            took_ownership = true;
            break;
        }
        EXPECT_EQ(try_up.error().err_no, EBUSY);
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    EXPECT_TRUE(took_ownership);
    EXPECT_EQ(backend->teardown_count, 1);

    c2->close();
    // c2 disconnected without teardown -> server runs teardown on disconnect
    for (int i = 0; i < 40; ++i) {
        std::lock_guard<std::mutex> lock(backend->mu);
        if (backend->teardown_count >= 2) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    server.stop();
    EXPECT_EQ(backend->teardown_count, 2);
}

TEST(NethelperServerLifecycleTest, NonBlockingPollPartialLineTimeoutAndMaxClients) {
    ScopedTempDir tmp("partial_timeout");
    const auto sock_path = tmp.path / "nh.sock";

    auto backend = std::make_shared<MockNethelperBackend>();
    NethelperServerOptions opts{};
    opts.socket_path = sock_path;
    opts.enforce_peer_uid_policy = false;
    opts.partial_line_timeout_ms = 120;
    NethelperServer server(backend, opts);
    ASSERT_TRUE(server.start().has_value());

    // Client 1 sends partial JSON without '\n' and stalls.
    const int stalled_fd = connect_raw_unix(sock_path);
    ASSERT_GE(stalled_fd, 0);
    const char* partial = "{\"id\":1,\"op\":";
    ASSERT_EQ(::send(stalled_fd, partial, std::strlen(partial), MSG_NOSIGNAL),
              static_cast<ssize_t>(std::strlen(partial)));

    // Client 2 must NOT be blocked by stalled Client 1.
    auto c2_res = NethelperClient::connect_unix(sock_path);
    ASSERT_TRUE(c2_res.has_value());
    EXPECT_TRUE(c2_res.value()->ping().has_value());
    c2_res.value()->close();

    // Wait for partial-line timeout on stalled_fd and verify ETIMEDOUT + close.
    struct pollfd pfd{stalled_fd, POLLIN, 0};
    const int prc = ::poll(&pfd, 1, 1500);
    ASSERT_GT(prc, 0);
    char buf[512]{};
    const ssize_t n = ::recv(stalled_fd, buf, sizeof(buf), 0);
    ASSERT_GT(n, 0);
    const auto resp = parse_response_line(
        std::string_view(buf, static_cast<std::size_t>(n)));
    ASSERT_TRUE(resp.has_value());
    EXPECT_FALSE(resp.value().ok);
    EXPECT_EQ(resp.value().error.err_no, ETIMEDOUT);
    ::close(stalled_fd);

    // Cap at kMaxClients = 8: open 8 concurrent connections, 9th must fail/EOF.
    std::vector<std::shared_ptr<NethelperClient>> held;
    for (std::size_t i = 0; i < NethelperServer::kMaxClients; ++i) {
        auto c = NethelperClient::connect_unix(sock_path);
        ASSERT_TRUE(c.has_value());
        ASSERT_TRUE(c.value()->ping().has_value());
        held.push_back(std::move(c.value()));
    }
    const int extra_fd = connect_raw_unix(sock_path);
    if (extra_fd >= 0) {
        struct pollfd epfd{extra_fd, POLLIN, 0};
        const int eprc = ::poll(&epfd, 1, 500);
        ASSERT_GT(eprc, 0);
        char tmp_buf[16]{};
        EXPECT_LE(::recv(extra_fd, tmp_buf, sizeof(tmp_buf), 0), 0);
        ::close(extra_fd);
    }

    held.clear();
    server.stop();
}

TEST(NethelperBinaryTest, RealBinaryStdioSystemdActivationAndSocketLifecycle) {
    const std::filesystem::path helper_bin(JUMPUP_NETHELPER_BIN);
    ASSERT_TRUE(std::filesystem::exists(helper_bin));

    // 1. Real binary --stdio mode via NethelperClient::spawn_stdio
    {
        auto c_res =
            NethelperClient::spawn_stdio({helper_bin.string(), "--stdio"});
        ASSERT_TRUE(c_res.has_value()) << c_res.error().message;
        auto client = c_res.value();

        const auto p = client->ping(kDefaultRpcTimeout);
        ASSERT_TRUE(p.has_value()) << p.error().message;
        EXPECT_EQ(p.value().protocol_version, kProtocolVersion);
        EXPECT_EQ(p.value().euid, static_cast<uint32_t>(::geteuid()));

        if (::geteuid() != 0) {
            platform::AntileakPolicy pol{};
            pol.strict_unmarked = true;
            const auto rej = client->sync_antileak(pol);
            EXPECT_FALSE(rej.has_value());
            EXPECT_EQ(rej.error().err_no, EPERM);
        }
        client->close();
    }

    // 2. Real binary --systemd LISTEN_PID / LISTEN_FDS + --idle-exit-sec 1
    {
        ScopedTempDir tmp("systemd_sim");
        const auto sock_path = tmp.path / "systemd.sock";

        const int lfd =
            ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        ASSERT_GE(lfd, 0);
        struct sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        const std::string pstr = sock_path.string();
        std::memcpy(addr.sun_path, pstr.data(), pstr.size());
        ASSERT_EQ(::bind(lfd, reinterpret_cast<const struct sockaddr*>(&addr),
                         sizeof(addr)),
                  0);
        ASSERT_EQ(::listen(lfd, 8), 0);

        const pid_t pid = ::fork();
        ASSERT_GE(pid, 0);
        if (pid == 0) {
            if (lfd != 3) {
                (void)::dup2(lfd, 3);
                ::close(lfd);
            } else {
                const int fl = ::fcntl(3, F_GETFD, 0);
                (void)::fcntl(3, F_SETFD, fl & ~FD_CLOEXEC);
            }
            const std::string pid_str = std::to_string(::getpid());
            const std::string uid_str = std::to_string(::getuid());
            ::setenv("LISTEN_PID", pid_str.c_str(), 1);
            ::setenv("LISTEN_FDS", "1", 1);
            ::execl(helper_bin.c_str(), helper_bin.c_str(), "--systemd",
                    "--idle-exit-sec", "1", "--allow-uid", uid_str.c_str(),
                    nullptr);
            ::_exit(127);
        }
        ::close(lfd);

        auto c_res = NethelperClient::connect_unix(sock_path);
        ASSERT_TRUE(c_res.has_value()) << c_res.error().message;
        const auto ping_res = c_res.value()->ping();
        ASSERT_TRUE(ping_res.has_value()) << ping_res.error().message;
        EXPECT_EQ(ping_res.value().pid, static_cast<uint32_t>(pid));
        c_res.value()->close();

        // Expect clean exit(0) after ~1s idle and socket path preserved!
        int st = 0;
        bool exited = false;
        for (int i = 0; i < 40; ++i) {
            const pid_t w = ::waitpid(pid, &st, WNOHANG);
            if (w == pid) {
                exited = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (!exited) {
            ::kill(pid, SIGKILL);
            ::waitpid(pid, &st, 0);
        }
        ASSERT_TRUE(exited);
        ASSERT_TRUE(WIFEXITED(st));
        EXPECT_EQ(WEXITSTATUS(st), 0);
        EXPECT_TRUE(std::filesystem::exists(sock_path));
    }

    // 3. Standalone --socket stale unlink, EADDRINUSE, EEXIST, and SIGTERM unlink
    {
        ScopedTempDir tmp("standalone_sock");
        const auto sock_path = tmp.path / "standalone.sock";

        // Create a stale socket file (bound then closed).
        {
            const int sfd = ::socket(AF_UNIX, SOCK_STREAM, 0);
            ASSERT_GE(sfd, 0);
            struct sockaddr_un addr{};
            addr.sun_family = AF_UNIX;
            const std::string pstr = sock_path.string();
            std::memcpy(addr.sun_path, pstr.data(), pstr.size());
            ASSERT_EQ(::bind(sfd, reinterpret_cast<const struct sockaddr*>(&addr),
                             sizeof(addr)),
                      0);
            ::close(sfd);
        }
        ASSERT_TRUE(std::filesystem::exists(sock_path));

        const std::string my_uid_str = std::to_string(::getuid());
        const pid_t h1 = ::fork();
        ASSERT_GE(h1, 0);
        if (h1 == 0) {
            ::execl(helper_bin.c_str(), helper_bin.c_str(), "--socket",
                    sock_path.c_str(), "--allow-uid", my_uid_str.c_str(),
                    nullptr);
            ::_exit(127);
        }

        // Wait briefly for listener to come up.
        std::shared_ptr<NethelperClient> c1;
        for (int i = 0; i < 30; ++i) {
            auto res = NethelperClient::connect_unix(sock_path);
            if (res) {
                c1 = std::move(res.value());
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        ASSERT_NE(c1, nullptr);
        EXPECT_TRUE(c1->ping().has_value());

        // Second instance on same live socket must fail (EADDRINUSE).
        const pid_t h2 = ::fork();
        ASSERT_GE(h2, 0);
        if (h2 == 0) {
            const int devnull = ::open("/dev/null", O_WRONLY);
            if (devnull >= 0) {
                (void)::dup2(devnull, STDERR_FILENO);
                ::close(devnull);
            }
            ::execl(helper_bin.c_str(), helper_bin.c_str(), "--socket",
                    sock_path.c_str(), nullptr);
            ::_exit(127);
        }
        int st2 = 0;
        ASSERT_EQ(::waitpid(h2, &st2, 0), h2);
        EXPECT_TRUE(WIFEXITED(st2));
        EXPECT_NE(WEXITSTATUS(st2), 0);

        c1->close();
        ASSERT_EQ(::kill(h1, SIGTERM), 0);
        int st1 = 0;
        ASSERT_EQ(::waitpid(h1, &st1, 0), h1);
        ASSERT_TRUE(WIFEXITED(st1));
        EXPECT_EQ(WEXITSTATUS(st1), 0);
        EXPECT_FALSE(std::filesystem::exists(sock_path));

        // Non-socket regular file must fail without deleting file.
        const auto reg_path = tmp.path / "not_a_socket";
        {
            std::ofstream ofs(reg_path);
            ofs << "keep\n";
        }
        const pid_t h3 = ::fork();
        ASSERT_GE(h3, 0);
        if (h3 == 0) {
            const int devnull = ::open("/dev/null", O_WRONLY);
            if (devnull >= 0) {
                (void)::dup2(devnull, STDERR_FILENO);
                ::close(devnull);
            }
            ::execl(helper_bin.c_str(), helper_bin.c_str(), "--socket",
                    reg_path.c_str(), nullptr);
            ::_exit(127);
        }
        int st3 = 0;
        ASSERT_EQ(::waitpid(h3, &st3, 0), h3);
        EXPECT_TRUE(WIFEXITED(st3));
        EXPECT_NE(WEXITSTATUS(st3), 0);
        EXPECT_TRUE(std::filesystem::exists(reg_path));
    }
}

TEST(NethelperBinaryTest, RealBinaryRejectsNonMemberSocketClientAndUsesRestrictedMode) {
    const std::filesystem::path helper_bin(JUMPUP_NETHELPER_BIN);
    ASSERT_TRUE(std::filesystem::exists(helper_bin));

    // 1. --help documents --allow-group
    {
        int pfd[2]{-1, -1};
        ASSERT_EQ(::pipe2(pfd, O_CLOEXEC), 0);
        const pid_t pid = ::fork();
        ASSERT_GE(pid, 0);
        if (pid == 0) {
            ::close(pfd[0]);
            (void)::dup2(pfd[1], STDOUT_FILENO);
            if (pfd[1] > STDOUT_FILENO) ::close(pfd[1]);
            ::execl(helper_bin.c_str(), helper_bin.c_str(), "--help", nullptr);
            ::_exit(127);
        }
        ::close(pfd[1]);
        std::string help_txt;
        char buf[512]{};
        while (true) {
            const ssize_t n = ::read(pfd[0], buf, sizeof(buf));
            if (n > 0) {
                help_txt.append(buf, static_cast<std::size_t>(n));
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            break;
        }
        ::close(pfd[0]);
        int st = 0;
        ASSERT_EQ(::waitpid(pid, &st, 0), pid);
        ASSERT_TRUE(WIFEXITED(st));
        EXPECT_EQ(WEXITSTATUS(st), 0);
        EXPECT_NE(help_txt.find("--allow-group"), std::string::npos);
    }

    // 2. Default --socket policy creates 0660 (if 'jumpup' group exists and lchown
    //    succeeds) or 0600 (never 0666), and denies non-member UID >= 1000.
    {
        ScopedTempDir tmp("bin_default_sec");
        const auto sock_path = tmp.path / "sec.sock";

        const pid_t hp = ::fork();
        ASSERT_GE(hp, 0);
        if (hp == 0) {
            const int devnull = ::open("/dev/null", O_WRONLY);
            if (devnull >= 0) {
                (void)::dup2(devnull, STDERR_FILENO);
                ::close(devnull);
            }
            ::execl(helper_bin.c_str(), helper_bin.c_str(), "--socket",
                    sock_path.c_str(), "--idle-exit-sec", "10", nullptr);
            ::_exit(127);
        }

        for (int i = 0; i < 60 && !std::filesystem::exists(sock_path); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        ASSERT_TRUE(std::filesystem::exists(sock_path));

        struct stat st{};
        ASSERT_EQ(::stat(sock_path.c_str(), &st), 0);
        const mode_t mode = st.st_mode & 0777;
        EXPECT_NE(mode, 0666);
        EXPECT_TRUE(mode == 0660 || mode == 0600) << "mode=" << std::oct << mode;

        if (::geteuid() != 0) {
            bool in_jumpup = false;
            if (struct group* jgrp = ::getgrnam("jumpup")) {
                if (::getgid() == jgrp->gr_gid) {
                    in_jumpup = true;
                } else {
                    const int nsupp = ::getgroups(0, nullptr);
                    if (nsupp > 0) {
                        std::vector<gid_t> supp(static_cast<std::size_t>(nsupp));
                        if (::getgroups(nsupp, supp.data()) == nsupp) {
                            for (const gid_t g : supp) {
                                if (g == jgrp->gr_gid) {
                                    in_jumpup = true;
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            auto c_res = NethelperClient::connect_unix(sock_path);
            if (!in_jumpup) {
                if (c_res) {
                    const auto p = c_res.value()->ping();
                    EXPECT_FALSE(p.has_value());
                    EXPECT_EQ(p.error().err_no, EPERM);
                    c_res.value()->close();
                } else {
                    EXPECT_EQ(c_res.error().err_no, EACCES);
                }
            } else {
                ASSERT_TRUE(c_res.has_value()) << c_res.error().message;
                EXPECT_TRUE(c_res.value()->ping().has_value());
                c_res.value()->close();
            }
        }

        ASSERT_EQ(::kill(hp, SIGTERM), 0);
        int hst = 0;
        ASSERT_EQ(::waitpid(hp, &hst, 0), hp);
    }

    // 3. Explicit --allow-group <current_user_group> sets 0660 and accepts client
    if (struct group* my_grp = ::getgrgid(::getgid());
        my_grp != nullptr && my_grp->gr_name != nullptr) {
        ScopedTempDir tmp("bin_allow_grp_ok");
        const auto sock_path = tmp.path / "grp.sock";
        const std::string gname(my_grp->gr_name);

        const pid_t hp = ::fork();
        ASSERT_GE(hp, 0);
        if (hp == 0) {
            ::execl(helper_bin.c_str(), helper_bin.c_str(), "--socket",
                    sock_path.c_str(), "--allow-group", gname.c_str(),
                    "--idle-exit-sec", "10", nullptr);
            ::_exit(127);
        }

        std::shared_ptr<NethelperClient> client;
        for (int i = 0; i < 60; ++i) {
            auto res = NethelperClient::connect_unix(sock_path);
            if (res) {
                client = std::move(res.value());
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        ASSERT_NE(client, nullptr);

        struct stat st{};
        ASSERT_EQ(::stat(sock_path.c_str(), &st), 0);
        EXPECT_EQ(st.st_mode & 0777, 0660);
        EXPECT_EQ(st.st_gid, ::getgid());
        EXPECT_TRUE(client->ping().has_value());
        client->close();

        ASSERT_EQ(::kill(hp, SIGTERM), 0);
        int hst = 0;
        ASSERT_EQ(::waitpid(hp, &hst, 0), hp);
    }

    // 4. Invalid / nonexistent --allow-group fails closed on startup
    {
        ScopedTempDir tmp("bin_bad_grp");
        const auto sock_path = tmp.path / "bad.sock";

        auto run_expect_fail = [&](const char* bad_grp) {
            const pid_t pid = ::fork();
            ASSERT_GE(pid, 0);
            if (pid == 0) {
                const int devnull = ::open("/dev/null", O_WRONLY);
                if (devnull >= 0) {
                    (void)::dup2(devnull, STDERR_FILENO);
                    ::close(devnull);
                }
                ::execl(helper_bin.c_str(), helper_bin.c_str(), "--socket",
                        sock_path.c_str(), "--allow-group", bad_grp, nullptr);
                ::_exit(127);
            }
            int st = 0;
            ASSERT_EQ(::waitpid(pid, &st, 0), pid);
            ASSERT_TRUE(WIFEXITED(st));
            EXPECT_NE(WEXITSTATUS(st), 0);
            EXPECT_FALSE(std::filesystem::exists(sock_path));
        };

        run_expect_fail("jumpup_nonexistent_group_verify_failclosed");
        run_expect_fail("");
        run_expect_fail("bad group");
        if (::geteuid() != 0) {
            run_expect_fail("root");
        }
    }
}

TEST(NethelperClientTest, SpawnStdioTimeoutAndCloseDoesNotHangWhenChildIgnoresSigterm) {
    const auto t0 = std::chrono::steady_clock::now();
    auto c_res = NethelperClient::spawn_stdio(
        {"/bin/sh", "-c", "trap '' TERM; exec sleep 30"},
        std::chrono::milliseconds(100));
    ASSERT_TRUE(c_res.has_value()) << c_res.error().message;
    auto client = c_res.value();

    const auto ping_res = client->ping();
    EXPECT_FALSE(ping_res.has_value());
    EXPECT_EQ(ping_res.error().err_no, ETIMEDOUT);
    EXPECT_FALSE(client->is_connected());

    client->close();
    EXPECT_FALSE(client->is_connected());

    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0)
            .count();
    EXPECT_LT(elapsed_ms, 5000);
}

TEST(NethelperBinaryTest, CapabilityDroppedUidZeroReportsNoCapNetAdmin) {
    const std::filesystem::path helper_bin(JUMPUP_NETHELPER_BIN);
    ASSERT_TRUE(std::filesystem::exists(helper_bin));

    auto probe_cmd = [](const std::vector<const char*>& argv) -> bool {
        const pid_t pid = ::fork();
        if (pid < 0) {
            return false;
        }
        if (pid == 0) {
            const int devnull = ::open("/dev/null", O_RDWR);
            if (devnull >= 0) {
                (void)::dup2(devnull, STDIN_FILENO);
                (void)::dup2(devnull, STDOUT_FILENO);
                (void)::dup2(devnull, STDERR_FILENO);
                if (devnull > STDERR_FILENO) {
                    ::close(devnull);
                }
            }
            ::execvp(argv[0], const_cast<char* const*>(argv.data()));
            ::_exit(127);
        }
        int st = 0;
        while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {
        }
        return WIFEXITED(st) && WEXITSTATUS(st) == 0;
    };

    if (!probe_cmd({"unshare", "-Ur", "setpriv", "--bounding-set=-all",
                    "--inh-caps=-all", "--ambient-caps=-all", "true",
                    nullptr})) {
        GTEST_SKIP() << "unshare -Ur setpriv is unavailable in this environment";
    }

    {
        auto c_res = NethelperClient::spawn_stdio(
            {"unshare", "-Ur", "setpriv", "--bounding-set=-all",
             "--inh-caps=-all", "--ambient-caps=-all", helper_bin.string(),
             "--stdio"});
        ASSERT_TRUE(c_res.has_value()) << c_res.error().message;
        auto client = c_res.value();

        const auto p = client->ping(kDefaultRpcTimeout);
        ASSERT_TRUE(p.has_value()) << p.error().message;
        EXPECT_EQ(p.value().euid, 0u);
        EXPECT_FALSE(p.value().has_cap_net_admin);
        client->close();
    }

    if (probe_cmd({"unshare", "-Urn", "true", nullptr})) {
        auto c_res = NethelperClient::spawn_stdio(
            {"unshare", "-Urn", helper_bin.string(), "--stdio"});
        ASSERT_TRUE(c_res.has_value()) << c_res.error().message;
        auto client = c_res.value();

        const auto p = client->ping(kDefaultRpcTimeout);
        ASSERT_TRUE(p.has_value()) << p.error().message;
        EXPECT_EQ(p.value().euid, 0u);
        EXPECT_TRUE(p.value().has_cap_net_admin);
        client->close();
    }
}

TEST(NethelperStartupRecoveryTest, MockStartupOrderingRespectsCapsAndEaddrinuse) {
    auto run_startup_recovery_policy = [](INethelperBackend& backend,
                                            bool stale_mptcp_rules,
                                            bool mptcp_enabled) -> bool {
        if (!backend.has_cap_net_admin()) {
            return true;
        }
        const auto td = backend.teardown();
        if (!td) {
            return false;
        }
        if (stale_mptcp_rules && mptcp_enabled) {
            const auto fl = backend.mptcp_flush_endpoints();
            if (!fl) {
                const int err = fl.error().err_no;
                if (err != EIO && err != EAFNOSUPPORT &&
                    err != EOPNOTSUPP && err != ENOENT) {
                    return false;
                }
            }
        }
        return true;
    };

    // 1. Unprivileged backend (!has_cap_net_admin()) skips teardown & flush.
    {
        auto backend = std::make_shared<MockNethelperBackend>();
        backend->cap_net_admin = false;
        int c2s[2]{-1, -1};
        int s2c[2]{-1, -1};
        ASSERT_EQ(::pipe2(c2s, O_CLOEXEC), 0);
        ASSERT_EQ(::pipe2(s2c, O_CLOEXEC), 0);

        NethelperServerOptions opts{};
        opts.mode = NethelperServerOptions::Mode::Stdio;
        opts.stdio_read_fd = c2s[0];
        opts.stdio_write_fd = s2c[1];
        opts.enforce_peer_uid_policy = false;

        NethelperServer server(backend, opts);
        ASSERT_TRUE(server.prepare().has_value());
        EXPECT_TRUE(run_startup_recovery_policy(*backend, true, true));
        EXPECT_EQ(backend->teardown_count, 0);
        EXPECT_EQ(backend->mptcp_flush_ep_count, 0);

        ::close(c2s[1]);
        ::close(s2c[0]);
        server.stop();
    }

    // 2. Privileged backend runs teardown on startup; skips MPTCP flush when
    //    no stale JumpUp MPTCP fwmark rules exist, and ignores benign flush
    //    errnos (EIO / EAFNOSUPPORT / EOPNOTSUPP / ENOENT) when they do.
    {
        auto backend = std::make_shared<MockNethelperBackend>();
        backend->cap_net_admin = true;
        ScopedTempDir tmp("mock_recovery_cap");
        NethelperServerOptions opts{};
        opts.socket_path = tmp.path / "nh.sock";
        opts.enforce_peer_uid_policy = false;

        NethelperServer server(backend, opts);
        ASSERT_TRUE(server.prepare().has_value());
        EXPECT_TRUE(run_startup_recovery_policy(*backend, false, true));
        EXPECT_EQ(backend->teardown_count, 1);
        EXPECT_EQ(backend->mptcp_flush_ep_count, 0);

        for (const int benign : {EIO, EAFNOSUPPORT, EOPNOTSUPP, ENOENT}) {
            backend->inject_mptcp_flush_error =
                common::Error::from_errno(benign, "ip mptcp");
            EXPECT_TRUE(run_startup_recovery_policy(*backend, true, true));
        }
        EXPECT_EQ(backend->teardown_count, 5);
        EXPECT_EQ(backend->mptcp_flush_ep_count, 4);
        server.stop();
    }

    // 3. Secondary instance hitting EADDRINUSE in prepare() must NOT invoke
    //    teardown() and must leave the live instance intact.
    {
        ScopedTempDir tmp("mock_recovery_eaddrinuse");
        const auto sock_path = tmp.path / "live.sock";

        auto live_backend = std::make_shared<MockNethelperBackend>();
        live_backend->cap_net_admin = true;
        NethelperServerOptions opts1{};
        opts1.socket_path = sock_path;
        opts1.enforce_peer_uid_policy = false;
        NethelperServer live_server(live_backend, opts1);
        ASSERT_TRUE(live_server.prepare().has_value());
        ASSERT_TRUE(run_startup_recovery_policy(*live_backend, false, false));
        ASSERT_EQ(live_backend->teardown_count, 1);
        ASSERT_TRUE(live_server.start().has_value());

        auto second_backend = std::make_shared<MockNethelperBackend>();
        second_backend->cap_net_admin = true;
        NethelperServerOptions opts2{};
        opts2.socket_path = sock_path;
        opts2.enforce_peer_uid_policy = false;
        NethelperServer second_server(second_backend, opts2);
        const auto prep2 = second_server.prepare();
        ASSERT_FALSE(prep2.has_value());
        EXPECT_EQ(prep2.error().err_no, EADDRINUSE);
        if (prep2.has_value()) {
            (void)run_startup_recovery_policy(*second_backend, true, true);
        }
        EXPECT_EQ(second_backend->teardown_count, 0);
        EXPECT_EQ(second_backend->mptcp_flush_ep_count, 0);

        auto client_res = NethelperClient::connect_unix(sock_path);
        ASSERT_TRUE(client_res.has_value());
        EXPECT_TRUE(client_res.value()->ping().has_value());
        client_res.value()->close();
        live_server.stop();
    }
}

TEST(NethelperStartupRecoveryTest, RealBinaryStartupRecoveryAcrossModes) {
    const std::filesystem::path helper_bin(JUMPUP_NETHELPER_BIN);
    ASSERT_TRUE(std::filesystem::exists(helper_bin));

    auto run_shell = [](const std::string& cmd,
                        std::string* out = nullptr) -> int {
        int pfd[2]{-1, -1};
        if (out != nullptr && ::pipe2(pfd, O_CLOEXEC) != 0) {
            return -1;
        }
        const pid_t pid = ::fork();
        if (pid < 0) {
            if (pfd[0] >= 0) ::close(pfd[0]);
            if (pfd[1] >= 0) ::close(pfd[1]);
            return -1;
        }
        if (pid == 0) {
            if (out != nullptr) {
                ::close(pfd[0]);
                (void)::dup2(pfd[1], STDOUT_FILENO);
                (void)::dup2(pfd[1], STDERR_FILENO);
                if (pfd[1] > STDERR_FILENO) {
                    ::close(pfd[1]);
                }
            } else {
                const int devnull = ::open("/dev/null", O_RDWR);
                if (devnull >= 0) {
                    (void)::dup2(devnull, STDIN_FILENO);
                    (void)::dup2(devnull, STDOUT_FILENO);
                    (void)::dup2(devnull, STDERR_FILENO);
                    if (devnull > STDERR_FILENO) ::close(devnull);
                }
            }
            ::execl("/bin/sh", "/bin/sh", "-c", cmd.c_str(), nullptr);
            ::_exit(127);
        }
        if (out != nullptr) {
            ::close(pfd[1]);
            out->clear();
            char buf[1024]{};
            while (true) {
                const ssize_t n = ::read(pfd[0], buf, sizeof(buf));
                if (n > 0) {
                    out->append(buf, static_cast<std::size_t>(n));
                    continue;
                }
                if (n < 0 && errno == EINTR) {
                    continue;
                }
                break;
            }
            ::close(pfd[0]);
        }
        int st = 0;
        while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {
        }
        return WIFEXITED(st) ? WEXITSTATUS(st) : 128;
    };

    // 0. Binary --version outputs expected v1.0.0 banner unconditionally.
    {
        std::string ver_out;
        const int rc =
            run_shell("\"" + helper_bin.string() + "\" --version", &ver_out);
        EXPECT_EQ(rc, 0) << ver_out;
        EXPECT_EQ(ver_out, "jumpup-nethelper 1.0.0\n");
    }

    // 1. Unprivileged --stdio logs CAP_NET_ADMIN skip notice and stays intact.
    if (::geteuid() != 0) {
        int c2s[2]{-1, -1};
        int s2c[2]{-1, -1};
        int errp[2]{-1, -1};
        ASSERT_EQ(::pipe2(c2s, O_CLOEXEC), 0);
        ASSERT_EQ(::pipe2(s2c, O_CLOEXEC), 0);
        ASSERT_EQ(::pipe2(errp, O_CLOEXEC), 0);

        const pid_t pid = ::fork();
        ASSERT_GE(pid, 0);
        if (pid == 0) {
            ::close(c2s[1]);
            ::close(s2c[0]);
            ::close(errp[0]);
            (void)::dup2(c2s[0], STDIN_FILENO);
            (void)::dup2(s2c[1], STDOUT_FILENO);
            (void)::dup2(errp[1], STDERR_FILENO);
            if (c2s[0] > STDERR_FILENO) ::close(c2s[0]);
            if (s2c[1] > STDERR_FILENO) ::close(s2c[1]);
            if (errp[1] > STDERR_FILENO) ::close(errp[1]);
            ::execl(helper_bin.c_str(), helper_bin.c_str(), "--stdio", nullptr);
            ::_exit(127);
        }
        ::close(c2s[0]);
        ::close(s2c[1]);
        ::close(errp[1]);

        auto client_res = NethelperClient::from_fds(s2c[0], c2s[1], false);
        ASSERT_TRUE(client_res.has_value());
        const auto p = client_res.value()->ping(kDefaultRpcTimeout);
        ASSERT_TRUE(p.has_value()) << p.error().message;
        EXPECT_FALSE(p.value().has_cap_net_admin);
        client_res.value()->close();

        std::string stderr_txt;
        char buf[512]{};
        while (true) {
            const ssize_t n = ::read(errp[0], buf, sizeof(buf));
            if (n > 0) {
                stderr_txt.append(buf, static_cast<std::size_t>(n));
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            break;
        }
        ::close(errp[0]);
        int st = 0;
        ASSERT_EQ(::waitpid(pid, &st, 0), pid);
        EXPECT_EQ(WEXITSTATUS(st), 0);
        EXPECT_NE(stderr_txt.find("CAP_NET_ADMIN not held"), std::string::npos)
            << stderr_txt;
    }

    // 2. Elevated netns tests via unshare -Urn (skipped if unavailable).
    if (run_shell("unshare -Urn sh -c 'command -v ip >/dev/null && command -v nft >/dev/null'") != 0) {
        GTEST_SKIP() << "unshare -Urn with ip/nft unavailable in this environment";
    }

    // 2a. --stdio in elevated netns cleans stale nftables + proto-208 rules
    //     BEFORE ping() returns, and preserves unrelated MPTCP endpoints.
    {
        std::string out;
        const std::string cmd =
            "unshare -Urn sh -c '"
            "set -e; "
            "ip link set lo up; "
            "ip link add dummy0 type dummy; "
            "ip link set dummy0 up; "
            "ip addr add 10.99.0.2/24 dev dummy0; "
            "ip rule add from 10.99.0.2 table 1002 proto 208 priority 15002; "
            "ip rule add fwmark 0x1002 table 1002 proto 208 priority 10002; "
            "ip route add 10.99.0.0/24 dev dummy0 table 1002 proto 208; "
            "nft add table inet jumpup_antileak; "
            "nft add chain inet jumpup_antileak output \"{ type filter hook output priority 0; policy accept; }\"; "
            "mptcp_ok=0; "
            "if ip mptcp endpoint add 10.99.0.2 dev dummy0 subflow 2>/dev/null; then mptcp_ok=1; fi; "
            "printf '{\"id\":1,\"op\":\"ping\",\"params\":{}}\\n' | "
            "\"" + helper_bin.string() + "\" --stdio; "
            "if nft list table inet jumpup_antileak >/dev/null 2>&1; then echo LEAK_NFT; exit 1; fi; "
            "if ip -N rule show | grep -q \"proto 208\"; then echo LEAK_RULE; exit 1; fi; "
            "if ip route show table 1002 | grep -q \"proto 208\"; then echo LEAK_ROUTE; exit 1; fi; "
            "if [ \"$mptcp_ok\" = 1 ] && ! ip mptcp endpoint show | grep -q 10.99.0.2; then echo WIPED_MPTCP; exit 1; fi; "
            "echo STDIO_RECOVERY_OK"
            "'";
        const int rc = run_shell(cmd, &out);
        EXPECT_EQ(rc, 0) << out;
        EXPECT_NE(out.find("STDIO_RECOVERY_OK"), std::string::npos) << out;
        EXPECT_NE(out.find("Startup crash-recovery cleanup completed"),
                  std::string::npos)
            << out;
    }

    // 2b. --socket in elevated netns cleans stale state (including JumpUp MPTCP
    //     endpoint when stale MPTCP proto-208 fwmark rule is present) BEFORE any
    //     client RPC, and second --socket hitting EADDRINUSE leaves live rules intact.
    {
        ScopedTempDir tmp("bin_sock_recovery");
        const auto sock_path = tmp.path / "nh.sock";
        const auto log_path = tmp.path / "nh.log";
        std::string out;
        const std::string cmd =
            "unshare -Urn sh -c '"
            "set -e; "
            "ip link set lo up; "
            "ip link add dummy0 type dummy; "
            "ip link set dummy0 up; "
            "ip addr add 10.99.0.2/24 dev dummy0; "
            "ip rule add fwmark 0x2000 table 1002 proto 208 priority 20000; "
            "ip route add 10.99.0.0/24 dev dummy0 table 1002 proto 208; "
            "nft add table inet jumpup_antileak; "
            "mptcp_ok=0; "
            "if ip mptcp endpoint add 10.99.0.2 dev dummy0 subflow 2>/dev/null; then mptcp_ok=1; fi; "
            "\"" + helper_bin.string() + "\" --socket \"" + sock_path.string() + "\" --idle-exit-sec 10 >\"" + log_path.string() + "\" 2>&1 & "
            "HPID=$!; "
            "trap \"kill -TERM $HPID 2>/dev/null || true; wait $HPID 2>/dev/null || true\" EXIT; "
            "i=0; while { [ ! -S \"" + sock_path.string() + "\" ] || ! grep -q \"Startup crash-recovery cleanup completed\" \"" + log_path.string() + "\" 2>/dev/null; } && [ $i -lt 100 ]; do sleep 0.05; i=$((i+1)); done; "
            "[ -S \"" + sock_path.string() + "\" ]; "
            "grep -q \"Startup crash-recovery cleanup completed\" \"" + log_path.string() + "\"; "
            "if nft list table inet jumpup_antileak >/dev/null 2>&1; then echo LEAK_NFT_SOCK; exit 1; fi; "
            "if ip -N rule show | grep -q \"proto 208\"; then echo LEAK_RULE_SOCK; exit 1; fi; "
            "if [ \"$mptcp_ok\" = 1 ] && [ -n \"$(ip mptcp endpoint show)\" ]; then echo LEAK_MPTCP_SOCK; exit 1; fi; "
            "nft add table inet jumpup_antileak; "
            "ip rule add fwmark 0x1002 table 1002 proto 208 priority 10002; "
            "if \"" + helper_bin.string() + "\" --socket \"" + sock_path.string() + "\" 2>/dev/null; then echo EXPECTED_EADDRINUSE; exit 1; fi; "
            "nft list table inet jumpup_antileak >/dev/null; "
            "ip -N rule show | grep -q \"proto 208\"; "
            "echo SOCK_RECOVERY_AND_EADDRINUSE_OK"
            "'";
        const int rc = run_shell(cmd, &out);
        EXPECT_EQ(rc, 0) << out;
        EXPECT_NE(out.find("SOCK_RECOVERY_AND_EADDRINUSE_OK"),
                  std::string::npos)
            << out;
    }
}

TEST(NethelperClientTest, FindNethelperBinarySearchesPortableLayout) {
    struct EnvPathGuard {
        bool had_path = false;
        std::string orig_path{};
        EnvPathGuard() {
            if (const char* p = std::getenv("PATH")) {
                had_path = true;
                orig_path = p;
            }
        }
        ~EnvPathGuard() {
            if (had_path) {
                ::setenv("PATH", orig_path.c_str(), 1);
            } else {
                ::unsetenv("PATH");
            }
        }
        EnvPathGuard(const EnvPathGuard&) = delete;
        EnvPathGuard& operator=(const EnvPathGuard&) = delete;
    } path_guard;

    auto is_exec_file = [](const std::filesystem::path& p) {
        std::error_code ec;
        return ::access(p.c_str(), X_OK) == 0 &&
               !std::filesystem::is_directory(p, ec);
    };

    const std::vector<std::filesystem::path> host_candidates = {
        "/usr/local/libexec/jumpup/jumpup-nethelper",
        "/usr/libexec/jumpup/jumpup-nethelper",
        "/usr/lib/jumpup/jumpup-nethelper",
    };
    for (const auto& host_p : host_candidates) {
        if (is_exec_file(host_p)) {
            const auto found = find_nethelper_binary("");
            ASSERT_TRUE(found.has_value());
            EXPECT_EQ(*found, host_p);
            return;
        }
    }

    ScopedTempDir tmp("find_nethelper");
    const auto bin_dir = tmp.path / "bin";
    const auto daemon_bin = bin_dir / "jumpup";
    const auto sibling = bin_dir / "jumpup-nethelper";
    const auto rel_libexec =
        tmp.path / "libexec" / "jumpup" / "jumpup-nethelper";
    const auto rel_lib = tmp.path / "lib" / "jumpup" / "jumpup-nethelper";
    const auto path_dir = tmp.path / "path_bin";
    const auto path_helper = path_dir / "jumpup-nethelper";

    std::error_code ec;
    ASSERT_TRUE(std::filesystem::create_directories(bin_dir, ec));
    ASSERT_TRUE(
        std::filesystem::create_directories(rel_libexec.parent_path(), ec));
    ASSERT_TRUE(std::filesystem::create_directories(rel_lib.parent_path(), ec));
    ASSERT_TRUE(std::filesystem::create_directories(path_dir, ec));

    {
        std::ofstream ofs(daemon_bin, std::ios::binary);
        ASSERT_TRUE(ofs.is_open());
        ofs << "#!/bin/sh\nexit 0\n";
    }
    ASSERT_EQ(::chmod(daemon_bin.c_str(), 0755), 0);

    ::setenv("PATH", "", 1);
    EXPECT_FALSE(find_nethelper_binary(daemon_bin).has_value());

    // Directory named jumpup-nethelper must be ignored.
    ASSERT_TRUE(std::filesystem::create_directories(sibling, ec));
    EXPECT_FALSE(find_nethelper_binary(daemon_bin).has_value());
    ASSERT_TRUE(std::filesystem::remove(sibling, ec));

    // Non-executable helper file must be ignored.
    {
        std::ofstream ofs(rel_libexec, std::ios::binary);
        ASSERT_TRUE(ofs.is_open());
        ofs << "#!/bin/sh\nexit 0\n";
    }
    ASSERT_EQ(::chmod(rel_libexec.c_str(), 0644), 0);
    EXPECT_FALSE(find_nethelper_binary(daemon_bin).has_value());

    // Relative ../lib/jumpup/jumpup-nethelper fallback works.
    {
        std::ofstream ofs(rel_lib, std::ios::binary);
        ASSERT_TRUE(ofs.is_open());
        ofs << "#!/bin/sh\nexit 0\n";
    }
    ASSERT_EQ(::chmod(rel_lib.c_str(), 0755), 0);
    {
        const auto found = find_nethelper_binary(daemon_bin);
        ASSERT_TRUE(found.has_value());
        EXPECT_EQ(std::filesystem::weakly_canonical(*found, ec),
                  std::filesystem::weakly_canonical(rel_lib, ec));
    }

    // Relative ../libexec/jumpup/jumpup-nethelper takes precedence over ../lib/...
    ASSERT_EQ(::chmod(rel_libexec.c_str(), 0755), 0);
    {
        const auto found = find_nethelper_binary(daemon_bin);
        ASSERT_TRUE(found.has_value());
        EXPECT_EQ(std::filesystem::weakly_canonical(*found, ec),
                  std::filesystem::weakly_canonical(rel_libexec, ec));
    }

    // Sibling bin/jumpup-nethelper takes precedence over relative libexec/lib.
    {
        std::ofstream ofs(sibling, std::ios::binary);
        ASSERT_TRUE(ofs.is_open());
        ofs << "#!/bin/sh\nexit 0\n";
    }
    ASSERT_EQ(::chmod(sibling.c_str(), 0755), 0);
    {
        const auto found = find_nethelper_binary(daemon_bin);
        ASSERT_TRUE(found.has_value());
        EXPECT_EQ(std::filesystem::weakly_canonical(*found, ec),
                  std::filesystem::weakly_canonical(sibling, ec));
    }

    // PATH fallback works when no sibling or relative helper exists.
    std::filesystem::remove(sibling, ec);
    std::filesystem::remove(rel_libexec, ec);
    std::filesystem::remove(rel_lib, ec);
    {
        std::ofstream ofs(path_helper, std::ios::binary);
        ASSERT_TRUE(ofs.is_open());
        ofs << "#!/bin/sh\nexit 0\n";
    }
    ASSERT_EQ(::chmod(path_helper.c_str(), 0755), 0);
    ::setenv("PATH", path_dir.c_str(), 1);
    {
        const auto found = find_nethelper_binary(daemon_bin);
        ASSERT_TRUE(found.has_value());
        EXPECT_EQ(*found, path_helper);
    }
}

}  // namespace
