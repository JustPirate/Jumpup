#include "jumpup/diag/error_formatter.hpp"

#include <cctype>
#include <cerrno>
#include <string>
#include <string_view>

namespace jumpup::diag {

namespace {

bool contains_ci(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty() || haystack.size() < needle.size()) {
        return false;
    }
    for (std::size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        bool match = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            const auto a = static_cast<unsigned char>(haystack[i + j]);
            const auto b = static_cast<unsigned char>(needle[j]);
            if (std::tolower(a) != std::tolower(b)) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

FriendlyError make_permission_denied() {
#if defined(_WIN32)
    return FriendlyError{
        "permission_denied",
        "Administrator (UAC) permissions are required for Windows Filtering Platform (WFP) anti-leak and route management.",
        "Run JumpUp as Administrator, or continue in standard user mode with per-socket interface binding."};
#elif defined(__APPLE__)
    return FriendlyError{
        "permission_denied",
        "Administrator (root / sudo) permissions are required for macOS PF anti-leak and route-to rules.",
        "Launch JumpUp with sudo (or configure PF permissions), or continue in standard user mode with per-socket interface binding."};
#else
    return FriendlyError{
        "permission_denied",
        "Elevated network-routing helper permissions are required to apply multi-WAN rules.",
        "Approve the Polkit authorization prompt or verify jumpup-nethelper.service / jumpup-nethelper.socket (or CAP_NET_ADMIN)."};
#endif
}

FriendlyError make_disk_full() {
    return FriendlyError{
        "disk_full",
        "Download folder has run out of free disk space.",
        "Free up disk space on the target drive or change Save Directory in Settings."};
}

FriendlyError make_port_in_use() {
    return FriendlyError{
        "port_in_use",
        "The configured listen or Web UI port is already used by another process.",
        "Choose a different port in Settings or stop the conflicting application."};
}

FriendlyError make_path_not_found() {
    return FriendlyError{
        "path_not_found",
        "The specified torrent file or download directory does not exist.",
        "Verify the file or directory path exists, is readable, and its parent folder can be created."};
}

FriendlyError make_nethelper_unavailable() {
#if defined(_WIN32)
    return FriendlyError{
        "nethelper_unavailable",
        "The elevated Windows networking controller is currently unavailable.",
        "Run JumpUp as Administrator for WFP anti-leak enforcement or fall back to standard user mode."};
#elif defined(__APPLE__)
    return FriendlyError{
        "nethelper_unavailable",
        "The elevated macOS PF networking controller is currently unavailable.",
        "Run JumpUp with sudo for PF anti-leak enforcement or fall back to standard user mode."};
#else
    return FriendlyError{
        "nethelper_unavailable",
        "The privileged network-routing helper is currently unreachable.",
        "Check 'systemctl status jumpup-nethelper.socket' or fall back to standard user mode."};
#endif
}

FriendlyError make_mptcp_unsupported() {
#if defined(_WIN32)
    return FriendlyError{
        "mptcp_unsupported",
        "MPTCP (IPPROTO_MPTCP) is not supported on Windows.",
        "Standard Multi-WAN torrenting continues to work normally via per-interface socket binding."};
#elif defined(__APPLE__)
    return FriendlyError{
        "mptcp_unsupported",
        "MPTCP (IPPROTO_MPTCP) is not supported on macOS.",
        "Standard Multi-WAN torrenting continues to work normally via per-interface socket binding."};
#else
    return FriendlyError{
        "mptcp_unsupported",
        "Linux MPTCP kernel support (>= 5.6) is unavailable on this system.",
        "Standard Multi-WAN torrenting continues to work normally without MPTCP."};
#endif
}

bool is_token_char(char ch) noexcept {
    const auto uch = static_cast<unsigned char>(ch);
    return std::isalnum(uch) != 0 || ch == '_';
}

bool has_generic_errno_token(std::string_view msg) noexcept {
    std::size_t i = 0;
    while (i < msg.size()) {
        if (!is_token_char(msg[i])) {
            ++i;
            continue;
        }
        const std::size_t start = i;
        while (i < msg.size() && is_token_char(msg[i])) {
            ++i;
        }
        const std::size_t len = i - start;
        if (len >= 3u && msg[start] == 'E') {
            bool all_errno_chars = true;
            for (std::size_t k = start + 1u; k < i; ++k) {
                const char c = msg[k];
                const bool ok =
                    (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') ||
                    c == '_';
                if (!ok) {
                    all_errno_chars = false;
                    break;
                }
            }
            if (all_errno_chars) {
                return true;
            }
        }
    }
    return false;
}

bool is_raw_errno_jargon(std::string_view msg) noexcept {
    if (msg.empty()) {
        return true;
    }
    return contains_ci(msg, "errno") ||
           contains_ci(msg, "strerror") ||
           contains_ci(msg, "eagain") ||
           contains_ci(msg, "epipe") ||
           contains_ci(msg, "eacces") ||
           contains_ci(msg, "eperm") ||
           contains_ci(msg, "enospc") ||
           contains_ci(msg, "enoent") ||
           contains_ci(msg, "eaddrinuse") ||
           has_generic_errno_token(msg);
}

}  // namespace

FriendlyError translate_error(int err_no,
                              std::string_view raw_message,
                              std::string_view context) noexcept {
    try {
        // 1. Disk full (ENOSPC / EDQUOT / explicit disk_full hint)
        if (err_no == ENOSPC
#ifdef EDQUOT
            || err_no == EDQUOT
#endif
            || contains_ci(raw_message, "disk_full") ||
            contains_ci(raw_message, "no space left") ||
            contains_ci(context, "disk_full")) {
            return make_disk_full();
        }

        // 2. MPTCP unsupported (when context or message relates to mptcp)
        const bool is_mptcp_ctx =
            contains_ci(context, "mptcp") || contains_ci(raw_message, "mptcp");
        if (is_mptcp_ctx &&
            (err_no == EAFNOSUPPORT || err_no == EOPNOTSUPP || err_no == ENOTSUP
#ifdef ENOPROTOOPT
             || err_no == ENOPROTOOPT
#endif
             )) {
            return make_mptcp_unsupported();
        }

        // 3. Nethelper unreachable (check connection errors before raw_message "nethelper" permission rule)
        const bool is_nethelper_ctx =
            contains_ci(context, "nethelper") || contains_ci(raw_message, "nethelper");
        if (is_nethelper_ctx &&
            (err_no == ECONNREFUSED || err_no == ETIMEDOUT || err_no == ENOTCONN ||
             err_no == EPIPE || (contains_ci(context, "nethelper") && err_no == ENOENT))) {
            return make_nethelper_unavailable();
        }

        // 4. Permission / privilege / Polkit / CAP_NET_ADMIN errors
        if (err_no == EPERM || err_no == EACCES || err_no == EROFS ||
            contains_ci(raw_message, "polkit") ||
            contains_ci(raw_message, "nethelper") ||
            contains_ci(raw_message, "cap_net_admin") ||
            contains_ci(raw_message, "permission denied") ||
            contains_ci(raw_message, "operation not permitted")) {
            return make_permission_denied();
        }

        // 5. Port already in use
        if (err_no == EADDRINUSE) {
            return make_port_in_use();
        }

        // 6. Missing file or directory
        if (err_no == ENOENT || err_no == ENOTDIR) {
            return make_path_not_found();
        }

        // 7. Generic timeout / connection / route / invalid input fallbacks
        if (err_no == ETIMEDOUT) {
            return FriendlyError{
                "timed_out",
                "The operation timed out before receiving a response.",
                "Check your network connection and try again."};
        }
        if (err_no == ECONNREFUSED || err_no == ENOTCONN) {
            return FriendlyError{
                "connection_failed",
                "Could not connect to the requested service.",
                "Verify the service is running and reachable."};
        }
        if (err_no == ENETUNREACH || err_no == EHOSTUNREACH) {
            return FriendlyError{
                "network_unreachable",
                "No active network route is available to reach the destination.",
                "Verify at least one WAN interface is enabled and online."};
        }
        if (err_no == EIO) {
            return FriendlyError{
                "io_error",
                "An input/output error occurred while reading or writing data.",
                "Check disk health, permissions, and storage availability, then try again."};
        }
        if (err_no == EBUSY) {
            return FriendlyError{
                "resource_busy",
                "The requested file or resource is currently busy.",
                "Close any process locking the file or resource and try again."};
        }
        if (err_no == EISDIR) {
            return FriendlyError{
                "is_directory",
                "Expected a file path, but a directory was found at that location.",
                "Verify the configured path points to a file rather than a directory."};
        }
        if (err_no == EINVAL) {
            std::string summary =
                !is_raw_errno_jargon(raw_message)
                    ? std::string(raw_message)
                    : std::string("The provided setting or request value is invalid.");
            return FriendlyError{
                "invalid_input",
                std::move(summary),
                "Check the entered values and try again."};
        }

        std::string fallback_summary =
            !is_raw_errno_jargon(raw_message)
                ? std::string(raw_message)
                : std::string("The requested operation could not be completed.");
        return FriendlyError{
            "operation_failed",
            std::move(fallback_summary),
            "Check JumpUp diagnostics or logs and try again."};
    } catch (...) {
        return FriendlyError{"operation_failed",
                             "The requested operation could not be completed.",
                             "Check JumpUp diagnostics or logs and try again."};
    }
}

FriendlyError translate_ui_error(std::string_view code,
                                 std::string_view raw_message) noexcept {
    try {
        if (code == "auth_required") {
            return FriendlyError{
                "auth_required",
                "Authentication is required to access the JumpUp Web UI.",
                "Sign in with your username and password or enter your JumpUp API token."};
        }
        if (code == "invalid_credentials") {
            return FriendlyError{
                "invalid_credentials",
                "The provided username, password, or access token was rejected.",
                "Verify your credentials (or inspect your ui.token file) and try again."};
        }
        if (code == "csrf_invalid") {
            return FriendlyError{
                "csrf_invalid",
                "Security verification (CSRF token) failed for this request.",
                "Refresh the dashboard page and retry the action."};
        }
        if (code == "invalid_host") {
            return FriendlyError{
                "invalid_host",
                "The request Host header is not allowed for this JumpUp server.",
                "Open JumpUp using its configured bind address or an allowed origin."};
        }
        if (code == "invalid_origin") {
            return FriendlyError{
                "invalid_origin",
                "Cross-origin access to JumpUp was blocked for security.",
                "Open JumpUp directly from the dashboard or add your proxy URL to ui.allowed_origins."};
        }
        if (code == "unsupported_media_type") {
            return FriendlyError{
                "unsupported_media_type",
                "The request content format is not supported by this endpoint.",
                "Send a JSON payload with Content-Type: application/json."};
        }
        if (code == "rate_limited") {
            return FriendlyError{
                "rate_limited",
                "Too many failed sign-in attempts were made from this address.",
                "Wait 30 seconds before trying to sign in again."};
        }
        if (code == "invalid_torrent") {
            return FriendlyError{
                "invalid_torrent",
                "The selected torrent file or magnet link could not be parsed.",
                "Verify the .torrent file is valid or that the magnet link starts with 'magnet:?xt='."};
        }
        if (code == "disk_full") {
            return make_disk_full();
        }
        if (code == "permission_denied") {
            return make_permission_denied();
        }
        if (code == "port_in_use") {
            return make_port_in_use();
        }
        if (code == "path_not_found") {
            return make_path_not_found();
        }
        if (code == "nethelper_unavailable") {
            return make_nethelper_unavailable();
        }
        if (code == "mptcp_unsupported") {
            return make_mptcp_unsupported();
        }

        std::string out_code =
            code.empty() ? std::string("unknown_error") : std::string(code);
        std::string summary =
            !is_raw_errno_jargon(raw_message)
                ? std::string(raw_message)
                : std::string("An unexpected error occurred while processing the request.");
        return FriendlyError{
            std::move(out_code),
            std::move(summary),
            "Check your settings and the JumpUp diagnostics panel for details."};
    } catch (...) {
        return FriendlyError{"unknown_error",
                             "An unexpected error occurred while processing the request.",
                             "Check your settings and the JumpUp diagnostics panel for details."};
    }
}

}  // namespace jumpup::diag
