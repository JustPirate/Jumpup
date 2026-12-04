#include "jumpup/diag/diagnostics.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <csignal>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace jumpup::diag {

namespace {

std::vector<std::string_view> split_lines(std::string_view text) {
    std::vector<std::string_view> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t nl = text.find('\n', start);
        const std::size_t end =
            (nl == std::string_view::npos) ? text.size() : nl;
        std::string_view line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        lines.push_back(line);
        if (nl == std::string_view::npos) {
            break;
        }
        start = nl + 1u;
    }
    return lines;
}

std::vector<std::string_view> split_ws(std::string_view line) {
    std::vector<std::string_view> toks;
    std::size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() &&
               (line[i] == ' ' || line[i] == '\t')) {
            ++i;
        }
        if (i >= line.size()) {
            break;
        }
        const std::size_t start = i;
        while (i < line.size() && line[i] != ' ' && line[i] != '\t') {
            ++i;
        }
        toks.push_back(line.substr(start, i - start));
    }
    return toks;
}

// Quote- and parenthesis-aware tokenizer for ss lines so tokens like
// users:(("Web Content",pid=100,fd=5)) stay intact across whitespace.
std::vector<std::string_view> split_ss_tokens(std::string_view line) {
    std::vector<std::string_view> toks;
    std::size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) {
            ++i;
        }
        if (i >= line.size()) {
            break;
        }
        const std::size_t start = i;
        bool in_quotes = false;
        int paren_depth = 0;
        while (i < line.size()) {
            const char ch = line[i];
            if (in_quotes) {
                if (ch == '\\' && i + 1u < line.size()) {
                    i += 2u;
                    continue;
                }
                if (ch == '"') {
                    in_quotes = false;
                }
                ++i;
                continue;
            }
            if (ch == '"') {
                in_quotes = true;
                ++i;
                continue;
            }
            if (ch == '(') {
                ++paren_depth;
                ++i;
                continue;
            }
            if (ch == ')') {
                if (paren_depth > 0) {
                    --paren_depth;
                }
                ++i;
                continue;
            }
            if (paren_depth == 0 && (ch == ' ' || ch == '\t')) {
                break;
            }
            ++i;
        }
        toks.push_back(line.substr(start, i - start));
    }
    return toks;
}

bool parse_u32_auto(std::string_view sv, uint32_t& out) noexcept {
    if (sv.empty()) {
        return false;
    }
    const std::size_t slash = sv.find('/');
    if (slash != std::string_view::npos) {
        sv = sv.substr(0, slash);
    }
    int base = 10;
    if (sv.size() > 2 && sv[0] == '0' && (sv[1] == 'x' || sv[1] == 'X')) {
        base = 16;
        sv.remove_prefix(2);
    }
    if (sv.empty()) {
        return false;
    }
    uint32_t val = 0;
    const auto [ptr, ec] =
        std::from_chars(sv.data(), sv.data() + sv.size(), val, base);
    if (ec != std::errc{} || ptr != sv.data() + sv.size()) {
        return false;
    }
    out = val;
    return true;
}

bool parse_u64_dec(std::string_view sv, uint64_t& out) noexcept {
    if (sv.empty()) {
        return false;
    }
    uint64_t val = 0;
    const auto [ptr, ec] =
        std::from_chars(sv.data(), sv.data() + sv.size(), val, 10);
    if (ec != std::errc{} || ptr != sv.data() + sv.size()) {
        return false;
    }
    out = val;
    return true;
}

bool is_all_digits(std::string_view sv) noexcept {
    if (sv.empty()) {
        return false;
    }
    for (const char ch : sv) {
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    return true;
}

bool is_known_ss_netid(std::string_view tok) noexcept {
    return tok == "tcp" || tok == "udp" || tok == "mptcp" || tok == "raw" ||
           tok == "u_str" || tok == "u_dgr" || tok == "u_seq" || tok == "nl";
}

bool is_ip_route_type_token(std::string_view tok) noexcept {
    if (tok == "unicast" || tok == "local" || tok == "broadcast" ||
        tok == "anycast" || tok == "multicast" || tok == "blackhole" ||
        tok == "unreachable" || tok == "prohibit" || tok == "throw" ||
        tok == "nat" || tok == "xresolve" || tok == "unspec") {
        return true;
    }
    uint32_t rtm_type = 0;
    return is_all_digits(tok) && parse_u32_auto(tok, rtm_type) &&
           rtm_type <= 255u;
}

void extract_ss_metadata_tokens(const std::vector<std::string_view>& toks,
                                std::size_t start_idx,
                                SocketDiagEntry& entry) {
    for (std::size_t i = start_idx; i < toks.size(); ++i) {
        const std::string_view tok = toks[i];
        if (tok.rfind("fwmark:", 0) == 0) {
            uint32_t m = 0;
            if (parse_u32_auto(tok.substr(7), m)) {
                entry.fwmark = m;
            }
        } else if (tok.rfind("uid:", 0) == 0) {
            uint32_t u = 0;
            if (parse_u32_auto(tok.substr(4), u)) {
                entry.uid = u;
            }
        } else if (tok.rfind("ino:", 0) == 0) {
            uint64_t ino = 0;
            if (parse_u64_dec(tok.substr(4), ino)) {
                entry.inode = ino;
            }
        } else if (tok.rfind("users:(", 0) == 0) {
            const std::size_t q1 = tok.find('"');
            if (q1 != std::string_view::npos) {
                std::size_t q2 = q1 + 1u;
                std::string name;
                bool closed = false;
                while (q2 < tok.size()) {
                    if (tok[q2] == '\\' && q2 + 1u < tok.size()) {
                        name.push_back(tok[q2 + 1u]);
                        q2 += 2u;
                        continue;
                    }
                    if (tok[q2] == '"') {
                        closed = true;
                        break;
                    }
                    name.push_back(tok[q2]);
                    ++q2;
                }
                if (closed && !name.empty()) {
                    entry.process = std::move(name);
                }
            }
        }
    }
}

#if !defined(_WIN32)
class PipeCloser {
public:
    explicit PipeCloser(int fd = -1) noexcept : fd_(fd) {}
    ~PipeCloser() { reset(); }
    PipeCloser(const PipeCloser&) = delete;
    PipeCloser& operator=(const PipeCloser&) = delete;

    void reset(int next = -1) noexcept {
        if (fd_ >= 0) {
            ::close(fd_);
        }
        fd_ = next;
    }
    [[nodiscard]] int get() const noexcept { return fd_; }

private:
    int fd_;
};

int create_cloexec_pipe(int fds[2]) noexcept {
#if defined(__linux__)
    return ::pipe2(fds, O_CLOEXEC);
#else
    if (::pipe(fds) != 0) {
        return -1;
    }
    for (int i = 0; i < 2; ++i) {
        const int flags = ::fcntl(fds[i], F_GETFD, 0);
        if (flags < 0 || ::fcntl(fds[i], F_SETFD, flags | FD_CLOEXEC) != 0) {
            const int saved_errno = errno;
            ::close(fds[0]);
            ::close(fds[1]);
            fds[0] = -1;
            fds[1] = -1;
            errno = saved_errno;
            return -1;
        }
    }
    return 0;
#endif
}

int remaining_poll_ms(std::chrono::steady_clock::time_point deadline) noexcept {
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline) {
        return 0;
    }
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now)
            .count();
    return static_cast<int>(std::clamp<long long>(ms, 1, 600000));
}

class PosixCommandRunner final : public ICommandRunner {
public:
    common::Result<CommandOutput> run(
        const std::vector<std::string>& args,
        std::chrono::milliseconds timeout) override {
        if (args.empty() || args[0].empty()) {
            return common::Result<CommandOutput>::err(
                EINVAL, "command arguments must not be empty");
        }
        if (timeout.count() <= 0) {
            return common::Result<CommandOutput>::err(
                EINVAL, "command timeout must be positive");
        }

        int out_pipe[2]{-1, -1};
        int err_pipe[2]{-1, -1};
        if (create_cloexec_pipe(out_pipe) != 0) {
            return common::Result<CommandOutput>::err(
                common::Error::from_errno(errno, "pipe(stdout)"));
        }
        PipeCloser out_r(out_pipe[0]);
        PipeCloser out_w(out_pipe[1]);

        if (create_cloexec_pipe(err_pipe) != 0) {
            return common::Result<CommandOutput>::err(
                common::Error::from_errno(errno, "pipe(stderr)"));
        }
        PipeCloser err_r(err_pipe[0]);
        PipeCloser err_w(err_pipe[1]);

        std::vector<std::string> storage = args;
        std::vector<char*> c_args;
        c_args.reserve(storage.size() + 1u);
        for (auto& s : storage) {
            c_args.push_back(s.data());
        }
        c_args.push_back(nullptr);

        const pid_t pid = ::fork();
        if (pid < 0) {
            return common::Result<CommandOutput>::err(
                common::Error::from_errno(errno, "fork"));
        }

        if (pid == 0) {
            ::close(out_r.get());
            ::close(err_r.get());
            const int devnull = ::open("/dev/null", O_RDONLY);
            if (devnull >= 0) {
                (void)::dup2(devnull, STDIN_FILENO);
                if (devnull > STDERR_FILENO) {
                    ::close(devnull);
                }
            }
            (void)::dup2(out_w.get(), STDOUT_FILENO);
            (void)::dup2(err_w.get(), STDERR_FILENO);
            if (out_w.get() > STDERR_FILENO) {
                ::close(out_w.get());
            }
            if (err_w.get() > STDERR_FILENO) {
                ::close(err_w.get());
            }
            ::execvp(c_args[0], c_args.data());
            const int err = errno;
            ::_exit(err == ENOENT ? 127 : 126);
        }

        out_w.reset();
        err_w.reset();

        const auto set_nonblock = [](int fd) {
            const int flags = ::fcntl(fd, F_GETFL, 0);
            if (flags >= 0) {
                (void)::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
            }
        };
        set_nonblock(out_r.get());
        set_nonblock(err_r.get());

        constexpr std::size_t kMaxStreamBytes = 1024u * 1024u;
        CommandOutput output{};
        bool out_open = true;
        bool err_open = true;
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        char buf[4096]{};

        while (out_open || err_open) {
            const int rem = remaining_poll_ms(deadline);
            if (rem <= 0) {
                ::kill(pid, SIGKILL);
                int status = 0;
                while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
                }
                return common::Result<CommandOutput>::err(
                    ETIMEDOUT,
                    "command timed out: " + args[0]);
            }

            struct pollfd pfds[2]{};
            nfds_t nfds = 0;
            if (out_open) {
                pfds[nfds].fd = out_r.get();
                pfds[nfds].events = POLLIN;
                ++nfds;
            }
            if (err_open) {
                pfds[nfds].fd = err_r.get();
                pfds[nfds].events = POLLIN;
                ++nfds;
            }

            const int pr = ::poll(pfds, nfds, rem);
            if (pr < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if (pr == 0) {
                continue;
            }

            auto drain_fd = [&](int fd, std::string& dst, bool& is_open) {
                while (true) {
                    const ssize_t n = ::read(fd, buf, sizeof(buf));
                    if (n > 0) {
                        if (dst.size() < kMaxStreamBytes) {
                            const std::size_t keep = std::min<std::size_t>(
                                static_cast<std::size_t>(n),
                                kMaxStreamBytes - dst.size());
                            dst.append(buf, keep);
                        }
                        continue;
                    }
                    if (n == 0) {
                        is_open = false;
                        break;
                    }
                    if (errno == EINTR) {
                        continue;
                    }
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        break;
                    }
                    is_open = false;
                    break;
                }
            };

            if (out_open) {
                drain_fd(out_r.get(), output.stdout_text, out_open);
            }
            if (err_open) {
                drain_fd(err_r.get(), output.stderr_text, err_open);
            }
        }

        int status = 0;
        while (::waitpid(pid, &status, 0) < 0) {
            if (errno != EINTR) {
                return common::Result<CommandOutput>::err(
                    common::Error::from_errno(errno, "waitpid"));
            }
        }
        if (WIFEXITED(status)) {
            output.exit_code = WEXITSTATUS(status);
        } else if (WIFSIGNALED(status)) {
            output.exit_code = 128 + WTERMSIG(status);
        } else {
            output.exit_code = -1;
        }
        return common::Result<CommandOutput>::ok(std::move(output));
    }
};
#else
class UnsupportedCommandRunner final : public ICommandRunner {
public:
    common::Result<CommandOutput> run(
        const std::vector<std::string>& args,
        std::chrono::milliseconds timeout) override {
        (void)args;
        (void)timeout;
        return common::Result<CommandOutput>::err(
            ENOTSUP, "POSIX command runner is unavailable on Windows");
    }
};
#endif

}  // namespace

std::shared_ptr<ICommandRunner> default_command_runner() {
#if !defined(_WIN32)
    static auto runner = std::make_shared<PosixCommandRunner>();
    return runner;
#else
    static auto runner = std::make_shared<UnsupportedCommandRunner>();
    return runner;
#endif
}

std::string DiagnosticSnapshot::summary_text() const {
    std::ostringstream oss;
    oss << "sockets=" << sockets.size() << ", rules=" << rules.size()
        << ", routes=" << routes.size()
        << ", wan_route_statuses=" << route_statuses.size()
        << ", firewall=" << (firewall.available
                                 ? (firewall.active ? "active" : "inactive")
                                 : "unavailable");
    if (!firewall.backend_name.empty()) {
        oss << "(" << firewall.backend_name << ")";
    }
    oss << ", alerts=" << recent_alerts.size()
        << ", warnings=" << warnings.size();
    return oss.str();
}

std::vector<SocketDiagEntry> parse_ss_output(std::string_view text,
                                             std::string_view default_proto) {
    std::vector<SocketDiagEntry> entries;
    for (const auto line : split_lines(text)) {
        if (line.empty()) {
            continue;
        }

        // Indented continuation line belongs to the previous socket entry.
        if ((line[0] == ' ' || line[0] == '\t') && !entries.empty()) {
            const auto toks = split_ss_tokens(line);
            extract_ss_metadata_tokens(toks, 0u, entries.back());
            continue;
        }

        const auto toks = split_ss_tokens(line);
        if (toks.size() < 4u) {
            continue;
        }
        if (toks[0] == "Netid" || toks[0] == "State" || toks[0] == "Recv-Q") {
            continue;
        }

        SocketDiagEntry entry{};
        std::size_t idx = 0;
        if (is_known_ss_netid(toks[0])) {
            if (toks.size() < 6u) {
                continue;
            }
            entry.proto = std::string(toks[0]);
            entry.state = std::string(toks[1]);
            idx = 2u;
        } else if (is_all_digits(toks[0]) && is_all_digits(toks[1])) {
            // Single-protocol `ss -H -unemp` omits both Netid and State,
            // starting directly with `Recv-Q Send-Q Local Peer ...`.
            entry.proto = std::string(default_proto);
            entry.state = (default_proto == "udp") ? "ESTAB" : "";
            idx = 0u;
        } else {
            if (toks.size() < 5u) {
                continue;
            }
            entry.proto = std::string(default_proto);
            entry.state = std::string(toks[0]);
            idx = 1u;
        }

        // Expect Recv-Q and Send-Q integers at idx, idx+1
        if (idx + 3u >= toks.size() || !is_all_digits(toks[idx]) ||
            !is_all_digits(toks[idx + 1u])) {
            continue;
        }
        entry.local_addr = std::string(toks[idx + 2u]);
        entry.remote_addr = std::string(toks[idx + 3u]);
        extract_ss_metadata_tokens(toks, idx + 4u, entry);
        entries.push_back(std::move(entry));
    }
    return entries;
}

std::vector<RouteRuleDiagEntry> parse_ip_rule_output(std::string_view text) {
    std::vector<RouteRuleDiagEntry> out;
    for (const auto line : split_lines(text)) {
        if (line.empty()) {
            continue;
        }
        const auto toks = split_ws(line);
        if (toks.size() < 2u) {
            continue;
        }
        std::string_view prio_tok = toks[0];
        if (prio_tok.back() != ':') {
            continue;
        }
        prio_tok.remove_suffix(1);
        uint32_t prio = 0;
        if (!parse_u32_auto(prio_tok, prio)) {
            continue;
        }

        RouteRuleDiagEntry entry{};
        entry.priority = prio;
        entry.raw_line = std::string(line);

        std::string selector;
        for (std::size_t i = 1u; i < toks.size(); ++i) {
            const std::string_view t = toks[i];
            if ((t == "lookup" || t == "table") && i + 1u < toks.size()) {
                entry.table = std::string(toks[i + 1u]);
                ++i;
            } else if (t == "proto" && i + 1u < toks.size()) {
                uint32_t p = 0;
                if (parse_u32_auto(toks[i + 1u], p)) {
                    entry.proto = p;
                }
                ++i;
            } else if (t == "fwmark" && i + 1u < toks.size()) {
                uint32_t m = 0;
                if (parse_u32_auto(toks[i + 1u], m)) {
                    entry.fwmark = m;
                }
                if (!selector.empty()) {
                    selector.push_back(' ');
                }
                selector.append("fwmark ");
                selector.append(toks[i + 1u]);
                ++i;
            } else {
                if (!selector.empty()) {
                    selector.push_back(' ');
                }
                selector.append(t);
            }
        }
        entry.selector = std::move(selector);
        out.push_back(std::move(entry));
    }
    return out;
}

std::vector<RouteTableDiagEntry> parse_ip_route_output(std::string_view text) {
    std::vector<RouteTableDiagEntry> out;
    for (const auto line : split_lines(text)) {
        if (line.empty()) {
            continue;
        }
        const auto toks = split_ws(line);
        if (toks.empty()) {
            continue;
        }

        RouteTableDiagEntry entry{};
        entry.raw_line = std::string(line);

        std::size_t idx = 0;
        if (is_ip_route_type_token(toks[0]) && toks.size() >= 2u) {
            entry.destination = std::string(toks[1]);
            idx = 2u;
        } else {
            entry.destination = std::string(toks[0]);
            idx = 1u;
        }

        for (std::size_t i = idx; i < toks.size(); ++i) {
            const std::string_view t = toks[i];
            if (t == "via" && i + 1u < toks.size()) {
                entry.gateway = std::string(toks[++i]);
            } else if (t == "dev" && i + 1u < toks.size()) {
                entry.dev = std::string(toks[++i]);
            } else if (t == "table" && i + 1u < toks.size()) {
                entry.table = std::string(toks[++i]);
            } else if (t == "proto" && i + 1u < toks.size()) {
                uint32_t p = 0;
                if (parse_u32_auto(toks[++i], p)) {
                    entry.proto = p;
                }
            } else if (t == "metric" && i + 1u < toks.size()) {
                uint32_t m = 0;
                if (parse_u32_auto(toks[++i], m)) {
                    entry.metric = m;
                }
            }
        }
        if (entry.table.empty()) {
            entry.table = "main";
        }
        out.push_back(std::move(entry));
    }
    return out;
}

DiagnosticCollector::DiagnosticCollector(
    AlertRingBuffer* alerts,
    platform::IRouteController* route_ctrl,
    platform::IAntiLeakController* antileak_ctrl,
    std::shared_ptr<ICommandRunner> runner)
    : alerts_(alerts),
      route_ctrl_(route_ctrl),
      antileak_ctrl_(antileak_ctrl),
      runner_(runner ? std::move(runner) : default_command_runner()) {}

common::Result<DiagnosticSnapshot> DiagnosticCollector::collect_snapshot(
    const DiagnosticOptions& opts) const {
    DiagnosticSnapshot snap{};
    snap.timestamp = std::chrono::system_clock::now();

    auto run_and_warn = [&](const std::vector<std::string>& args,
                            std::string& out_stdout) -> bool {
        if (!runner_) {
            snap.warnings.push_back("no command runner available for " + args[0]);
            return false;
        }
        const auto res = runner_->run(args, opts.command_timeout);
        if (!res) {
            snap.warnings.push_back(args[0] + " failed: " + res.error().message);
            return false;
        }
        if (res.value().exit_code != 0) {
            snap.warnings.push_back(args[0] + " exited with code " +
                                    std::to_string(res.value().exit_code) +
                                    (res.value().stderr_text.empty()
                                         ? ""
                                         : ": " + res.value().stderr_text));
            return false;
        }
        out_stdout = res.value().stdout_text;
        return true;
    };

#if defined(__linux__)
    if (opts.include_sockets) {
        std::string out;
        if (run_and_warn({"ss", "-H", "-atnemp"}, out)) {
            auto tcp = parse_ss_output(out, "tcp");
            snap.sockets.insert(snap.sockets.end(),
                                std::make_move_iterator(tcp.begin()),
                                std::make_move_iterator(tcp.end()));
        }
        out.clear();
        if (run_and_warn({"ss", "-H", "-aunemp"}, out)) {
            auto udp = parse_ss_output(out, "udp");
            snap.sockets.insert(snap.sockets.end(),
                                std::make_move_iterator(udp.begin()),
                                std::make_move_iterator(udp.end()));
        }
    }

    if (opts.include_rules) {
        std::string out;
        if (run_and_warn({"ip", "-N", "rule", "show"}, out)) {
            auto r4 = parse_ip_rule_output(out);
            snap.rules.insert(snap.rules.end(),
                              std::make_move_iterator(r4.begin()),
                              std::make_move_iterator(r4.end()));
        }
        out.clear();
        if (run_and_warn({"ip", "-6", "-N", "rule", "show"}, out)) {
            auto r6 = parse_ip_rule_output(out);
            snap.rules.insert(snap.rules.end(),
                              std::make_move_iterator(r6.begin()),
                              std::make_move_iterator(r6.end()));
        }
    }

    if (opts.include_routes) {
        std::string out;
        if (run_and_warn({"ip", "-4", "-N", "route", "show", "table", "all"},
                         out)) {
            auto rt4 = parse_ip_route_output(out);
            snap.routes.insert(snap.routes.end(),
                               std::make_move_iterator(rt4.begin()),
                               std::make_move_iterator(rt4.end()));
        }
        out.clear();
        if (run_and_warn({"ip", "-6", "-N", "route", "show", "table", "all"},
                         out)) {
            auto rt6 = parse_ip_route_output(out);
            snap.routes.insert(snap.routes.end(),
                               std::make_move_iterator(rt6.begin()),
                               std::make_move_iterator(rt6.end()));
        }
    }
#else
    (void)run_and_warn;
    if (opts.include_sockets || opts.include_rules || opts.include_routes) {
        snap.warnings.push_back(
            "Linux ip/ss socket and route diagnostics are not applicable on this OS");
    }
#endif

    if (route_ctrl_ != nullptr) {
        const auto st = route_ctrl_->status();
        if (st) {
            snap.route_statuses = st.value();
        } else {
            snap.warnings.push_back("route controller status failed: " +
                                    st.error().message);
        }
    }

    if (opts.include_firewall) {
        if (antileak_ctrl_ != nullptr) {
            const auto fw = antileak_ctrl_->status();
            if (fw) {
                snap.firewall.available = true;
                snap.firewall.active = fw.value().active;
                snap.firewall.enforced = fw.value().enforced;
                snap.firewall.backend_name = fw.value().backend_name;
                snap.firewall.detail = fw.value().detail;
            } else {
                snap.firewall.available = false;
                snap.warnings.push_back("antileak controller status failed: " +
                                        fw.error().message);
            }
        }
#if defined(__linux__)
        else if (runner_) {
            const auto res = runner_->run(
                {"nft", "-n", "list", "table", "inet", "jumpup_antileak"},
                opts.command_timeout);
            if (res && res.value().exit_code == 0) {
                snap.firewall.available = true;
                snap.firewall.active = true;
                snap.firewall.enforced = true;
                snap.firewall.backend_name = "nftables";
                snap.firewall.detail = "table inet jumpup_antileak active";
                snap.firewall.raw_output = res.value().stdout_text;
            } else if (res &&
                       (res.value().stderr_text.find("No such file or directory") !=
                            std::string::npos ||
                        res.value().stderr_text.find("does not exist") !=
                            std::string::npos)) {
                snap.firewall.available = true;
                snap.firewall.active = false;
                snap.firewall.enforced = false;
                snap.firewall.backend_name = "nftables";
                snap.firewall.detail = "table inet jumpup_antileak inactive";
            } else {
                snap.firewall.available = false;
                snap.firewall.backend_name = "nftables";
                snap.warnings.push_back(
                    res ? ("nft readback unavailable (exit " +
                           std::to_string(res.value().exit_code) + ")")
                        : ("nft readback failed: " + res.error().message));
            }
        }
#endif
    }

    if (opts.include_alerts && alerts_ != nullptr) {
        snap.recent_alerts = alerts_->recent_alerts(opts.alert_limit);
    }

    return common::Result<DiagnosticSnapshot>::ok(std::move(snap));
}

}  // namespace jumpup::diag
