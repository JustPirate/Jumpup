#ifdef _WIN32

#include "win_common.hpp"

#include <cerrno>
#include <cstdio>
#include <mutex>

namespace jumpup::platform::detail::win {

namespace {

std::once_flag g_wsa_once;
int g_wsa_init_err = 0;

void init_wsa_once() noexcept {
    WSADATA wsa{};
    const int rc = ::WSAStartup(MAKEWORD(2, 2), &wsa);
    if (rc != 0) {
        g_wsa_init_err = rc;
    }
}

}  // namespace

common::Result<void> ensure_winsock_initialized() {
    std::call_once(g_wsa_once, init_wsa_once);
    if (g_wsa_init_err != 0) {
        return common::Result<void>::err(
            win32_error_to_errno(static_cast<DWORD>(g_wsa_init_err)),
            "WSAStartup(2.2) failed");
    }
    return common::Result<void>::ok();
}

int win32_error_to_errno(DWORD err) noexcept {
    switch (err) {
        case ERROR_SUCCESS:
            return 0;
        case ERROR_ACCESS_DENIED:
        case WSAEACCES:
        case 0x8032000Du:  // FWP_E_ACCESS_DENIED
            return EACCES;
        case ERROR_NOT_FOUND:
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
            return ENOENT;
        case ERROR_INVALID_PARAMETER:
        case WSAEINVAL:
            return EINVAL;
        case ERROR_ALREADY_EXISTS:
        case ERROR_OBJECT_ALREADY_EXISTS:
            return EEXIST;
        case ERROR_NOT_SUPPORTED:
        case WSAEOPNOTSUPP:
        case WSAENOPROTOOPT:
            return ENOTSUP;
        case WAIT_TIMEOUT:
        case WSAETIMEDOUT:
            return ETIMEDOUT;
        case WSAECONNREFUSED:
            return ECONNREFUSED;
        case WSAENETUNREACH:
            return ENETUNREACH;
        case WSAEHOSTUNREACH:
            return EHOSTUNREACH;
        case WSAENOBUFS:
            return ENOBUFS;
        default:
            return EIO;
    }
}

common::Result<NET_LUID> guid_string_to_luid(std::string_view native_id) {
    const auto valid = validate_native_id(native_id, PlatformOs::Windows);
    if (!valid) {
        return common::Result<NET_LUID>::err(valid.error());
    }
    // Strip '{' and '}' for UuidFromStringA.
    char raw_uuid[37]{};
    for (std::size_t i = 0; i < 36u; ++i) {
        raw_uuid[i] = native_id[i + 1u];
    }
    raw_uuid[36] = '\0';

    GUID guid{};
    const RPC_STATUS rpc =
        ::UuidFromStringA(reinterpret_cast<RPC_CSTR>(raw_uuid), &guid);
    if (rpc != RPC_S_OK) {
        return common::Result<NET_LUID>::err(
            EINVAL, "UuidFromStringA failed for adapter GUID");
    }

    NET_LUID luid{};
    const NETIO_STATUS st = ::ConvertInterfaceGuidToLuid(&guid, &luid);
    if (st != NO_ERROR) {
        return common::Result<NET_LUID>::err(
            win32_error_to_errno(st),
            "ConvertInterfaceGuidToLuid failed");
    }
    return common::Result<NET_LUID>::ok(luid);
}

common::Result<NET_IFINDEX> luid_to_ifindex(const NET_LUID& luid) {
    NET_IFINDEX idx = 0;
    const NETIO_STATUS st = ::ConvertInterfaceLuidToIndex(&luid, &idx);
    if (st != NO_ERROR || idx == 0u) {
        return common::Result<NET_IFINDEX>::err(
            st != NO_ERROR ? win32_error_to_errno(st) : ENODEV,
            "ConvertInterfaceLuidToIndex failed");
    }
    return common::Result<NET_IFINDEX>::ok(idx);
}

std::string guid_to_upper_string(const GUID& guid) {
    char buf[40]{};
    std::snprintf(
        buf, sizeof(buf),
        "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
        static_cast<unsigned long>(guid.Data1),
        static_cast<unsigned int>(guid.Data2),
        static_cast<unsigned int>(guid.Data3),
        static_cast<unsigned int>(guid.Data4[0]),
        static_cast<unsigned int>(guid.Data4[1]),
        static_cast<unsigned int>(guid.Data4[2]),
        static_cast<unsigned int>(guid.Data4[3]),
        static_cast<unsigned int>(guid.Data4[4]),
        static_cast<unsigned int>(guid.Data4[5]),
        static_cast<unsigned int>(guid.Data4[6]),
        static_cast<unsigned int>(guid.Data4[7]));
    return std::string(buf);
}

common::Result<std::string> luid_to_upper_guid_string(const NET_LUID& luid) {
    GUID guid{};
    const NETIO_STATUS st = ::ConvertInterfaceLuidToGuid(&luid, &guid);
    if (st != NO_ERROR) {
        return common::Result<std::string>::err(
            win32_error_to_errno(st),
            "ConvertInterfaceLuidToGuid failed");
    }
    return common::Result<std::string>::ok(guid_to_upper_string(guid));
}

std::string wide_to_utf8(const wchar_t* wstr) {
    if (wstr == nullptr || wstr[0] == L'\0') {
        return {};
    }
    const int needed =
        ::WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) {
        return {};
    }
    std::string out(static_cast<std::size_t>(needed - 1), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed, nullptr,
                          nullptr);
    return out;
}

std::wstring utf8_to_wide(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = ::MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
                          static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

bool is_process_elevated() noexcept {
    SID_IDENTIFIER_AUTHORITY nt_auth = SECURITY_NT_AUTHORITY;
    PSID admin_group = nullptr;
    if (!::AllocateAndInitializeSid(&nt_auth, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                    DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0,
                                    &admin_group)) {
        return false;
    }
    BOOL is_member = FALSE;
    const BOOL ok = ::CheckTokenMembership(nullptr, admin_group, &is_member);
    ::FreeSid(admin_group);
    return ok != FALSE && is_member != FALSE;
}

}  // namespace jumpup::platform::detail::win

#endif  // _WIN32
