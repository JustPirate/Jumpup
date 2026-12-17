#pragma once

#include <libtorrent/alert_types.hpp>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/error_code.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/peer_info.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/version.hpp>

#include <cerrno>
#include <cstdint>
#include <optional>
#include <string>

namespace jumpup::lt_compat {

[[nodiscard]] inline lt::tcp::endpoint peer_remote_endpoint(
    const lt::peer_info& p) {
#if LIBTORRENT_VERSION_NUM >= 20100
    return p.remote_endpoint();
#else
    return p.ip;
#endif
}

[[nodiscard]] inline lt::tcp::endpoint peer_local_endpoint(
    const lt::peer_info& p) {
#if LIBTORRENT_VERSION_NUM >= 20100
    return p.local_endpoint();
#else
    return p.local_endpoint;
#endif
}

[[nodiscard]] inline std::optional<lt::tcp::endpoint> peer_alert_tcp_endpoint(
    const lt::peer_alert* pa) {
    if (pa == nullptr) {
        return std::nullopt;
    }
#if LIBTORRENT_VERSION_NUM >= 20100
    if (const auto* tcp_ep =
            std::get_if<lt::aux::noexcept_movable<lt::tcp::endpoint>>(&pa->ep)) {
        return static_cast<lt::tcp::endpoint>(*tcp_ep);
    }
    return std::nullopt;
#else
    return pa->ip;
#endif
}

[[nodiscard]] inline std::int64_t torrent_size_on_disk(
    const lt::torrent_info& ti) {
#if LIBTORRENT_VERSION_NUM >= 20100
    return ti.size_on_disk();
#else
    return ti.total_size();
#endif
}

[[nodiscard]] inline const lt::file_storage& torrent_file_storage(
    const lt::torrent_info& ti) {
#if LIBTORRENT_VERSION_NUM >= 20100
    return ti.layout();
#else
    return ti.files();
#endif
}

[[nodiscard]] inline int torrent_piece_payload_size(
    const lt::torrent_info& ti,
    lt::piece_index_t idx) {
#if LIBTORRENT_VERSION_NUM >= 20100
    return ti.v2() ? ti.layout().piece_size2(idx) : ti.piece_size(idx);
#else
    return ti.v2() ? ti.files().piece_size2(idx) : ti.piece_size(idx);
#endif
}

[[nodiscard]] inline lt::add_torrent_params load_torrent_buffer_compat(
    lt::span<char const> buf,
    lt::error_code& ec) {
    ec.clear();
    try {
        return lt::load_torrent_buffer(buf, lt::load_torrent_limits{});
    } catch (const lt::system_error& ex) {
        ec = ex.code();
        if (!ec) {
            ec = lt::error_code(EINVAL, lt::generic_category());
        }
        return {};
    }
}

[[nodiscard]] inline lt::add_torrent_params load_torrent_file_compat(
    const std::string& path,
    lt::error_code& ec) {
    ec.clear();
    try {
        return lt::load_torrent_file(path, lt::load_torrent_limits{});
    } catch (const lt::system_error& ex) {
        ec = ex.code();
        if (!ec) {
            ec = lt::error_code(EINVAL, lt::generic_category());
        }
        return {};
    }
}

}  // namespace jumpup::lt_compat
