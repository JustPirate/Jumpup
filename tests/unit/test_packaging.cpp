#include <gtest/gtest.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#if defined(__linux__)
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <unistd.h>
#include <chrono>
#include <thread>
#endif

namespace {

namespace fs = std::filesystem;

std::string read_text_file(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) {
        return {};
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

std::vector<uint8_t> read_binary_file(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) {
        return {};
    }
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(ifs)),
                                std::istreambuf_iterator<char>());
}

uint16_t read_le16(const std::vector<uint8_t>& buf, std::size_t off) {
    return static_cast<uint16_t>(buf[off]) |
           (static_cast<uint16_t>(buf[off + 1]) << 8);
}

uint32_t read_le32(const std::vector<uint8_t>& buf, std::size_t off) {
    return static_cast<uint32_t>(buf[off]) |
           (static_cast<uint32_t>(buf[off + 1]) << 8) |
           (static_cast<uint32_t>(buf[off + 2]) << 16) |
           (static_cast<uint32_t>(buf[off + 3]) << 24);
}

uint32_t read_be32(const std::vector<uint8_t>& buf, std::size_t off) {
    return (static_cast<uint32_t>(buf[off]) << 24) |
           (static_cast<uint32_t>(buf[off + 1]) << 16) |
           (static_cast<uint32_t>(buf[off + 2]) << 8) |
           static_cast<uint32_t>(buf[off + 3]);
}

#if defined(__linux__)

void write_text_file(const fs::path& p, std::string_view text) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(ofs.is_open()) << "Failed to open for write: " << p;
    ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
    ASSERT_TRUE(ofs.good());
}

std::optional<fs::path> find_in_path(std::string_view tool) {
    const char* path_env = std::getenv("PATH");
    if (path_env == nullptr) {
        return std::nullopt;
    }
    std::stringstream ss(path_env);
    std::string dir;
    while (std::getline(ss, dir, ':')) {
        if (dir.empty()) {
            dir = ".";
        }
        const fs::path cand = fs::path(dir) / std::string(tool);
        if (::access(cand.c_str(), X_OK) == 0 && !fs::is_directory(cand)) {
            return cand;
        }
    }
    return std::nullopt;
}

struct CmdResult {
    int exit_code = -1;
    std::string output{};
};

CmdResult run_cmd_capture(const std::vector<std::string>& args,
                          const std::vector<std::pair<std::string, std::string>>& env_overrides = {}) {
    CmdResult res{};
    int pipefd[2]{-1, -1};
    if (::pipe(pipefd) != 0) {
        return res;
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pipefd[0]);
        ::close(pipefd[1]);
        return res;
    }

    if (pid == 0) {
        ::close(pipefd[0]);
        (void)::dup2(pipefd[1], STDOUT_FILENO);
        (void)::dup2(pipefd[1], STDERR_FILENO);
        ::close(pipefd[1]);

        for (const auto& [k, v] : env_overrides) {
            if (v.empty()) {
                ::unsetenv(k.c_str());
            } else {
                ::setenv(k.c_str(), v.c_str(), 1);
            }
        }

        std::vector<std::string> storage = args;
        std::vector<char*> c_args;
        c_args.reserve(storage.size() + 1u);
        for (auto& s : storage) {
            c_args.push_back(s.data());
        }
        c_args.push_back(nullptr);
        ::execvp(c_args[0], c_args.data());
        ::_exit(127);
    }

    ::close(pipefd[1]);
    char buf[4096]{};
    while (true) {
        const ssize_t n = ::read(pipefd[0], buf, sizeof(buf));
        if (n > 0) {
            res.output.append(buf, static_cast<std::size_t>(n));
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
    ::close(pipefd[0]);

    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    if (WIFEXITED(status)) {
        res.exit_code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        res.exit_code = 128 + WTERMSIG(status);
    }
    return res;
}

struct ScopedTempDir {
    fs::path path;
    explicit ScopedTempDir(const std::string& tag) {
        const auto pid = static_cast<unsigned long>(::getpid());
        path = fs::temp_directory_path() /
               ("jumpup_pkg_test_" + tag + "_" + std::to_string(pid));
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }
    ~ScopedTempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    ScopedTempDir(const ScopedTempDir&) = delete;
    ScopedTempDir& operator=(const ScopedTempDir&) = delete;
};

fs::path strip_leading_slash(std::string_view p) {
    while (!p.empty() && p.front() == '/') {
        p.remove_prefix(1);
    }
    return fs::path(std::string(p));
}

TEST(PackagingTest, GeneratedFilesExistAndHaveExpectedContents) {
    const fs::path pkg_dir(JUMPUP_PACKAGING_BIN_DIR);
    const std::string bindir(JUMPUP_INSTALL_BINDIR);
    const std::string libexecdir(JUMPUP_INSTALL_LIBEXECDIR);

    const std::vector<fs::path> expected_files = {
        pkg_dir / "bin" / "jumpup-launch",
        pkg_dir / "desktop" / "jumpup.desktop",
        pkg_dir / "icons" / "jumpup.svg",
        pkg_dir / "polkit" / "org.jumpup.nethelper.policy",
        pkg_dir / "systemd" / "jumpup-nethelper.service",
        pkg_dir / "systemd" / "jumpup-nethelper.socket",
        pkg_dir / "systemd" / "jumpup.conf",
        pkg_dir / "systemd" / "jumpup.service",
    };

    for (const auto& f : expected_files) {
        ASSERT_TRUE(fs::exists(f)) << "Missing generated packaging file: " << f;
        ASSERT_TRUE(fs::is_regular_file(f)) << "Not a regular file: " << f;
        const std::string content = read_text_file(f);
        ASSERT_FALSE(content.empty()) << "Empty packaging file: " << f;
        EXPECT_EQ(content.find("@CMAKE_INSTALL_"), std::string::npos)
            << "Unexpanded CMake template placeholder in " << f;
    }

    // jumpup-launch must be executable.
    const auto launch_perms = fs::status(pkg_dir / "bin" / "jumpup-launch").permissions();
    EXPECT_NE((launch_perms & fs::perms::owner_exec), fs::perms::none);

    // .desktop assertions
    const std::string desktop = read_text_file(pkg_dir / "desktop" / "jumpup.desktop");
    EXPECT_NE(desktop.find("Type=Application\n"), std::string::npos);
    EXPECT_NE(desktop.find("StartupNotify=false\n"), std::string::npos);
    EXPECT_NE(desktop.find("Exec=" + bindir + "/jumpup-launch %U\n"), std::string::npos);
    EXPECT_NE(desktop.find("MimeType=x-scheme-handler/magnet;application/x-bittorrent;\n"),
              std::string::npos);
    EXPECT_NE(desktop.find("Categories=Network;FileTransfer;P2P;\n"), std::string::npos);
    EXPECT_NE(desktop.find("Exec=" + bindir + "/jumpup-launch\n"), std::string::npos);

    // jumpup.service assertions
    const std::string user_svc = read_text_file(pkg_dir / "systemd" / "jumpup.service");
    EXPECT_NE(user_svc.find("ExecStart=" + bindir + "/jumpup --non-interactive\n"),
              std::string::npos);
    EXPECT_NE(user_svc.find("RestartPreventExitStatus=77\n"), std::string::npos);
    EXPECT_EQ(user_svc.find("network-online.target"), std::string::npos);
    EXPECT_EQ(user_svc.find("LD_PRELOAD"), std::string::npos);

    // jumpup-nethelper.service assertions
    const std::string helper_svc =
        read_text_file(pkg_dir / "systemd" / "jumpup-nethelper.service");
    EXPECT_NE(helper_svc.find("CapabilityBoundingSet=CAP_NET_ADMIN\n"),
              std::string::npos);
    EXPECT_NE(helper_svc.find("NoNewPrivileges=yes\n"), std::string::npos);
    EXPECT_NE(helper_svc.find("--systemd"), std::string::npos);
    EXPECT_NE(helper_svc.find("ExecStart=" + libexecdir + "/jumpup/jumpup-nethelper "),
              std::string::npos);

    // jumpup-nethelper.socket assertions
    const std::string helper_sock =
        read_text_file(pkg_dir / "systemd" / "jumpup-nethelper.socket");
    EXPECT_NE(helper_sock.find("ListenStream=/run/jumpup/nethelper.sock\n"),
              std::string::npos);
    EXPECT_NE(helper_sock.find("RuntimeDirectoryMode=0755\n"),
              std::string::npos);
    EXPECT_NE(helper_sock.find("SocketUser=root\n"),
              std::string::npos);
    EXPECT_NE(helper_sock.find("SocketGroup=jumpup\n"),
              std::string::npos);
    EXPECT_NE(helper_sock.find("SocketMode=0660\n"),
              std::string::npos);
    EXPECT_EQ(helper_sock.find("0666"), std::string::npos);

    // jumpup.conf (sysusers.d) assertions
    const std::string sysusers_conf =
        read_text_file(pkg_dir / "systemd" / "jumpup.conf");
    EXPECT_NE(sysusers_conf.find("g jumpup - -\n"), std::string::npos);

    // Polkit policy assertions
    const std::string policy =
        read_text_file(pkg_dir / "polkit" / "org.jumpup.nethelper.policy");
    EXPECT_NE(policy.find("org.jumpup.nethelper.exec"), std::string::npos);
    EXPECT_NE(policy.find(libexecdir + "/jumpup/jumpup-nethelper"),
              std::string::npos);

    // SVG assertions
    const std::string svg = read_text_file(pkg_dir / "icons" / "jumpup.svg");
    EXPECT_NE(svg.find("<svg "), std::string::npos);
    EXPECT_NE(svg.find("</svg>"), std::string::npos);

    // jumpup-launch assertions
    const std::string launcher = read_text_file(pkg_dir / "bin" / "jumpup-launch");
    EXPECT_EQ(launcher.rfind("#!/bin/sh\n", 0), 0u);
    EXPECT_NE(launcher.find("xdg-open"), std::string::npos);
    EXPECT_NE(launcher.find("systemctl --user"), std::string::npos);
    EXPECT_NE(launcher.find("http://${UI_HOST}:${UI_PORT}"), std::string::npos);
    EXPECT_NE(launcher.find("/api/v1/auth/status"), std::string::npos);
    EXPECT_NE(launcher.find("/api/v1/torrents"), std::string::npos);
    EXPECT_NE(launcher.find("X-JumpUp-Local-Token"), std::string::npos);
    EXPECT_NE(launcher.find("--data-binary"), std::string::npos);
    EXPECT_NE(launcher.find("/dev/tcp/$1/$2"), std::string::npos);
    EXPECT_EQ(launcher.find("/dev/tcp/${_raw_host}"), std::string::npos);
    EXPECT_EQ(launcher.find("LD_PRELOAD"), std::string::npos);
    EXPECT_NE(launcher.find("jumpup.localhost"), std::string::npos);
    EXPECT_NE(launcher.find("--no-app"), std::string::npos);
    EXPECT_NE(launcher.find("JUMPUP_LAUNCH_APP"), std::string::npos);
}

TEST(PackagingTest, LauncherSyntaxAndUrlNormalization) {
    const fs::path launcher = fs::path(JUMPUP_PACKAGING_BIN_DIR) / "bin" / "jumpup-launch";
    const auto sh_res = run_cmd_capture({"sh", "-n", launcher.string()});
    EXPECT_EQ(sh_res.exit_code, 0) << sh_res.output;

    // Exercise TOML [ui] parsing and wildcard/IPv6/localhost URL normalization with stub curl & xdg-open.
    ScopedTempDir tmp("launcher_url");
    const fs::path stub_bin = tmp.path / "bin";
    const fs::path xdg_cfg = tmp.path / "xdg_cfg";
    const fs::path out_url_file = tmp.path / "opened_url.txt";
    ASSERT_TRUE(fs::create_directories(stub_bin));
    ASSERT_TRUE(fs::create_directories(xdg_cfg / "jumpup"));

    write_text_file(stub_bin / "curl", "#!/bin/sh\nexit 0\n");
    write_text_file(stub_bin / "xdg-open",
                    "#!/bin/sh\nprintf '%s\n' \"$1\" > \"" +
                        out_url_file.string() + "\"\n");
    ASSERT_EQ(::chmod((stub_bin / "curl").c_str(), 0755), 0);
    ASSERT_EQ(::chmod((stub_bin / "xdg-open").c_str(), 0755), 0);

    const char* orig_path = std::getenv("PATH");
    const std::string test_path =
        stub_bin.string() + (orig_path != nullptr ? std::string(":") + orig_path : "");

    // Default (no config.toml) -> http://jumpup.localhost:8080
    {
        std::error_code ec;
        fs::remove(out_url_file, ec);
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", test_path},
             {"XDG_CONFIG_HOME", (tmp.path / "empty_cfg").string()},
             {"HOME", (tmp.path / "empty_home").string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_APP", "0"},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_EQ(read_text_file(out_url_file), "http://jumpup.localhost:8080\n");
    }

    // Wildcard IPv4 0.0.0.0 -> http://jumpup.localhost:9091
    {
        std::error_code ec;
        fs::remove(out_url_file, ec);
        write_text_file(xdg_cfg / "jumpup" / "config.toml",
                        "[ui]\nbind = \"0.0.0.0\"\nport = 9091\n");
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", test_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_APP", "0"},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_EQ(read_text_file(out_url_file), "http://jumpup.localhost:9091\n");
    }

    // Wildcard IPv6 :: -> http://jumpup.localhost:18080
    {
        std::error_code ec;
        fs::remove(out_url_file, ec);
        write_text_file(xdg_cfg / "jumpup" / "config.toml",
                        "[ui]\nbind = \"::\"\nport = 18080\n");
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", test_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_APP", "0"},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_EQ(read_text_file(out_url_file), "http://jumpup.localhost:18080\n");
    }

    // Hostname localhost -> http://jumpup.localhost:8082
    {
        std::error_code ec;
        fs::remove(out_url_file, ec);
        write_text_file(xdg_cfg / "jumpup" / "config.toml",
                        "[ui]\nbind = \"localhost\"\nport = 8082\n");
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", test_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_APP", "0"},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_EQ(read_text_file(out_url_file), "http://jumpup.localhost:8082\n");
    }

    // Hostname jumpup.localhost -> http://jumpup.localhost:8083
    {
        std::error_code ec;
        fs::remove(out_url_file, ec);
        write_text_file(xdg_cfg / "jumpup" / "config.toml",
                        "[ui]\nbind = \"jumpup.localhost\"\nport = 8083\n");
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", test_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_APP", "0"},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_EQ(read_text_file(out_url_file), "http://jumpup.localhost:8083\n");
    }

    // Explicit IPv6 loopback [::1] -> http://[::1]:8084
    {
        std::error_code ec;
        fs::remove(out_url_file, ec);
        write_text_file(xdg_cfg / "jumpup" / "config.toml",
                        "[ui]\nbind = \"::1\"\nport = 8084\n");
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", test_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_APP", "0"},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_EQ(read_text_file(out_url_file), "http://[::1]:8084\n");
    }

    // Bare IPv6 fd00::2 -> http://[fd00::2]:8085
    {
        std::error_code ec;
        fs::remove(out_url_file, ec);
        write_text_file(xdg_cfg / "jumpup" / "config.toml",
                        "[ui]\nbind = 'fd00::2'\nport = 8085 # inline comment\n");
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", test_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_APP", "0"},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_EQ(read_text_file(out_url_file), "http://[fd00::2]:8085\n");
    }
}

TEST(PackagingTest, LauncherStandaloneAppWindowAndFallback) {
    const fs::path launcher = fs::path(JUMPUP_PACKAGING_BIN_DIR) / "bin" / "jumpup-launch";
    ScopedTempDir tmp("launcher_app_mode");
    const fs::path base_bin = tmp.path / "base_bin";
    const fs::path stub_bin = tmp.path / "stub_bin";
    const fs::path xdg_cfg = tmp.path / "xdg_cfg";
    const fs::path app_log = tmp.path / "app_launch.log";
    const fs::path xdg_log = tmp.path / "xdg_open.log";
    ASSERT_TRUE(fs::create_directories(base_bin));
    ASSERT_TRUE(fs::create_directories(stub_bin));
    ASSERT_TRUE(fs::create_directories(xdg_cfg / "jumpup"));

    // Build an isolated PATH with POSIX utilities (no system browsers) + stub curl & xdg-open.
    std::error_code ec;
    for (const std::string_view util :
         {"sh", "awk", "dirname", "mkdir", "sleep", "tr", "cat", "rm"}) {
        if (const auto found = find_in_path(util)) {
            fs::create_symlink(*found, base_bin / std::string(util), ec);
            ASSERT_FALSE(ec) << util;
        }
    }
    write_text_file(base_bin / "curl", "#!/bin/sh\nexit 0\n");
    write_text_file(base_bin / "xdg-open",
                    "#!/bin/sh\nprintf 'XDG:%s\\n' \"$1\" >> \"" +
                        xdg_log.string() + "\"\n");
    ASSERT_EQ(::chmod((base_bin / "curl").c_str(), 0755), 0);
    ASSERT_EQ(::chmod((base_bin / "xdg-open").c_str(), 0755), 0);

    write_text_file(xdg_cfg / "jumpup" / "config.toml",
                    "[ui]\nbind = \"127.0.0.1\"\nport = 18130\n");

    const std::string with_browsers_path = stub_bin.string() + ":" + base_bin.string();
    const std::string no_browsers_path = base_bin.string();

    auto write_stub_browser = [&](const std::string& bin_name) {
        write_text_file(
            stub_bin / bin_name,
            "#!/bin/sh\nprintf '%s:%s\\n' \"" + bin_name + "\" \"$*\" >> \"" +
                app_log.string() + "\"\n");
        ASSERT_EQ(::chmod((stub_bin / bin_name).c_str(), 0755), 0);
    };

    // 1. Chromium in PATH + X11 DISPLAY -> --app=http://jumpup.localhost:18130
    {
        fs::remove(app_log, ec);
        fs::remove(xdg_log, ec);
        write_stub_browser("chromium");
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", with_browsers_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""},
             {"JUMPUP_LAUNCH_APP", ""},
             {"DISPLAY", ":99"},
             {"WAYLAND_DISPLAY", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_EQ(read_text_file(app_log),
                  "chromium:--app=http://jumpup.localhost:18130\n");
        EXPECT_FALSE(fs::exists(xdg_log));
        fs::remove(stub_bin / "chromium", ec);
    }

    // 2. Google Chrome in PATH + WAYLAND_DISPLAY -> --app=http://jumpup.localhost:18130
    {
        fs::remove(app_log, ec);
        fs::remove(xdg_log, ec);
        write_stub_browser("google-chrome");
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", with_browsers_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""},
             {"JUMPUP_LAUNCH_APP", ""},
             {"DISPLAY", ""},
             {"WAYLAND_DISPLAY", "wayland-0"}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_EQ(read_text_file(app_log),
                  "google-chrome:--app=http://jumpup.localhost:18130\n");
        EXPECT_FALSE(fs::exists(xdg_log));
        fs::remove(stub_bin / "google-chrome", ec);
    }

    // 3. Brave browser priority + fallback controls (--no-app, JUMPUP_LAUNCH_APP=0, no GUI display)
    write_stub_browser("brave-browser");
    write_stub_browser("chromium");
    {
        fs::remove(app_log, ec);
        fs::remove(xdg_log, ec);
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", with_browsers_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""},
             {"JUMPUP_LAUNCH_APP", ""},
             {"DISPLAY", ":99"},
             {"WAYLAND_DISPLAY", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_EQ(read_text_file(app_log),
                  "brave-browser:--app=http://jumpup.localhost:18130\n");
        EXPECT_FALSE(fs::exists(xdg_log));
    }

    // 4. --no-app forces xdg-open fallback
    {
        fs::remove(app_log, ec);
        fs::remove(xdg_log, ec);
        const auto res = run_cmd_capture(
            {launcher.string(), "--no-app"},
            {{"PATH", with_browsers_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""},
             {"JUMPUP_LAUNCH_APP", "1"},
             {"DISPLAY", ":99"},
             {"WAYLAND_DISPLAY", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_FALSE(fs::exists(app_log));
        EXPECT_EQ(read_text_file(xdg_log), "XDG:http://jumpup.localhost:18130\n");
    }

    // 5. JUMPUP_LAUNCH_APP=0 forces xdg-open fallback
    {
        fs::remove(app_log, ec);
        fs::remove(xdg_log, ec);
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", with_browsers_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""},
             {"JUMPUP_LAUNCH_APP", "0"},
             {"DISPLAY", ":99"},
             {"WAYLAND_DISPLAY", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_FALSE(fs::exists(app_log));
        EXPECT_EQ(read_text_file(xdg_log), "XDG:http://jumpup.localhost:18130\n");
    }

    // 6. No DISPLAY / WAYLAND_DISPLAY falls back to xdg-open
    {
        fs::remove(app_log, ec);
        fs::remove(xdg_log, ec);
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", with_browsers_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""},
             {"JUMPUP_LAUNCH_APP", ""},
             {"DISPLAY", ""},
             {"WAYLAND_DISPLAY", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_FALSE(fs::exists(app_log));
        EXPECT_EQ(read_text_file(xdg_log), "XDG:http://jumpup.localhost:18130\n");
    }

    // 7. No Chromium-family binary in PATH with DISPLAY set falls back to xdg-open
    {
        fs::remove(app_log, ec);
        fs::remove(xdg_log, ec);
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", no_browsers_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""},
             {"JUMPUP_LAUNCH_APP", ""},
             {"DISPLAY", ":99"},
             {"WAYLAND_DISPLAY", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_FALSE(fs::exists(app_log));
        EXPECT_EQ(read_text_file(xdg_log), "XDG:http://jumpup.localhost:18130\n");
    }
}

TEST(PackagingTest, LauncherHelpAndInvalidArguments) {
    const fs::path launcher = fs::path(JUMPUP_PACKAGING_BIN_DIR) / "bin" / "jumpup-launch";
    ScopedTempDir tmp("launcher_args");
    const fs::path stub_bin = tmp.path / "bin";
    const fs::path xdg_open_log = tmp.path / "xdg_open.log";
    ASSERT_TRUE(fs::create_directories(stub_bin));
    write_text_file(stub_bin / "xdg-open",
                    "#!/bin/sh\nprintf 'OPENED:%s\n' \"$1\" >> \"" +
                        xdg_open_log.string() + "\"\n");
    ASSERT_EQ(::chmod((stub_bin / "xdg-open").c_str(), 0755), 0);

    const char* orig_path = std::getenv("PATH");
    const std::string test_path =
        stub_bin.string() + (orig_path != nullptr ? std::string(":") + orig_path : "");

    // --help exits 0 without touching daemon or browser.
    {
        const auto res = run_cmd_capture(
            {launcher.string(), "--help"},
            {{"PATH", test_path}, {"DISPLAY", ""}, {"WAYLAND_DISPLAY", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_NE(res.output.find("Usage: jumpup-launch"), std::string::npos);
        EXPECT_FALSE(fs::exists(xdg_open_log));
    }

    // Unknown option exits non-zero.
    {
        const auto res = run_cmd_capture(
            {launcher.string(), "--no-browser", "--not-a-real-flag"},
            {{"PATH", test_path}, {"DISPLAY", ""}, {"WAYLAND_DISPLAY", ""}});
        EXPECT_NE(res.exit_code, 0);
        EXPECT_FALSE(fs::exists(xdg_open_log));
    }

    // Non-existent .torrent path fails cleanly without opening browser.
    {
        const auto res = run_cmd_capture(
            {launcher.string(), "--no-browser", (tmp.path / "missing.torrent").string()},
            {{"PATH", test_path}, {"DISPLAY", ""}, {"WAYLAND_DISPLAY", ""}});
        EXPECT_NE(res.exit_code, 0);
        EXPECT_NE(res.output.find("not found"), std::string::npos);
        EXPECT_FALSE(fs::exists(xdg_open_log));
    }

    // Remote file:// URI is rejected.
    {
        const auto res = run_cmd_capture(
            {launcher.string(), "--no-browser", "file://remotehost/tmp/a.torrent"},
            {{"PATH", test_path}, {"DISPLAY", ""}, {"WAYLAND_DISPLAY", ""}});
        EXPECT_NE(res.exit_code, 0);
        EXPECT_FALSE(fs::exists(xdg_open_log));
    }
}

TEST(PackagingTest, LauncherMockCurlForwardingAndDaemonStartup) {
    const fs::path launcher = fs::path(JUMPUP_PACKAGING_BIN_DIR) / "bin" / "jumpup-launch";
    ScopedTempDir tmp("launcher_mock");
    const fs::path stub_bin = tmp.path / "bin";
    const fs::path xdg_cfg = tmp.path / "xdg_cfg";
    const fs::path xdg_run = tmp.path / "xdg_run";
    const fs::path xdg_state = tmp.path / "xdg_state";
    ASSERT_TRUE(fs::create_directories(stub_bin));
    ASSERT_TRUE(fs::create_directories(xdg_cfg / "jumpup"));
    ASSERT_TRUE(fs::create_directories(xdg_run / "jumpup"));
    ASSERT_TRUE(fs::create_directories(xdg_state));

    const fs::path curl_args_file = tmp.path / "curl_args.txt";
    const fs::path curl_body_file = tmp.path / "curl_body.json";
    const fs::path xdg_open_log = tmp.path / "xdg_open.log";
    const fs::path zenity_log = tmp.path / "zenity.log";
    const fs::path ready_flag = tmp.path / "daemon_ready.flag";
    const fs::path fail_post_flag = tmp.path / "fail_post.flag";
    const fs::path daemon_args_file = tmp.path / "daemon_args.txt";

    // Mock curl:
    // - If "-o /dev/null" (auth/status probe), succeeds iff ready_flag exists.
    // - Otherwise POSTs: records argv and stdin body, or exits 22 if fail_post_flag exists.
    write_text_file(
        stub_bin / "curl",
        "#!/bin/sh\n"
        "is_probe=0\n"
        "for a in \"$@\"; do\n"
        "  if [ \"$a\" = \"/dev/null\" ]; then is_probe=1; fi\n"
        "done\n"
        "if [ \"$is_probe\" -eq 1 ]; then\n"
        "  if [ -f \"" + ready_flag.string() + "\" ]; then exit 0; fi\n"
        "  exit 7\n"
        "fi\n"
        ": > \"" + curl_args_file.string() + "\"\n"
        "for a in \"$@\"; do\n"
        "  printf '%s\\n' \"$a\" >> \"" + curl_args_file.string() + "\"\n"
        "done\n"
        "cat > \"" + curl_body_file.string() + "\"\n"
        "if [ -f \"" + fail_post_flag.string() + "\" ]; then\n"
        "  printf 'curl: (22) The requested URL returned error: 500\\n' >&2\n"
        "  exit 22\n"
        "fi\n"
        "printf '{\"id\":\"1\"}\\n'\n"
        "exit 0\n");
    write_text_file(stub_bin / "systemctl", "#!/bin/sh\nexit 1\n");
    write_text_file(stub_bin / "xdg-open",
                    "#!/bin/sh\nprintf '%s\\n' \"$1\" > \"" +
                        xdg_open_log.string() + "\"\n");
    write_text_file(stub_bin / "zenity",
                    "#!/bin/sh\nprintf '%s\\n' \"$*\" > \"" +
                        zenity_log.string() + "\"\n");
    ASSERT_EQ(::chmod((stub_bin / "curl").c_str(), 0755), 0);
    ASSERT_EQ(::chmod((stub_bin / "systemctl").c_str(), 0755), 0);
    ASSERT_EQ(::chmod((stub_bin / "xdg-open").c_str(), 0755), 0);
    ASSERT_EQ(::chmod((stub_bin / "zenity").c_str(), 0755), 0);

    const char* orig_path = std::getenv("PATH");
    const std::string test_path =
        stub_bin.string() + (orig_path != nullptr ? std::string(":") + orig_path : "");

    // 1) Ready daemon: magnet URI with special chars + X-JumpUp-Local-Token + --no-browser
    write_text_file(ready_flag, "1");
    write_text_file(xdg_run / "jumpup" / "local.token", "local-tok-abc123\n");
    write_text_file(xdg_cfg / "jumpup" / "config.toml",
                    "[ui]\nbind = \"127.0.0.1\"\nport = 18123\n");

    const std::string special_magnet =
        "magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567"
        "&dn=Ubuntu+24.04+%22LTS%22+%5Ctest%5C&tr=https%3A%2F%2Ftracker.example%2Fannounce";
    {
        const auto res = run_cmd_capture(
            {launcher.string(), "--no-browser", special_magnet},
            {{"PATH", test_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"XDG_RUNTIME_DIR", xdg_run.string()},
             {"XDG_STATE_HOME", xdg_state.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_FALSE(fs::exists(xdg_open_log));

        const std::string cargs = read_text_file(curl_args_file);
        EXPECT_NE(cargs.find("--data-binary\n"), std::string::npos);
        EXPECT_NE(cargs.find("@-\n"), std::string::npos);
        EXPECT_NE(cargs.find("Content-Type: application/json\n"), std::string::npos);
        EXPECT_NE(cargs.find("X-JumpUp-Local-Token: local-tok-abc123\n"),
                  std::string::npos);
        EXPECT_NE(cargs.find("http://127.0.0.1:18123/api/v1/torrents\n"),
                  std::string::npos);

        const std::string cbody = read_text_file(curl_body_file);
        EXPECT_NE(cbody.find("\"magnet_uri\""), std::string::npos);
        EXPECT_EQ(cbody.find('\n'), std::string::npos);
    }

    // 2) LAN bind + ui.auth_token Bearer header + multi-chunk .torrent (>4 KiB, unwrapped base64) + JUMPUP_LAUNCH_NO_BROWSER=1
    write_text_file(xdg_cfg / "jumpup" / "config.toml",
                    "[ui]\nbind = \"192.168.1.50\"\nport = 18124\n"
                    "auth_token = \"lan-config-bearer-secret-99\"\n");
    const fs::path large_torrent = tmp.path / "large.torrent";
    {
        std::string bin_payload;
        bin_payload.reserve(5000);
        for (int i = 0; i < 5000; ++i) {
            bin_payload.push_back(static_cast<char>(i & 0xFF));
        }
        write_text_file(large_torrent, bin_payload);
    }
    {
        const auto res = run_cmd_capture(
            {launcher.string(), large_torrent.string()},
            {{"PATH", test_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"XDG_RUNTIME_DIR", xdg_run.string()},
             {"XDG_STATE_HOME", xdg_state.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_NO_BROWSER", "1"}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_FALSE(fs::exists(xdg_open_log));

        const std::string cargs = read_text_file(curl_args_file);
        EXPECT_NE(cargs.find("Authorization: Bearer lan-config-bearer-secret-99\n"),
                  std::string::npos);
        EXPECT_NE(cargs.find("http://192.168.1.50:18124/api/v1/torrents\n"),
                  std::string::npos);

        const std::string cbody = read_text_file(curl_body_file);
        EXPECT_NE(cbody.find("\"torrent_base64\""), std::string::npos);
        EXPECT_GT(cbody.size(), 6000u);
        EXPECT_EQ(cbody.find('\n'), std::string::npos);
        EXPECT_EQ(cbody.find('\r'), std::string::npos);
    }

    // 3) file:// URI percent-decoding + <config_dir>/{local,ui}.token fallback when XDG_RUNTIME_DIR is unset
    const fs::path encoded_target = tmp.path / "my torrent + caf\xC3\xA9.torrent";
    write_text_file(encoded_target, "d8:announce17:http://a.b/ann4:infod4:name4:teste");
    write_text_file(xdg_cfg / "jumpup" / "local.token", "cfg-dir-local-tok");
    write_text_file(xdg_cfg / "jumpup" / "ui.token", "cfg-dir-ui-tok");
    write_text_file(xdg_cfg / "jumpup" / "config.toml",
                    "[ui]\nbind = \"192.168.1.51\"\nport = 18125\n");
    const std::string file_uri =
        "file://" + tmp.path.string() + "/my%20torrent%20%2B%20caf%C3%A9.torrent";
    {
        const auto res = run_cmd_capture(
            {launcher.string(), "--no-browser", file_uri},
            {{"PATH", test_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"XDG_RUNTIME_DIR", ""},
             {"XDG_STATE_HOME", xdg_state.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        const std::string cargs = read_text_file(curl_args_file);
        EXPECT_NE(cargs.find("X-JumpUp-Local-Token: cfg-dir-local-tok\n"),
                  std::string::npos);
        EXPECT_NE(cargs.find("Authorization: Bearer cfg-dir-ui-tok\n"),
                  std::string::npos);
    }

    // 4) Daemon not running initially -> launcher spawns stub jumpup WITHOUT magnet args and polls /api/v1/auth/status
    std::error_code ec;
    fs::remove(ready_flag, ec);
    fs::remove(xdg_cfg / "jumpup" / "local.token", ec);
    fs::remove(xdg_cfg / "jumpup" / "ui.token", ec);
    fs::copy_file(launcher, stub_bin / "jumpup-launch",
                  fs::copy_options::overwrite_existing);
    ASSERT_EQ(::chmod((stub_bin / "jumpup-launch").c_str(), 0755), 0);
    write_text_file(
        stub_bin / "jumpup",
        "#!/bin/sh\n"
        ": > \"" + daemon_args_file.string() + "\"\n"
        "for a in \"$@\"; do printf '%s\\n' \"$a\" >> \"" + daemon_args_file.string() + "\"; done\n"
        "sleep 0.2\n"
        "mkdir -p \"" + (xdg_run / "jumpup").string() + "\"\n"
        "printf 'spawned-local-tok\\n' > \"" + (xdg_run / "jumpup" / "local.token").string() + "\"\n"
        "printf '1' > \"" + ready_flag.string() + "\"\n"
        "sleep 2\n");
    ASSERT_EQ(::chmod((stub_bin / "jumpup").c_str(), 0755), 0);
    const fs::path custom_cfg = tmp.path / "custom.toml";
    write_text_file(custom_cfg, "[ui]\nbind = \"127.0.0.1\"\nport = 18126\n");
    {
        const auto res = run_cmd_capture(
            {(stub_bin / "jumpup-launch").string(),
             "--no-browser",
             "--config",
             custom_cfg.string(),
             "magnet:?xt=urn:btih:deadbeefdeadbeefdeadbeefdeadbeefdeadbeef"},
            {{"PATH", test_path},
             {"XDG_CONFIG_HOME", xdg_cfg.string()},
             {"XDG_RUNTIME_DIR", xdg_run.string()},
             {"XDG_STATE_HOME", xdg_state.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_TIMEOUT_SEC", "5"},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        const std::string dargs = read_text_file(daemon_args_file);
        EXPECT_NE(dargs.find("--non-interactive\n"), std::string::npos);
        EXPECT_NE(dargs.find("--config\n"), std::string::npos);
        EXPECT_NE(dargs.find(custom_cfg.string() + "\n"), std::string::npos);
        EXPECT_EQ(dargs.find("magnet:"), std::string::npos);
        EXPECT_NE(read_text_file(curl_args_file).find("X-JumpUp-Local-Token: spawned-local-tok\n"),
                  std::string::npos);
    }

    // 5) Submission error with GUI DISPLAY set & --no-browser unset triggers zenity --error and exits non-zero.
    write_text_file(fail_post_flag, "1");
    {
        const auto res = run_cmd_capture(
            {launcher.string(), "--config", custom_cfg.string(),
             "magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567"},
            {{"PATH", test_path},
             {"DISPLAY", ":99"},
             {"XDG_RUNTIME_DIR", xdg_run.string()},
             {"XDG_STATE_HOME", xdg_state.string()},
             {"JUMPUP_LAUNCH_NO_BROWSER", ""}});
        EXPECT_NE(res.exit_code, 0);
        EXPECT_FALSE(fs::exists(xdg_open_log));
        EXPECT_NE(read_text_file(zenity_log).find("--error"), std::string::npos);
    }
}

TEST(PackagingTest, LauncherEndToEndWithLocalPythonHttpServer) {
    const auto py3 = find_in_path("python3");
    const auto real_curl = find_in_path("curl");
    if (!py3.has_value() || !real_curl.has_value()) {
        GTEST_SKIP() << "python3 or curl not available in PATH";
    }

    const fs::path launcher = fs::path(JUMPUP_PACKAGING_BIN_DIR) / "bin" / "jumpup-launch";
    ScopedTempDir tmp("launcher_http");
    const fs::path port_file = tmp.path / "port.txt";
    const fs::path log_file = tmp.path / "requests.jsonl";
    const fs::path server_script = tmp.path / "server.py";
    const fs::path status_code_file = tmp.path / "post_status.txt";
    write_text_file(status_code_file, "200");

    write_text_file(
        server_script,
        "import http.server, json, os, sys\n"
        "port_file, log_file, status_file = sys.argv[1:4]\n"
        "class H(http.server.BaseHTTPRequestHandler):\n"
        "    def log_message(self, *args): pass\n"
        "    def do_GET(self):\n"
        "        if self.path == '/api/v1/auth/status':\n"
        "            body = b'{\"auth_required\":true,\"authenticated\":false}'\n"
        "            self.send_response(200)\n"
        "            self.send_header('Content-Type', 'application/json')\n"
        "            self.send_header('Content-Length', str(len(body)))\n"
        "            self.end_headers()\n"
        "            self.wfile.write(body)\n"
        "            return\n"
        "        self.send_response(404)\n"
        "        self.end_headers()\n"
        "    def do_POST(self):\n"
        "        n = int(self.headers.get('Content-Length', '0'))\n"
        "        raw = self.rfile.read(n).decode('utf-8')\n"
        "        rec = {\n"
        "            'path': self.path,\n"
        "            'content_type': self.headers.get('Content-Type', ''),\n"
        "            'local_token': self.headers.get('X-JumpUp-Local-Token', ''),\n"
        "            'authorization': self.headers.get('Authorization', ''),\n"
        "            'json': json.loads(raw),\n"
        "        }\n"
        "        with open(log_file, 'a', encoding='utf-8') as f:\n"
        "            f.write(json.dumps(rec) + '\\n')\n"
        "        with open(status_file, 'r', encoding='utf-8') as f:\n"
        "            code = int(f.read().strip())\n"
        "        resp = b'{\"id\":\"1\"}' if code == 200 else b'{\"error\":\"denied\"}'\n"
        "        self.send_response(code)\n"
        "        self.send_header('Content-Type', 'application/json')\n"
        "        self.send_header('Content-Length', str(len(resp)))\n"
        "        self.end_headers()\n"
        "        self.wfile.write(resp)\n"
        "srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H)\n"
        "tmp_port = port_file + '.tmp'\n"
        "with open(tmp_port, 'w', encoding='utf-8') as f:\n"
        "    f.write(str(srv.server_address[1]))\n"
        "os.replace(tmp_port, port_file)\n"
        "srv.serve_forever()\n");

    const pid_t srv_pid = ::fork();
    ASSERT_GE(srv_pid, 0);
    if (srv_pid == 0) {
        ::execl(py3->c_str(), py3->c_str(), server_script.c_str(),
                port_file.c_str(), log_file.c_str(), status_code_file.c_str(),
                nullptr);
        ::_exit(127);
    }

    struct ServerGuard {
        pid_t pid;
        ~ServerGuard() {
            if (pid > 0) {
                ::kill(pid, SIGTERM);
                int st = 0;
                ::waitpid(pid, &st, 0);
            }
        }
    } guard{srv_pid};

    std::string port_str;
    for (int i = 0; i < 100; ++i) {
        port_str = read_text_file(port_file);
        if (!port_str.empty()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    ASSERT_FALSE(port_str.empty()) << "Local Python HTTP server did not start";

    const fs::path cfg_path = tmp.path / "config.toml";
    const fs::path xdg_run = tmp.path / "xdg_run";
    ASSERT_TRUE(fs::create_directories(xdg_run / "jumpup"));
    write_text_file(cfg_path,
                    "[ui]\nbind = \"127.0.0.1\"\nport = " + port_str +
                        "\nauth_token = \"e2e-bearer-token-012345\"\n");
    write_text_file(xdg_run / "jumpup" / "local.token", "e2e-local-token-987654\n");

    const fs::path bin_torrent = tmp.path / "multi chunk.torrent";
    std::string expected_bytes;
    expected_bytes.reserve(5120);
    for (int i = 0; i < 5120; ++i) {
        expected_bytes.push_back(static_cast<char>(i & 0xFF));
    }
    write_text_file(bin_torrent, expected_bytes);

    const std::string magnet =
        "magnet:?xt=urn:btih:fedcba9876543210fedcba9876543210fedcba98"
        "&dn=Test+%22Quoted%22+%26+Slash%5C&tr=http%3A%2F%2F127.0.0.1%3A6969%2Fannounce";
    const std::string file_uri =
        "file://" + tmp.path.string() + "/multi%20chunk.torrent";

    const auto res = run_cmd_capture(
        {launcher.string(), "--no-browser", magnet, file_uri},
        {{"JUMPUP_CONFIG", cfg_path.string()},
         {"XDG_RUNTIME_DIR", xdg_run.string()},
         {"JUMPUP_LAUNCH_NO_BROWSER", ""}});
    EXPECT_EQ(res.exit_code, 0) << res.output;

    // Verify with python3 that the server decoded both payloads identically.
    const auto verify_res = run_cmd_capture({
        py3->string(),
        "-c",
        "import base64, json, sys\n"
        "lines = [json.loads(x) for x in open(sys.argv[1], encoding='utf-8') if x.strip()]\n"
        "assert len(lines) == 2, len(lines)\n"
        "for r in lines:\n"
        "    assert r['path'] == '/api/v1/torrents', r\n"
        "    assert r['content_type'] == 'application/json', r\n"
        "    assert r['local_token'] == 'e2e-local-token-987654', r\n"
        "    assert r['authorization'] == 'Bearer e2e-bearer-token-012345', r\n"
        "assert lines[0]['json']['magnet_uri'] == sys.argv[2], lines[0]\n"
        "raw = base64.b64decode(lines[1]['json']['torrent_base64'])\n"
        "assert raw == open(sys.argv[3], 'rb').read(), len(raw)\n",
        log_file.string(),
        magnet,
        bin_torrent.string(),
    });
    EXPECT_EQ(verify_res.exit_code, 0) << verify_res.output;

    // HTTP 401 causes non-zero exit from jumpup-launch.
    write_text_file(status_code_file, "401");
    const auto fail_res = run_cmd_capture(
        {launcher.string(), "--no-browser", "--config", cfg_path.string(), magnet},
        {{"XDG_RUNTIME_DIR", xdg_run.string()},
         {"JUMPUP_CONFIG", ""},
         {"JUMPUP_LAUNCH_NO_BROWSER", ""}});
    EXPECT_NE(fail_res.exit_code, 0);
}

TEST(PackagingTest, DesktopAndXmlValidators) {
    const fs::path pkg_dir(JUMPUP_PACKAGING_BIN_DIR);

    if (const auto dfv = find_in_path("desktop-file-validate")) {
        const auto res = run_cmd_capture(
            {dfv->string(), (pkg_dir / "desktop" / "jumpup.desktop").string()});
        EXPECT_EQ(res.exit_code, 0) << res.output;
    }

    if (const auto xmllint = find_in_path("xmllint")) {
        const auto pol_res = run_cmd_capture(
            {xmllint->string(), "--noout",
             (pkg_dir / "polkit" / "org.jumpup.nethelper.policy").string()});
        EXPECT_EQ(pol_res.exit_code, 0) << pol_res.output;

        const auto svg_res = run_cmd_capture(
            {xmllint->string(), "--noout",
             (pkg_dir / "icons" / "jumpup.svg").string()});
        EXPECT_EQ(svg_res.exit_code, 0) << svg_res.output;
    }
}

TEST(PackagingTest, SystemdUnitsValidateWithSystemdAnalyze) {
    const auto sa = find_in_path("systemd-analyze");
    if (!sa.has_value()) {
        GTEST_SKIP() << "systemd-analyze not found in PATH";
    }

    const fs::path pkg_dir(JUMPUP_PACKAGING_BIN_DIR);
    ScopedTempDir root("systemd_root");

    const fs::path staged_bindir =
        root.path / strip_leading_slash(JUMPUP_INSTALL_BINDIR);
    const fs::path staged_libexecdir =
        root.path / strip_leading_slash(JUMPUP_INSTALL_LIBEXECDIR) / "jumpup";
    const fs::path staged_sysunitdir = root.path / "usr" / "lib" / "systemd" / "system";

    ASSERT_TRUE(fs::create_directories(staged_bindir));
    ASSERT_TRUE(fs::create_directories(staged_libexecdir));
    ASSERT_TRUE(fs::create_directories(staged_sysunitdir));

    write_text_file(staged_bindir / "jumpup", "#!/bin/sh\nexit 0\n");
    write_text_file(staged_libexecdir / "jumpup-nethelper", "#!/bin/sh\nexit 0\n");
    ASSERT_EQ(::chmod((staged_bindir / "jumpup").c_str(), 0755), 0);
    ASSERT_EQ(::chmod((staged_libexecdir / "jumpup-nethelper").c_str(), 0755), 0);

    const fs::path helper_svc = staged_sysunitdir / "jumpup-nethelper.service";
    const fs::path helper_sock = staged_sysunitdir / "jumpup-nethelper.socket";
    const fs::path user_svc = staged_sysunitdir / "jumpup.service";

    fs::copy_file(pkg_dir / "systemd" / "jumpup-nethelper.service", helper_svc,
                  fs::copy_options::overwrite_existing);
    fs::copy_file(pkg_dir / "systemd" / "jumpup-nethelper.socket", helper_sock,
                  fs::copy_options::overwrite_existing);
    fs::copy_file(pkg_dir / "systemd" / "jumpup.service", user_svc,
                  fs::copy_options::overwrite_existing);
    ASSERT_EQ(::chmod(helper_svc.c_str(), 0644), 0);
    ASSERT_EQ(::chmod(helper_sock.c_str(), 0644), 0);
    ASSERT_EQ(::chmod(user_svc.c_str(), 0644), 0);

    const auto res = run_cmd_capture({
        sa->string(),
        "verify",
        "--recursive-errors=no",
        "--root=" + root.path.string(),
        helper_svc.string(),
        helper_sock.string(),
        user_svc.string(),
    });

    if (res.exit_code != 0 &&
        (res.output.find("unrecognized option '--root'") != std::string::npos ||
         res.output.find("Failed to connect to bus") != std::string::npos ||
         res.output.find("Operation not permitted") != std::string::npos)) {
        GTEST_SKIP() << "systemd-analyze verify unsupported in container: "
                     << res.output;
    }

    EXPECT_EQ(res.exit_code, 0) << res.output;
}

TEST(PackagingTest, LauncherTcpProbePositionalArgsAndInjectionSafety) {
    const auto bash_bin = find_in_path("bash");
    if (!bash_bin.has_value()) {
        GTEST_SKIP() << "bash not found in PATH";
    }

    const fs::path launcher =
        fs::path(JUMPUP_PACKAGING_BIN_DIR) / "bin" / "jumpup-launch";
    ScopedTempDir tmp("launcher_tcp_probe");
    const fs::path restricted_bin = tmp.path / "bin";
    const fs::path xdg_cfg = tmp.path / "xdg_cfg";
    const fs::path xdg_state = tmp.path / "xdg_state";
    const fs::path out_url_file = tmp.path / "opened_url.txt";
    const fs::path pwned_file = tmp.path / "pwned_marker";
    ASSERT_TRUE(fs::create_directories(restricted_bin));
    ASSERT_TRUE(fs::create_directories(xdg_cfg / "jumpup"));
    ASSERT_TRUE(fs::create_directories(xdg_state));

    // Populate a PATH with bash and core utilities, intentionally omitting curl & python3.
    std::error_code ec;
    fs::create_symlink(*bash_bin, restricted_bin / "bash", ec);
    ASSERT_FALSE(ec);
    for (const std::string_view util :
         {"awk", "dirname", "mkdir", "sleep", "tr", "nohup", "cat"}) {
        if (const auto found = find_in_path(util)) {
            fs::create_symlink(*found, restricted_bin / std::string(util), ec);
            ASSERT_FALSE(ec) << util;
        }
    }

    write_text_file(restricted_bin / "xdg-open",
                    "#!/bin/sh\nprintf '%s\\n' \"$1\" > \"" +
                        out_url_file.string() + "\"\n");
    write_text_file(restricted_bin / "jumpup", "#!/bin/sh\nexit 1\n");
    ASSERT_EQ(::chmod((restricted_bin / "xdg-open").c_str(), 0755), 0);
    ASSERT_EQ(::chmod((restricted_bin / "jumpup").c_str(), 0755), 0);

    // 1) Real bash /dev/tcp/$1/$2 probe succeeds against a listening loopback socket.
    const int listen_fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    ASSERT_GE(listen_fd, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = 0;
    ASSERT_EQ(::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr), 1);
    ASSERT_EQ(
        ::bind(listen_fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)),
        0);
    ASSERT_EQ(::listen(listen_fd, 4), 0);
    socklen_t addr_len = sizeof(addr);
    ASSERT_EQ(::getsockname(listen_fd, reinterpret_cast<sockaddr*>(&addr),
                            &addr_len),
              0);
    const uint16_t bound_port = ntohs(addr.sin_port);
    ASSERT_NE(bound_port, 0u);

    const fs::path cfg_path = xdg_cfg / "jumpup" / "config.toml";
    write_text_file(cfg_path,
                    "[ui]\nbind = \"127.0.0.1\"\nport = " +
                        std::to_string(bound_port) + "\n");

    const auto ok_res = run_cmd_capture(
        {launcher.string()},
        {{"PATH", restricted_bin.string()},
         {"XDG_CONFIG_HOME", xdg_cfg.string()},
         {"XDG_STATE_HOME", xdg_state.string()},
         {"JUMPUP_CONFIG", ""},
         {"JUMPUP_LAUNCH_APP", "0"},
         {"JUMPUP_LAUNCH_NO_BROWSER", ""}});
    ::close(listen_fd);
    EXPECT_EQ(ok_res.exit_code, 0) << ok_res.output;
    EXPECT_EQ(read_text_file(out_url_file),
              "http://jumpup.localhost:" + std::to_string(bound_port) + "\n");

    // 2) Malicious ui.bind payload must not execute shell commands inside bash -c /dev/tcp probe.
    write_text_file(cfg_path,
                    "[ui]\nbind = \"127.0.0.1/$(touch " + pwned_file.string() +
                        ")\"\nport = 8080\n");
    const auto inj_res = run_cmd_capture(
        {launcher.string(), "--no-browser"},
        {{"PATH", restricted_bin.string()},
         {"XDG_CONFIG_HOME", xdg_cfg.string()},
         {"XDG_STATE_HOME", xdg_state.string()},
         {"JUMPUP_CONFIG", ""},
         {"JUMPUP_LAUNCH_TIMEOUT_SEC", "1"},
         {"JUMPUP_LAUNCH_NO_BROWSER", ""}});
    EXPECT_NE(inj_res.exit_code, 0);
    EXPECT_FALSE(fs::exists(pwned_file))
        << "Shell command injection occurred via bash /dev/tcp probe";
}

bool has_active_systemctl_enable(std::string_view script_text) {
    std::istringstream iss{std::string(script_text)};
    std::string line;
    std::string heredoc_delim;

    while (std::getline(iss, line)) {
        std::string trimmed = line;
        const auto first_non_ws = trimmed.find_first_not_of(" \t");
        if (first_non_ws == std::string::npos) {
            continue;
        }
        trimmed.erase(0, first_non_ws);

        if (!heredoc_delim.empty()) {
            if (trimmed == heredoc_delim) {
                heredoc_delim.clear();
            }
            continue;
        }

        if (trimmed.front() == '#') {
            continue;
        }

        const auto hd_pos = trimmed.find("<<");
        if (hd_pos != std::string::npos) {
            std::string rest = trimmed.substr(hd_pos + 2);
            if (!rest.empty() && rest.front() == '-') {
                rest.erase(0, 1);
            }
            const auto ws = rest.find_first_not_of(" \t");
            if (ws != std::string::npos) {
                rest.erase(0, ws);
                std::string delim;
                for (char ch : rest) {
                    if (ch == '\'' || ch == '"') {
                        continue;
                    }
                    if (ch == ' ' || ch == '\t' || ch == ';') {
                        break;
                    }
                    delim.push_back(ch);
                }
                if (!delim.empty()) {
                    heredoc_delim = delim;
                }
            }
            continue;
        }

        if (trimmed.find("systemctl enable") != std::string::npos) {
            return true;
        }
    }
    return false;
}

TEST(PackagingTest, DistroAndReleaseManifestFilesExist) {
    const fs::path src_dir(JUMPUP_SOURCE_DIR);

    const std::vector<fs::path> required_files = {
        src_dir / "LICENSE",
        src_dir / "cmake" / "packaging.cmake",
        src_dir / "cmake" / "cpack.cmake",
        src_dir / "cmake" / "CPackProjectConfig.cmake.in",
        src_dir / "packaging" / "arch" / "PKGBUILD",
        src_dir / "packaging" / "arch" / "jumpup.install",
        src_dir / "packaging" / "debian" / "control",
        src_dir / "packaging" / "debian" / "rules",
        src_dir / "packaging" / "debian" / "changelog",
        src_dir / "packaging" / "debian" / "copyright",
        src_dir / "packaging" / "debian" / "postinst",
        src_dir / "packaging" / "debian" / "prerm",
        src_dir / "packaging" / "debian" / "postrm",
        src_dir / "packaging" / "rpm" / "jumpup.spec",
        src_dir / "packaging" / "systemd" / "jumpup.sysusers.conf",
        src_dir / "packaging" / "portable" / "build_portable.sh",
        src_dir / "packaging" / "portable" / "install-helper.sh",
        src_dir / "packaging" / "appimage" / "AppRun",
        src_dir / "packaging" / "appimage" / "build_appimage.sh",
        src_dir / ".github" / "workflows" / "release.yml",
        src_dir / "tests" / "packaging" / "verify_packaging.sh",
    };

    for (const auto& f : required_files) {
        ASSERT_TRUE(fs::exists(f)) << "Missing packaging file: " << f;
        ASSERT_TRUE(fs::is_regular_file(f)) << "Not a regular file: " << f;
        EXPECT_FALSE(read_text_file(f).empty()) << "Empty packaging file: " << f;
    }

    const std::vector<fs::path> executable_files = {
        src_dir / "packaging" / "debian" / "rules",
        src_dir / "packaging" / "debian" / "postinst",
        src_dir / "packaging" / "debian" / "prerm",
        src_dir / "packaging" / "debian" / "postrm",
        src_dir / "packaging" / "portable" / "build_portable.sh",
        src_dir / "packaging" / "portable" / "install-helper.sh",
        src_dir / "packaging" / "appimage" / "AppRun",
        src_dir / "packaging" / "appimage" / "build_appimage.sh",
        src_dir / "tests" / "packaging" / "verify_packaging.sh",
    };
    for (const auto& f : executable_files) {
        const auto perms = fs::status(f).permissions();
        EXPECT_NE((perms & fs::perms::owner_exec), fs::perms::none)
            << "Expected executable permission on: " << f;
    }
}

TEST(PackagingTest, DependencyLicenseAndSecurityInvariants) {
    const fs::path src_dir(JUMPUP_SOURCE_DIR);

    const std::string pkg_cmake = read_text_file(src_dir / "cmake" / "packaging.cmake");
    const std::string cpack_cmake = read_text_file(src_dir / "cmake" / "cpack.cmake");
    const std::string cpack_proj =
        read_text_file(src_dir / "cmake" / "CPackProjectConfig.cmake.in");
    const std::string pkgbuild = read_text_file(src_dir / "packaging" / "arch" / "PKGBUILD");
    const std::string arch_install =
        read_text_file(src_dir / "packaging" / "arch" / "jumpup.install");
    const std::string deb_control =
        read_text_file(src_dir / "packaging" / "debian" / "control");
    const std::string deb_rules =
        read_text_file(src_dir / "packaging" / "debian" / "rules");
    const std::string deb_copyright =
        read_text_file(src_dir / "packaging" / "debian" / "copyright");
    const std::string deb_postinst =
        read_text_file(src_dir / "packaging" / "debian" / "postinst");
    const std::string rpm_spec =
        read_text_file(src_dir / "packaging" / "rpm" / "jumpup.spec");
    const std::string helper_installer =
        read_text_file(src_dir / "packaging" / "portable" / "install-helper.sh");

    // Systemd unit/sysusers dir CMake variables + LICENSE installation
    EXPECT_NE(pkg_cmake.find("JUMPUP_SYSTEMD_SYSTEM_UNIT_DIR"), std::string::npos);
    EXPECT_NE(pkg_cmake.find("JUMPUP_SYSTEMD_USER_UNIT_DIR"), std::string::npos);
    EXPECT_NE(pkg_cmake.find("JUMPUP_SYSTEMD_SYSUSERS_DIR"), std::string::npos);
    EXPECT_NE(pkg_cmake.find("jumpup.conf"), std::string::npos);
    EXPECT_NE(pkg_cmake.find("licenses/${PROJECT_NAME}"), std::string::npos);
    EXPECT_NE(pkg_cmake.find("cmake/cpack.cmake"), std::string::npos);

    // CPack contract
    EXPECT_NE(cpack_cmake.find("CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON"), std::string::npos);
    EXPECT_NE(cpack_cmake.find("CPACK_RPM_PACKAGE_LICENSE \"GPL-2.0-only\""),
              std::string::npos);
    EXPECT_NE(cpack_cmake.find("polkitd | policykit-1"), std::string::npos);
    EXPECT_NE(cpack_cmake.find("/usr/lib/sysusers.d"), std::string::npos);
    EXPECT_NE(cpack_proj.find("CPACK_PACKAGING_INSTALL_PREFIX"), std::string::npos);

    // Arch PKGBUILD dependencies & license
    EXPECT_NE(pkgbuild.find("license=('GPL-2.0-only')"), std::string::npos);
    for (const std::string_view dep :
         {"'libtorrent-rasterbar'", "'libmnl'", "'nftables'", "'tomlplusplus'",
          "'polkit'", "'systemd-libs'", "'iproute2'", "'boost-libs'", "'boost'"}) {
        EXPECT_NE(pkgbuild.find(dep), std::string::npos) << "PKGBUILD missing: " << dep;
    }
    EXPECT_NE(pkgbuild.find("-DCMAKE_INSTALL_LIBEXECDIR=lib"), std::string::npos);

    // Debian control, copyright, rules
    for (const std::string_view dep :
         {"libtorrent-rasterbar-dev", "libmnl-dev", "libnftables-dev",
          "libtomlplusplus-dev", "libsystemd-dev", "libboost-dev",
          "${shlibs:Depends}", "polkitd | policykit-1", "pkexec | policykit-1",
          "nftables", "iproute2"}) {
        EXPECT_NE(deb_control.find(dep), std::string::npos)
            << "debian/control missing: " << dep;
    }
    EXPECT_NE(deb_copyright.find("License: GPL-2.0-only"), std::string::npos);
    EXPECT_NE(deb_copyright.find("/usr/share/common-licenses/GPL-2"),
              std::string::npos);
    EXPECT_NE(deb_rules.find("override_dh_installsystemd"), std::string::npos);
    EXPECT_NE(deb_rules.find("dh_installsystemd --no-enable --no-start"),
              std::string::npos);
    EXPECT_NE(deb_rules.find("JUMPUP_SYSTEMD_SYSTEM_UNIT_DIR=lib/systemd/system"),
              std::string::npos);
    EXPECT_NE(deb_rules.find("JUMPUP_SYSTEMD_USER_UNIT_DIR=lib/systemd/user"),
              std::string::npos);
    EXPECT_NE(deb_rules.find("JUMPUP_SYSTEMD_SYSUSERS_DIR=lib/sysusers.d"),
              std::string::npos);

    // Fedora RPM spec
    EXPECT_NE(rpm_spec.find("GPL-2.0-only"), std::string::npos);
    for (const std::string_view dep :
         {"rb_libtorrent-devel", "libmnl-devel", "nftables-devel",
          "tomlplusplus-devel", "boost-devel", "systemd-devel",
          "systemd-rpm-macros", "rb_libtorrent", "libmnl", "nftables",
          "tomlplusplus", "polkit"}) {
        EXPECT_NE(rpm_spec.find(dep), std::string::npos)
            << "jumpup.spec missing: " << dep;
    }
    EXPECT_NE(rpm_spec.find("JUMPUP_SYSTEMD_SYSTEM_UNIT_DIR=lib/systemd/system"),
              std::string::npos);
    EXPECT_NE(rpm_spec.find("JUMPUP_SYSTEMD_USER_UNIT_DIR=lib/systemd/user"),
              std::string::npos);
    EXPECT_NE(rpm_spec.find("JUMPUP_SYSTEMD_SYSUSERS_DIR=lib/sysusers.d"),
              std::string::npos);
    EXPECT_NE(rpm_spec.find("%{_prefix}/lib/sysusers.d/jumpup.conf"),
              std::string::npos);
    EXPECT_NE(rpm_spec.find("%license LICENSE"), std::string::npos);

    // 'jumpup' group provisioning & absence of legacy 0666 socket mode
    for (const std::string_view script :
         {std::string_view(arch_install), std::string_view(deb_postinst),
          std::string_view(rpm_spec), std::string_view(helper_installer)}) {
        EXPECT_NE(script.find("jumpup"), std::string::npos);
        EXPECT_NE(script.find("systemd-sysusers"), std::string::npos);
        EXPECT_NE(script.find("groupadd -r jumpup"), std::string::npos);
        EXPECT_NE(script.find("usermod -aG jumpup"), std::string::npos);
        EXPECT_EQ(script.find("0666"), std::string::npos);
    }
    EXPECT_NE(deb_postinst.find("addgroup --system --quiet jumpup"),
              std::string::npos);

    // Non-force-enable socket invariant (jumpup-nethelper.socket uses SocketGroup=jumpup, SocketMode=0660)
    EXPECT_FALSE(has_active_systemctl_enable(arch_install))
        << "jumpup.install must not force-enable systemd units";
    EXPECT_FALSE(has_active_systemctl_enable(deb_postinst))
        << "debian/postinst must not force-enable systemd units";
    EXPECT_FALSE(has_active_systemctl_enable(helper_installer))
        << "install-helper.sh must not force-enable systemd units";
}

TEST(PackagingTest, ShellScriptSyntaxChecks) {
    const fs::path src_dir(JUMPUP_SOURCE_DIR);

    const std::vector<fs::path> posix_scripts = {
        src_dir / "packaging" / "arch" / "jumpup.install",
        src_dir / "packaging" / "debian" / "postinst",
        src_dir / "packaging" / "debian" / "prerm",
        src_dir / "packaging" / "debian" / "postrm",
        src_dir / "packaging" / "portable" / "build_portable.sh",
        src_dir / "packaging" / "portable" / "install-helper.sh",
        src_dir / "packaging" / "appimage" / "AppRun",
        src_dir / "packaging" / "appimage" / "build_appimage.sh",
    };

    for (const auto& s : posix_scripts) {
        const auto res = run_cmd_capture({"sh", "-n", s.string()});
        EXPECT_EQ(res.exit_code, 0) << "sh -n failed for " << s << ": " << res.output;
    }

    if (const auto bash_bin = find_in_path("bash")) {
        const std::vector<fs::path> bash_scripts = {
            src_dir / "packaging" / "arch" / "PKGBUILD",
            src_dir / "tests" / "packaging" / "verify_packaging.sh",
        };
        for (const auto& s : bash_scripts) {
            const auto res = run_cmd_capture({bash_bin->string(), "-n", s.string()});
            EXPECT_EQ(res.exit_code, 0)
                << "bash -n failed for " << s << ": " << res.output;
        }
    }
}

TEST(PackagingTest, ExitCode77PreservedInLauncherAndAppRun) {
    const fs::path launcher = fs::path(JUMPUP_PACKAGING_BIN_DIR) / "bin" / "jumpup-launch";
    const fs::path apprun_src =
        fs::path(JUMPUP_SOURCE_DIR) / "packaging" / "appimage" / "AppRun";

    // 1) jumpup-launch reaps stub daemon exiting 77 and returns 77 without waiting for timeout.
    {
        ScopedTempDir tmp("launcher_exit77");
        const fs::path stub_bin = tmp.path / "bin";
        const fs::path xdg_state = tmp.path / "xdg_state";
        ASSERT_TRUE(fs::create_directories(stub_bin));
        ASSERT_TRUE(fs::create_directories(xdg_state));

        fs::copy_file(launcher, stub_bin / "jumpup-launch",
                      fs::copy_options::overwrite_existing);
        ASSERT_EQ(::chmod((stub_bin / "jumpup-launch").c_str(), 0755), 0);

        write_text_file(stub_bin / "curl", "#!/bin/sh\nexit 7\n");
        write_text_file(stub_bin / "systemctl", "#!/bin/sh\nexit 1\n");
        write_text_file(stub_bin / "jumpup", "#!/bin/sh\nexit 77\n");
        ASSERT_EQ(::chmod((stub_bin / "curl").c_str(), 0755), 0);
        ASSERT_EQ(::chmod((stub_bin / "systemctl").c_str(), 0755), 0);
        ASSERT_EQ(::chmod((stub_bin / "jumpup").c_str(), 0755), 0);

        const char* orig_path = std::getenv("PATH");
        const std::string test_path =
            stub_bin.string() + (orig_path != nullptr ? std::string(":") + orig_path : "");

        const auto res = run_cmd_capture(
            {(stub_bin / "jumpup-launch").string(), "--no-browser"},
            {{"PATH", test_path},
             {"XDG_CONFIG_HOME", (tmp.path / "cfg").string()},
             {"XDG_STATE_HOME", xdg_state.string()},
             {"JUMPUP_CONFIG", ""},
             {"JUMPUP_LAUNCH_TIMEOUT_SEC", "10"},
             {"DISPLAY", ""},
             {"WAYLAND_DISPLAY", ""}});
        EXPECT_EQ(res.exit_code, 77) << res.output;
        EXPECT_NE(res.output.find("77"), std::string::npos) << res.output;
        EXPECT_NE(res.output.find("CAP_NET_ADMIN"), std::string::npos) << res.output;
    }

    // 2) AppRun preserves exit code 77 for both default launcher and --daemon paths.
    {
        ScopedTempDir tmp("apprun_exit77");
        const fs::path appdir = tmp.path / "AppDir";
        const fs::path usr_bin = appdir / "usr" / "bin";
        const fs::path daemon_args = tmp.path / "daemon_args.txt";
        ASSERT_TRUE(fs::create_directories(usr_bin));

        fs::copy_file(apprun_src, appdir / "AppRun",
                      fs::copy_options::overwrite_existing);
        ASSERT_EQ(::chmod((appdir / "AppRun").c_str(), 0755), 0);

        write_text_file(usr_bin / "jumpup-launch", "#!/bin/sh\nexit 77\n");
        write_text_file(
            usr_bin / "jumpup",
            "#!/bin/sh\nprintf '%s\\n' \"$*\" > \"" + daemon_args.string() +
                "\"\nexit 77\n");
        ASSERT_EQ(::chmod((usr_bin / "jumpup-launch").c_str(), 0755), 0);
        ASSERT_EQ(::chmod((usr_bin / "jumpup").c_str(), 0755), 0);

        const auto help_res = run_cmd_capture(
            {(appdir / "AppRun").string(), "--help"},
            {{"APPDIR", ""}, {"DISPLAY", ""}, {"WAYLAND_DISPLAY", ""}});
        EXPECT_EQ(help_res.exit_code, 0) << help_res.output;
        EXPECT_NE(help_res.output.find("JumpUp AppImage Entrypoint"), std::string::npos);

        const auto launch_77 = run_cmd_capture(
            {(appdir / "AppRun").string(), "--no-browser"},
            {{"APPDIR", ""},
             {"JUMPUP_LAUNCH_NO_BROWSER", "1"},
             {"DISPLAY", ""},
             {"WAYLAND_DISPLAY", ""}});
        EXPECT_EQ(launch_77.exit_code, 77) << launch_77.output;
        EXPECT_NE(launch_77.output.find("FUSE"), std::string::npos) << launch_77.output;
        EXPECT_NE(launch_77.output.find("install-helper.sh"), std::string::npos)
            << launch_77.output;

        const auto daemon_77 = run_cmd_capture(
            {(appdir / "AppRun").string(), "--daemon", "--version"},
            {{"APPDIR", ""},
             {"JUMPUP_LAUNCH_NO_BROWSER", "1"},
             {"DISPLAY", ""},
             {"WAYLAND_DISPLAY", ""}});
        EXPECT_EQ(daemon_77.exit_code, 77) << daemon_77.output;
        EXPECT_EQ(read_text_file(daemon_args), "--version\n");
        EXPECT_NE(daemon_77.output.find("install-helper.sh"), std::string::npos)
            << daemon_77.output;
    }
}

TEST(PackagingTest, ReleaseWorkflowYamlSchemaAndJobs) {
    const auto py3 = find_in_path("python3");
    if (!py3.has_value()) {
        GTEST_SKIP() << "python3 not found in PATH";
    }

    const fs::path workflow =
        fs::path(JUMPUP_SOURCE_DIR) / ".github" / "workflows" / "release.yml";
    ASSERT_TRUE(fs::exists(workflow)) << "Missing release workflow: " << workflow;

    const std::string py_check =
        "import sys\n"
        "try:\n"
        "    import yaml\n"
        "except ImportError:\n"
        "    sys.exit(42)\n"
        "with open(sys.argv[1], 'r', encoding='utf-8') as f:\n"
        "    doc = yaml.safe_load(f)\n"
        "assert isinstance(doc, dict), type(doc)\n"
        "on_cfg = doc.get('on') if 'on' in doc else doc.get(True)\n"
        "assert isinstance(on_cfg, dict), on_cfg\n"
        "assert 'v*' in on_cfg.get('push', {}).get('tags', []), on_cfg\n"
        "assert 'workflow_dispatch' in on_cfg, on_cfg\n"
        "jobs = doc.get('jobs', {})\n"
        "expected_jobs = [\n"
        "    'build-arch',\n"
        "    'build-deb',\n"
        "    'build-rpm',\n"
        "    'build-portable-appimage',\n"
        "    'publish-release',\n"
        "]\n"
        "for j in expected_jobs:\n"
        "    assert j in jobs, f'Missing job {j}'\n"
        "for jname, jbody in jobs.items():\n"
        "    for idx, step in enumerate(jbody.get('steps', [])):\n"
        "        if 'run' in step:\n"
        "            script = step['run']\n"
        "            assert '${{' not in script, f'{jname} step {idx} embeds ${{...}} inside run:'\n"
        "            if step.get('shell') == 'pwsh':\n"
        "                assert '$ErrorActionPreference' in script, f'{jname} step {idx} missing ErrorActionPreference'\n"
        "            else:\n"
        "                assert 'set -euo pipefail' in script, f'{jname} step {idx} missing set -euo pipefail'\n"
        "arch_str = str(jobs['build-arch'])\n"
        "deb_str = str(jobs['build-deb'])\n"
        "rpm_str = str(jobs['build-rpm'])\n"
        "assert 'PKGVER' in arch_str and 'DEB_VERSION' in deb_str\n"
        "assert 'RPM_VERSION' in rpm_str and 'RPM_RELEASE' in rpm_str\n"
        "pub = jobs['publish-release']\n"
        "assert pub.get('permissions', {}).get('contents') == 'write', pub\n"
        "assert set(pub.get('needs', [])) >= {'build-arch', 'build-deb', 'build-rpm', 'build-portable-appimage'}, pub\n"
        "pub_text = str(pub)\n"
        "assert 'SHA256SUMS' in pub_text\n"
        "assert 'softprops/action-gh-release' in pub_text\n"
        "assert 'makepkg' in arch_str\n"
        "assert 'dpkg-buildpackage' in deb_str\n"
        "assert 'rpmbuild' in rpm_str\n"
        "pa_text = str(jobs['build-portable-appimage'])\n"
        "assert 'build_portable.sh' in pa_text\n"
        "assert 'build_appimage.sh' in pa_text\n";

    const auto res = run_cmd_capture({py3->string(), "-c", py_check, workflow.string()});
    if (res.exit_code == 42) {
        GTEST_SKIP() << "Python PyYAML (yaml) module not available";
    }
    EXPECT_EQ(res.exit_code, 0) << res.output;
}

TEST(PackagingTest, InstallHelperHandlesSpacesAndXmlSpecialChars) {
    const fs::path src_dir(JUMPUP_SOURCE_DIR);
    const fs::path pkg_dir(JUMPUP_PACKAGING_BIN_DIR);
    const fs::path installer_src =
        src_dir / "packaging" / "portable" / "install-helper.sh";

    ScopedTempDir tmp("install_helper_special");
    const fs::path bundle = tmp.path / "bundle";
    const fs::path stub_bin = tmp.path / "stub_bin";
    const fs::path out_root = tmp.path / "out_root";
    ASSERT_TRUE(fs::create_directories(bundle / "libexec" / "jumpup"));
    ASSERT_TRUE(fs::create_directories(bundle / "share" / "polkit-1" / "actions"));
    ASSERT_TRUE(fs::create_directories(bundle / "lib" / "systemd" / "system"));
    ASSERT_TRUE(fs::create_directories(bundle / "lib" / "sysusers.d"));
    ASSERT_TRUE(fs::create_directories(stub_bin));
    ASSERT_TRUE(fs::create_directories(out_root));

    fs::copy_file(installer_src, bundle / "install-helper.sh",
                  fs::copy_options::overwrite_existing);
    ASSERT_EQ(::chmod((bundle / "install-helper.sh").c_str(), 0755), 0);

    write_text_file(bundle / "libexec" / "jumpup" / "jumpup-nethelper",
                    "#!/bin/sh\nexit 0\n");
    ASSERT_EQ(
        ::chmod((bundle / "libexec" / "jumpup" / "jumpup-nethelper").c_str(), 0755),
        0);

    fs::copy_file(pkg_dir / "polkit" / "org.jumpup.nethelper.policy",
                  bundle / "share" / "polkit-1" / "actions" /
                      "org.jumpup.nethelper.policy",
                  fs::copy_options::overwrite_existing);
    fs::copy_file(pkg_dir / "systemd" / "jumpup-nethelper.service",
                  bundle / "lib" / "systemd" / "system" /
                      "jumpup-nethelper.service",
                  fs::copy_options::overwrite_existing);
    fs::copy_file(pkg_dir / "systemd" / "jumpup-nethelper.socket",
                  bundle / "lib" / "systemd" / "system" /
                      "jumpup-nethelper.socket",
                  fs::copy_options::overwrite_existing);
    fs::copy_file(pkg_dir / "systemd" / "jumpup.conf",
                  bundle / "lib" / "sysusers.d" / "jumpup.conf",
                  fs::copy_options::overwrite_existing);

    // 1) Dry-run checks for spaces, '&', and rejection of unsafe double-quote prefixes.
    {
        const auto dry_spaces = run_cmd_capture(
            {(bundle / "install-helper.sh").string(), "--dry-run", "--prefix",
             "/tmp/my prefix"});
        EXPECT_EQ(dry_spaces.exit_code, 0) << dry_spaces.output;
        EXPECT_NE(dry_spaces.output.find("/tmp/my prefix/libexec/jumpup/jumpup-nethelper"),
                  std::string::npos);

        const auto dry_amp = run_cmd_capture(
            {(bundle / "install-helper.sh").string(), "--dry-run", "--prefix",
             "/tmp/a&b"});
        EXPECT_EQ(dry_amp.exit_code, 0) << dry_amp.output;
        EXPECT_NE(dry_amp.output.find("/tmp/a&b/libexec/jumpup/jumpup-nethelper"),
                  std::string::npos);

        const auto bad_quote = run_cmd_capture(
            {(bundle / "install-helper.sh").string(), "--dry-run", "--prefix",
             "/tmp/bad\"prefix"});
        EXPECT_NE(bad_quote.exit_code, 0);
    }

    // 2) Full execution using stub 'install' capturing generated files under out_root
    //    (using unshare -Ur if supported on host, else a stub id returning 0).
    const fs::path groupadd_log = tmp.path / "groupadd.log";
    write_text_file(stub_bin / "systemctl", "#!/bin/sh\nexit 0\n");
    write_text_file(stub_bin / "getent", "#!/bin/sh\nexit 2\n");
    write_text_file(stub_bin / "systemd-sysusers", "#!/bin/sh\nexit 0\n");
    write_text_file(stub_bin / "groupadd",
                    "#!/bin/sh\nprintf '%s\\n' \"$*\" >> \"" +
                        groupadd_log.string() + "\"\nexit 0\n");
    write_text_file(
        stub_bin / "install",
        "#!/bin/sh\n"
        "set -eu\n"
        "OUT_ROOT=\"" + out_root.string() + "\"\n"
        "dir_mode=0\n"
        "while [ \"$#\" -gt 0 ]; do\n"
        "  case \"$1\" in\n"
        "    -d) dir_mode=1; shift ;;\n"
        "    -m) shift 2 ;;\n"
        "    *) break ;;\n"
        "  esac\n"
        "done\n"
        "if [ \"$dir_mode\" -eq 1 ]; then\n"
        "  for d in \"$@\"; do mkdir -p \"${OUT_ROOT}${d}\"; done\n"
        "  exit 0\n"
        "fi\n"
        "src=$1\n"
        "dst=$2\n"
        "mkdir -p \"$(dirname -- \"${OUT_ROOT}${dst}\")\"\n"
        "cp \"$src\" \"${OUT_ROOT}${dst}\"\n");
    ASSERT_EQ(::chmod((stub_bin / "systemctl").c_str(), 0755), 0);
    ASSERT_EQ(::chmod((stub_bin / "getent").c_str(), 0755), 0);
    ASSERT_EQ(::chmod((stub_bin / "systemd-sysusers").c_str(), 0755), 0);
    ASSERT_EQ(::chmod((stub_bin / "groupadd").c_str(), 0755), 0);
    ASSERT_EQ(::chmod((stub_bin / "install").c_str(), 0755), 0);

    bool use_unshare = false;
    if (const auto unshare_bin = find_in_path("unshare")) {
        const auto probe = run_cmd_capture({unshare_bin->string(), "-Ur", "true"});
        use_unshare = (probe.exit_code == 0);
    }
    if (!use_unshare) {
        write_text_file(stub_bin / "id", "#!/bin/sh\necho 0\n");
        ASSERT_EQ(::chmod((stub_bin / "id").c_str(), 0755), 0);
    }

    const char* orig_path = std::getenv("PATH");
    const std::string test_path =
        stub_bin.string() + (orig_path != nullptr ? std::string(":") + orig_path : "");

    auto run_installer = [&](const std::string& prefix) -> CmdResult {
        std::error_code ec;
        fs::remove_all(out_root, ec);
        fs::create_directories(out_root, ec);
        if (use_unshare) {
            return run_cmd_capture(
                {"unshare", "-Ur", (bundle / "install-helper.sh").string(),
                 "--prefix", prefix},
                {{"PATH", test_path}});
        }
        return run_cmd_capture(
            {(bundle / "install-helper.sh").string(), "--prefix", prefix},
            {{"PATH", test_path}});
    };

    const fs::path installed_policy =
        out_root / "usr" / "share" / "polkit-1" / "actions" /
        "org.jumpup.nethelper.policy";
    const fs::path installed_service =
        out_root / "usr" / "lib" / "systemd" / "system" /
        "jumpup-nethelper.service";
    const fs::path installed_sysusers =
        out_root / "usr" / "lib" / "sysusers.d" / "jumpup.conf";

    // Spaces in prefix -> quoted ExecStart and unescaped space in Polkit XML
    {
        std::error_code ec;
        fs::remove(groupadd_log, ec);
        const auto res = run_installer("/tmp/my prefix");
        ASSERT_EQ(res.exit_code, 0) << res.output;
        const std::string svc = read_text_file(installed_service);
        const std::string pol = read_text_file(installed_policy);
        EXPECT_NE(svc.find("ExecStart=\"/tmp/my prefix/libexec/jumpup/jumpup-nethelper\" --systemd --idle-exit-sec 30\n"),
                  std::string::npos)
            << svc;
        EXPECT_NE(pol.find("<annotate key=\"org.freedesktop.policykit.exec.path\">/tmp/my prefix/libexec/jumpup/jumpup-nethelper</annotate>"),
                  std::string::npos)
            << pol;
        EXPECT_NE(read_text_file(installed_sysusers).find("g jumpup - -\n"),
                  std::string::npos);
        EXPECT_NE(read_text_file(groupadd_log).find("-r jumpup\n"),
                  std::string::npos);
        if (const auto xmllint = find_in_path("xmllint")) {
            const auto xml_res =
                run_cmd_capture({xmllint->string(), "--noout", installed_policy.string()});
            EXPECT_EQ(xml_res.exit_code, 0) << xml_res.output;
        }
    }

    // '&' in prefix -> '&amp;' in Polkit XML (valid XML), literal '&' inside quoted ExecStart
    {
        const auto res = run_installer("/tmp/a&b");
        ASSERT_EQ(res.exit_code, 0) << res.output;
        const std::string svc = read_text_file(installed_service);
        const std::string pol = read_text_file(installed_policy);
        EXPECT_NE(svc.find("ExecStart=\"/tmp/a&b/libexec/jumpup/jumpup-nethelper\" --systemd --idle-exit-sec 30\n"),
                  std::string::npos)
            << svc;
        EXPECT_NE(pol.find("<annotate key=\"org.freedesktop.policykit.exec.path\">/tmp/a&amp;b/libexec/jumpup/jumpup-nethelper</annotate>"),
                  std::string::npos)
            << pol;
        if (const auto xmllint = find_in_path("xmllint")) {
            const auto xml_res =
                run_cmd_capture({xmllint->string(), "--noout", installed_policy.string()});
            EXPECT_EQ(xml_res.exit_code, 0) << xml_res.output;
        }
    }
}

TEST(PackagingTest, LinuxValidatorsCheckNewCrossPlatformXmlAndPilIcons) {
    const fs::path src_dir(JUMPUP_SOURCE_DIR);
    if (const auto xmllint = find_in_path("xmllint")) {
        for (const auto& xml_path : {
                 src_dir / "packaging" / "windows" / "jumpup.manifest",
                 src_dir / "packaging" / "macos" / "Info.plist.in",
                 src_dir / "packaging" / "macos" / "org.jumpup.daemon.plist.in",
             }) {
            const auto res =
                run_cmd_capture({xmllint->string(), "--noout", xml_path.string()});
            EXPECT_EQ(res.exit_code, 0) << xml_path << ": " << res.output;
        }
    }

    if (const auto py3 = find_in_path("python3")) {
        const auto res = run_cmd_capture({
            py3->string(),
            "-c",
            "import sys\n"
            "try:\n"
            "    from PIL import Image\n"
            "except ImportError:\n"
            "    sys.exit(42)\n"
            "with Image.open(sys.argv[1]) as ico:\n"
            "    assert ico.format == 'ICO', ico.format\n"
            "    assert sorted(ico.info['sizes']) == [(16,16),(24,24),(32,32),(48,48),(64,64),(128,128),(256,256)], ico.info['sizes']\n"
            "with Image.open(sys.argv[2]) as icns:\n"
            "    assert icns.format == 'ICNS', icns.format\n"
            "    assert icns.size == (1024, 1024), icns.size\n",
            (src_dir / "packaging" / "icons" / "jumpup.ico").string(),
            (src_dir / "packaging" / "icons" / "jumpup.icns").string(),
        });
        if (res.exit_code != 42) {
            EXPECT_EQ(res.exit_code, 0) << res.output;
        }
    }
}

#endif  // defined(__linux__)

TEST(PackagingTest, CrossPlatformIconsAreValid) {
    const fs::path src_dir(JUMPUP_SOURCE_DIR);

    // 1) Multi-resolution Windows .ico
    const fs::path ico_path = src_dir / "packaging" / "icons" / "jumpup.ico";
    ASSERT_TRUE(fs::is_regular_file(ico_path)) << "Missing: " << ico_path;
    const auto ico = read_binary_file(ico_path);
    ASSERT_GT(ico.size(), 22u);
    EXPECT_EQ(read_le16(ico, 0), 0u);   // reserved
    EXPECT_EQ(read_le16(ico, 2), 1u);   // ICON type
    const uint16_t ico_count = read_le16(ico, 4);
    EXPECT_EQ(ico_count, 7u);
    ASSERT_GE(ico.size(), 6u + static_cast<std::size_t>(ico_count) * 16u);

    std::set<uint16_t> seen_widths;
    bool found_256_png = false;
    for (uint16_t i = 0; i < ico_count; ++i) {
        const std::size_t dir_off = 6u + static_cast<std::size_t>(i) * 16u;
        const uint8_t w = ico[dir_off];
        const uint8_t h = ico[dir_off + 1];
        EXPECT_EQ(w, h);
        const uint16_t actual_w = (w == 0) ? 256u : static_cast<uint16_t>(w);
        seen_widths.insert(actual_w);
        const uint32_t data_sz = read_le32(ico, dir_off + 8);
        const uint32_t data_off = read_le32(ico, dir_off + 12);
        EXPECT_GT(data_sz, 16u);
        ASSERT_LE(static_cast<uint64_t>(data_off) + data_sz, ico.size());
        if (actual_w == 256u) {
            static constexpr uint8_t kPngSig[8] = {
                0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
            found_256_png =
                std::memcmp(ico.data() + data_off, kPngSig, sizeof(kPngSig)) == 0;
        }
    }
    EXPECT_EQ(seen_widths, (std::set<uint16_t>{16, 24, 32, 48, 64, 128, 256}));
    EXPECT_TRUE(found_256_png);

    // 2) Apple .icns container
    const fs::path icns_path = src_dir / "packaging" / "icons" / "jumpup.icns";
    ASSERT_TRUE(fs::is_regular_file(icns_path)) << "Missing: " << icns_path;
    const auto icns = read_binary_file(icns_path);
    ASSERT_GT(icns.size(), 16u);
    EXPECT_EQ(std::memcmp(icns.data(), "icns", 4), 0);
    EXPECT_EQ(read_be32(icns, 4), icns.size());

    std::set<std::string> seen_chunks;
    std::size_t pos = 8u;
    static constexpr uint8_t kPngSig[8] = {
        0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    while (pos + 8u <= icns.size()) {
        const std::string ctype(reinterpret_cast<const char*>(icns.data() + pos), 4);
        const uint32_t clen = read_be32(icns, pos + 4);
        ASSERT_GT(clen, 16u);
        ASSERT_LE(pos + clen, icns.size());
        EXPECT_EQ(std::memcmp(icns.data() + pos + 8u, kPngSig, sizeof(kPngSig)), 0)
            << "Chunk " << ctype << " missing PNG payload";
        seen_chunks.insert(ctype);
        pos += clen;
    }
    EXPECT_EQ(pos, icns.size());
    EXPECT_EQ(seen_chunks,
              (std::set<std::string>{"icp4", "icp5", "icp6", "ic07", "ic08", "ic09", "ic10"}));
}

TEST(PackagingTest, WindowsAndMacosPackagingTemplatesHaveExpectedContent) {
    const fs::path src_dir(JUMPUP_SOURCE_DIR);

    const std::vector<fs::path> expected = {
        src_dir / "packaging" / "windows" / "jumpup_launch_win.cpp",
        src_dir / "packaging" / "windows" / "jumpup.rc.in",
        src_dir / "packaging" / "windows" / "jumpup.manifest",
        src_dir / "packaging" / "windows" / "install-portable.ps1",
        src_dir / "packaging" / "macos" / "jumpup_launch_mac.mm",
        src_dir / "packaging" / "macos" / "Info.plist.in",
        src_dir / "packaging" / "macos" / "org.jumpup.daemon.plist.in",
    };
    for (const auto& p : expected) {
        ASSERT_TRUE(fs::is_regular_file(p)) << "Missing: " << p;
        EXPECT_FALSE(read_text_file(p).empty()) << "Empty: " << p;
    }

    // macOS must NOT have a privileged jumpup-nethelper plist.
    EXPECT_FALSE(fs::exists(
        src_dir / "packaging" / "macos" / "org.jumpup.nethelper.plist.in"));

    const std::string manifest =
        read_text_file(src_dir / "packaging" / "windows" / "jumpup.manifest");
    EXPECT_NE(manifest.find("PerMonitorV2"), std::string::npos);
    EXPECT_NE(manifest.find("asInvoker"), std::string::npos);
    EXPECT_NE(manifest.find("longPathAware"), std::string::npos);

    const std::string rc =
        read_text_file(src_dir / "packaging" / "windows" / "jumpup.rc.in");
    EXPECT_NE(rc.find("1 ICON"), std::string::npos);
    EXPECT_NE(rc.find("VERSIONINFO"), std::string::npos);
    EXPECT_NE(rc.find("GPL-2.0-only"), std::string::npos);

    const std::string win_launch =
        read_text_file(src_dir / "packaging" / "windows" / "jumpup_launch_win.cpp");
    EXPECT_NE(win_launch.find("WinHttpOpen"), std::string::npos);
    EXPECT_NE(win_launch.find("/api/v1/auth/status"), std::string::npos);
    EXPECT_NE(win_launch.find("/api/v1/torrents"), std::string::npos);
    EXPECT_NE(win_launch.find("CREATE_NO_WINDOW"), std::string::npos);
    EXPECT_NE(win_launch.find("jumpup.localhost"), std::string::npos);
    EXPECT_NE(win_launch.find("--app="), std::string::npos);
    EXPECT_NE(win_launch.find("ShellExecuteW"), std::string::npos);
    EXPECT_EQ(win_launch.find("Origin:"), std::string::npos);

    const std::string ps1 =
        read_text_file(src_dir / "packaging" / "windows" / "install-portable.ps1");
    EXPECT_NE(ps1.find("Software\\Classes\\magnet"), std::string::npos);
    EXPECT_NE(ps1.find("Software\\Classes\\.torrent"), std::string::npos);
    EXPECT_NE(ps1.find("JumpUp.lnk"), std::string::npos);
    EXPECT_NE(ps1.find("jumpup-launch.exe"), std::string::npos);

    const std::string plist =
        read_text_file(src_dir / "packaging" / "macos" / "Info.plist.in");
    EXPECT_NE(plist.find("org.jumpup.client"), std::string::npos);
    EXPECT_NE(plist.find("jumpup.icns"), std::string::npos);
    EXPECT_NE(plist.find("CFBundleURLTypes"), std::string::npos);
    EXPECT_NE(plist.find("<string>magnet</string>"), std::string::npos);
    EXPECT_NE(plist.find("CFBundleDocumentTypes"), std::string::npos);
    EXPECT_NE(plist.find("<string>torrent</string>"), std::string::npos);

    const std::string daemon_plist =
        read_text_file(src_dir / "packaging" / "macos" / "org.jumpup.daemon.plist.in");
    EXPECT_NE(daemon_plist.find("org.jumpup.daemon"), std::string::npos);
    EXPECT_NE(daemon_plist.find("--non-interactive"), std::string::npos);

    const std::string mac_launch =
        read_text_file(src_dir / "packaging" / "macos" / "jumpup_launch_mac.mm");
    EXPECT_NE(mac_launch.find("openURLs:"), std::string::npos);
    EXPECT_NE(mac_launch.find("openFiles:"), std::string::npos);
    EXPECT_NE(mac_launch.find("/api/v1/auth/status"), std::string::npos);
    EXPECT_NE(mac_launch.find("/api/v1/torrents"), std::string::npos);
    EXPECT_NE(mac_launch.find("jumpup.localhost"), std::string::npos);
    EXPECT_NE(mac_launch.find("--app="), std::string::npos);
    EXPECT_NE(mac_launch.find("NSWorkspace"), std::string::npos);
    EXPECT_EQ(mac_launch.find("Origin"), std::string::npos);

    const std::string cpack =
        read_text_file(src_dir / "cmake" / "cpack.cmake");
    EXPECT_NE(cpack.find("NSIS"), std::string::npos);
    EXPECT_NE(cpack.find("DragNDrop"), std::string::npos);
    EXPECT_NE(cpack.find("CPACK_STRIP_FILES"), std::string::npos);
    EXPECT_NE(cpack.find("CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON"), std::string::npos);
    EXPECT_NE(cpack.find("GPL-2.0-only"), std::string::npos);
}

}  // namespace
