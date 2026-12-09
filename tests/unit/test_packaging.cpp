#include <gtest/gtest.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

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
    EXPECT_NE(desktop.find("Exec=" + bindir + "/jumpup-launch\n"), std::string::npos);
    EXPECT_NE(desktop.find("xdg-open http://127.0.0.1:8080"), std::string::npos);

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
    EXPECT_EQ(launcher.find("LD_PRELOAD"), std::string::npos);
}

TEST(PackagingTest, LauncherSyntaxAndUrlNormalization) {
    const fs::path launcher = fs::path(JUMPUP_PACKAGING_BIN_DIR) / "bin" / "jumpup-launch";
    const auto sh_res = run_cmd_capture({"sh", "-n", launcher.string()});
    EXPECT_EQ(sh_res.exit_code, 0) << sh_res.output;

    // Exercise TOML [ui] parsing and wildcard/IPv6 URL normalization with stub curl & xdg-open.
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

    // Default (no config.toml) -> http://127.0.0.1:8080
    {
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", test_path},
             {"XDG_CONFIG_HOME", (tmp.path / "empty_cfg").string()},
             {"HOME", (tmp.path / "empty_home").string()}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_EQ(read_text_file(out_url_file), "http://127.0.0.1:8080\n");
    }

    // Wildcard IPv4 0.0.0.0 -> http://127.0.0.1:9091
    {
        write_text_file(xdg_cfg / "jumpup" / "config.toml",
                        "[ui]\nbind = \"0.0.0.0\"\nport = 9091\n");
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", test_path}, {"XDG_CONFIG_HOME", xdg_cfg.string()}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_EQ(read_text_file(out_url_file), "http://127.0.0.1:9091\n");
    }

    // Wildcard IPv6 :: -> http://[::1]:18080
    {
        write_text_file(xdg_cfg / "jumpup" / "config.toml",
                        "[ui]\nbind = \"::\"\nport = 18080\n");
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", test_path}, {"XDG_CONFIG_HOME", xdg_cfg.string()}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_EQ(read_text_file(out_url_file), "http://[::1]:18080\n");
    }

    // Bare IPv6 fd00::2 -> http://[fd00::2]:8085
    {
        write_text_file(xdg_cfg / "jumpup" / "config.toml",
                        "[ui]\nbind = 'fd00::2'\nport = 8085 # inline comment\n");
        const auto res = run_cmd_capture(
            {launcher.string()},
            {{"PATH", test_path}, {"XDG_CONFIG_HOME", xdg_cfg.string()}});
        EXPECT_EQ(res.exit_code, 0) << res.output;
        EXPECT_EQ(read_text_file(out_url_file), "http://[fd00::2]:8085\n");
    }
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

}  // namespace
