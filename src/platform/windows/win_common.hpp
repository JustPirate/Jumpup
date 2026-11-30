#pragma once

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

// Exact Windows header ordering required by Microsoft Learn & libtorrent:
// winsock2.h -> ws2tcpip.h -> windows.h -> iphlpapi.h -> icmpapi.h -> fwpmu.h -> rpc.h
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <fwpmu.h>
#include <rpc.h>

#include "jumpup/common/types.hpp"
#include "jumpup/platform/types.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace jumpup::platform::detail::win {

[[nodiscard]] common::Result<void> ensure_winsock_initialized();

[[nodiscard]] int win32_error_to_errno(DWORD err) noexcept;

[[nodiscard]] common::Result<NET_LUID> guid_string_to_luid(
    std::string_view native_id);

[[nodiscard]] common::Result<NET_IFINDEX> luid_to_ifindex(const NET_LUID& luid);

[[nodiscard]] std::string guid_to_upper_string(const GUID& guid);

[[nodiscard]] common::Result<std::string> luid_to_upper_guid_string(
    const NET_LUID& luid);

[[nodiscard]] std::string wide_to_utf8(const wchar_t* wstr);

[[nodiscard]] std::wstring utf8_to_wide(std::string_view utf8);

[[nodiscard]] bool is_process_elevated() noexcept;

}  // namespace jumpup::platform::detail::win

#endif  // _WIN32
