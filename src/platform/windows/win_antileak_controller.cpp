#ifdef _WIN32

#include "win_common.hpp"
#include "win_internal.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace jumpup::platform::detail {

namespace {

#if defined(__MINGW32__)
#ifndef FWPM_SESSION_FLAG_DYNAMIC
#define FWPM_SESSION_FLAG_DYNAMIC 0x00000001u
#endif

// MinGW-w64's <fwpmu.h> omits several WFP condition/layer GUID definitions that
// are exported from Windows SDK fwpmu.h (Windows Kits 10.0.26100.0).
inline constexpr GUID FWPM_LAYER_ALE_AUTH_CONNECT_V4 = {
    0xc38d57d1u,
    0x05a7u,
    0x4c33u,
    {0x90u, 0x4fu, 0x7fu, 0xbcu, 0xeeu, 0xe6u, 0x0eu, 0x82u}};
inline constexpr GUID FWPM_LAYER_ALE_AUTH_CONNECT_V6 = {
    0x4a72393bu,
    0x319fu,
    0x44bcu,
    {0x84u, 0xc3u, 0xbau, 0x54u, 0xdcu, 0xb3u, 0xb6u, 0xb4u}};
inline constexpr GUID FWPM_CONDITION_IP_REMOTE_ADDRESS = {
    0xb235ae9au,
    0x1d64u,
    0x49b8u,
    {0xa4u, 0x4cu, 0x5fu, 0xf3u, 0xd9u, 0x09u, 0x50u, 0x45u}};
inline constexpr GUID FWPM_CONDITION_IP_LOCAL_INTERFACE = {
    0x4cd62a49u,
    0x59c3u,
    0x4969u,
    {0xb7u, 0xf3u, 0xbdu, 0xa5u, 0xd3u, 0x28u, 0x90u, 0xa4u}};
inline constexpr GUID FWPM_CONDITION_ALE_APP_ID = {
    0xd78e1e87u,
    0x8644u,
    0x4ea5u,
    {0x94u, 0x37u, 0xd8u, 0x09u, 0xecu, 0xefu, 0xc9u, 0x71u}};
#endif

// Deterministic WFP SubLayer GUID for JumpUp anti-leak filters.
// {6D4B8392-5A14-4C9B-9E3E-21F4B9A7C310}
constexpr GUID kJumpUpWfpSubLayerGuid = {
    0x6d4b8392u,
    0x5a14u,
    0x4c9bu,
    {0x9eu, 0x3eu, 0x21u, 0xf4u, 0xb9u, 0xa7u, 0xc3u, 0x10u}};

// Windows Filtering Platform (WFP) anti-leak controller.
// Uses FWPM_SESSION_FLAG_DYNAMIC so filters auto-clean on process exit.
// Requires Administrator (elevated UAC) privileges; returns EACCES otherwise.
class WinAntiLeakController final : public IAntiLeakController {
public:
    explicit WinAntiLeakController(std::string app_executable_path)
        : app_path_(std::move(app_executable_path)) {}

    ~WinAntiLeakController() override {
        std::lock_guard<std::mutex> lock(mutex_);
        close_engine_locked();
    }

    common::Result<AntileakStatus> sync_antileak(
        const AntileakPolicy& policy) override {
        std::lock_guard<std::mutex> lock(mutex_);
        return sync_antileak_locked(policy);
    }

    common::Result<void> disable_interface(
        std::string_view iface_native_id) override {
        const auto valid =
            validate_native_id(iface_native_id, PlatformOs::Windows);
        if (!valid) {
            return valid;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        AntileakPolicy updated = current_policy_;
        std::erase_if(updated.allowed_wans, [&](const AllowedWanBinding& b) {
            return b.native_id == iface_native_id;
        });
        if (std::find(updated.denied_native_ids.begin(),
                      updated.denied_native_ids.end(),
                      iface_native_id) == updated.denied_native_ids.end()) {
            updated.denied_native_ids.emplace_back(iface_native_id);
        }
        const auto res = sync_antileak_locked(updated);
        if (!res) {
            return common::Result<void>::err(res.error());
        }
        return common::Result<void>::ok();
    }

    common::Result<void> teardown() override {
        std::lock_guard<std::mutex> lock(mutex_);
        close_engine_locked();
        current_policy_ = AntileakPolicy{};
        active_ = false;
        return common::Result<void>::ok();
    }

    common::Result<AntileakStatus> status() override {
        std::lock_guard<std::mutex> lock(mutex_);
        return common::Result<AntileakStatus>::ok(build_status_locked());
    }

private:
    common::Result<AntileakStatus> sync_antileak_locked(
        const AntileakPolicy& policy) {
        const auto open_res = ensure_engine_open_locked();
        if (!open_res) {
            return common::Result<AntileakStatus>::err(open_res.error());
        }

        const std::wstring wide_app = resolve_app_path_wide(policy);
        if (wide_app.empty()) {
            return common::Result<AntileakStatus>::err(
                ENOENT,
                "unable to resolve absolute executable path for WFP anti-leak");
        }
        FWP_BYTE_BLOB* app_blob = nullptr;
        DWORD st = ::FwpmGetAppIdFromFileName0(wide_app.c_str(), &app_blob);
        if (st != ERROR_SUCCESS || app_blob == nullptr) {
            return common::Result<AntileakStatus>::err(
                win::win32_error_to_errno(st),
                "FwpmGetAppIdFromFileName0 failed");
        }
        struct BlobGuard {
            FWP_BYTE_BLOB* ptr;
            ~BlobGuard() {
                if (ptr != nullptr) {
                    ::FwpmFreeMemory0(reinterpret_cast<void**>(&ptr));
                }
            }
        } blob_guard{app_blob};

        st = ::FwpmTransactionBegin0(engine_, 0);
        if (st != ERROR_SUCCESS) {
            return common::Result<AntileakStatus>::err(
                win::win32_error_to_errno(st), "FwpmTransactionBegin0 failed");
        }

        bool committed = false;
        const auto abort_on_exit = [&](DWORD err, const char* msg) {
            if (!committed) {
                (void)::FwpmTransactionAbort0(engine_);
            }
            return common::Result<AntileakStatus>::err(
                win::win32_error_to_errno(err),
                (err == ERROR_ACCESS_DENIED || err == 0x8032000Du)
                    ? "Windows WFP anti-leak requires Administrator (elevated UAC) privileges"
                    : msg);
        };

        // Queue removal of previous JumpUp filters; only replace filter_ids_ after
        // FwpmTransactionCommit0 succeeds so an aborted transaction never loses active IDs.
        for (const UINT64 fid : filter_ids_) {
            (void)::FwpmFilterDeleteById0(engine_, fid);
        }
        std::vector<UINT64> next_filter_ids;

        // Keep UINT64 LUID values alive in stable deque storage until AFTER
        // FwpmTransactionCommit0() completes.
        std::deque<UINT64> luid_storage;
        FWP_V4_ADDR_AND_MASK lo_v4{0x7F000000u, 0xFF000000u};
        FWP_V6_ADDR_AND_MASK lo_v6{};
        lo_v6.addr[15] = 1u;
        lo_v6.prefixLength = 128u;

        const auto add_loopback_permit =
            [&](const GUID& layer_key, bool is_v6) -> DWORD {
            FWPM_FILTER_CONDITION0 conds[2]{};
            conds[0].fieldKey = FWPM_CONDITION_ALE_APP_ID;
            conds[0].matchType = FWP_MATCH_EQUAL;
            conds[0].conditionValue.type = FWP_BYTE_BLOB_TYPE;
            conds[0].conditionValue.byteBlob = app_blob;

            conds[1].fieldKey = FWPM_CONDITION_IP_REMOTE_ADDRESS;
            conds[1].matchType = FWP_MATCH_EQUAL;
            if (is_v6) {
                conds[1].conditionValue.type = FWP_V6_ADDR_MASK;
                conds[1].conditionValue.v6AddrMask = &lo_v6;
            } else {
                conds[1].conditionValue.type = FWP_V4_ADDR_MASK;
                conds[1].conditionValue.v4AddrMask = &lo_v4;
            }

            FWPM_FILTER0 f{};
            wchar_t name[] = L"JumpUp Loopback Permit";
            f.displayData.name = name;
            f.layerKey = layer_key;
            f.subLayerKey = kJumpUpWfpSubLayerGuid;
            f.weight.type = FWP_UINT8;
            f.weight.uint8 = 15;
            f.action.type = FWP_ACTION_PERMIT;
            f.numFilterConditions = 2;
            f.filterCondition = conds;

            UINT64 id = 0;
            const DWORD rc = ::FwpmFilterAdd0(engine_, &f, nullptr, &id);
            if (rc == ERROR_SUCCESS) {
                next_filter_ids.push_back(id);
            }
            return rc;
        };

        if (const DWORD rc =
                add_loopback_permit(FWPM_LAYER_ALE_AUTH_CONNECT_V4, false);
            rc != ERROR_SUCCESS) {
            return abort_on_exit(rc, "FwpmFilterAdd0 loopback v4 failed");
        }
        if (const DWORD rc =
                add_loopback_permit(FWPM_LAYER_ALE_AUTH_CONNECT_V6, true);
            rc != ERROR_SUCCESS) {
            return abort_on_exit(rc, "FwpmFilterAdd0 loopback v6 failed");
        }

        const auto add_iface_filter =
            [&](const GUID& layer_key, UINT64 luid_val, FWP_ACTION_TYPE action,
                UINT8 weight, wchar_t* label) -> DWORD {
            luid_storage.push_back(luid_val);
            UINT64* luid_ptr = &luid_storage.back();

            FWPM_FILTER_CONDITION0 conds[2]{};
            conds[0].fieldKey = FWPM_CONDITION_ALE_APP_ID;
            conds[0].matchType = FWP_MATCH_EQUAL;
            conds[0].conditionValue.type = FWP_BYTE_BLOB_TYPE;
            conds[0].conditionValue.byteBlob = app_blob;

            conds[1].fieldKey = FWPM_CONDITION_IP_LOCAL_INTERFACE;
            conds[1].matchType = FWP_MATCH_EQUAL;
            conds[1].conditionValue.type = FWP_UINT64;
            conds[1].conditionValue.uint64 = luid_ptr;

            FWPM_FILTER0 f{};
            f.displayData.name = label;
            f.layerKey = layer_key;
            f.subLayerKey = kJumpUpWfpSubLayerGuid;
            f.weight.type = FWP_UINT8;
            f.weight.uint8 = weight;
            f.action.type = action;
            f.numFilterConditions = 2;
            f.filterCondition = conds;

            UINT64 id = 0;
            const DWORD rc = ::FwpmFilterAdd0(engine_, &f, nullptr, &id);
            if (rc == ERROR_SUCCESS) {
                next_filter_ids.push_back(id);
            }
            return rc;
        };

        wchar_t allow_name[] = L"JumpUp Allow WAN";
        for (const auto& w : policy.allowed_wans) {
            const auto luid_res = win::guid_string_to_luid(w.native_id);
            if (!luid_res) {
                (void)::FwpmTransactionAbort0(engine_);
                return common::Result<AntileakStatus>::err(luid_res.error());
            }
            const UINT64 lv = luid_res.value().Value;
            if (const DWORD rc = add_iface_filter(
                    FWPM_LAYER_ALE_AUTH_CONNECT_V4, lv, FWP_ACTION_PERMIT, 10,
                    allow_name);
                rc != ERROR_SUCCESS) {
                return abort_on_exit(rc, "FwpmFilterAdd0 allow v4 failed");
            }
            if (const DWORD rc = add_iface_filter(
                    FWPM_LAYER_ALE_AUTH_CONNECT_V6, lv, FWP_ACTION_PERMIT, 10,
                    allow_name);
                rc != ERROR_SUCCESS) {
                return abort_on_exit(rc, "FwpmFilterAdd0 allow v6 failed");
            }
        }

        wchar_t deny_name[] = L"JumpUp Deny WAN";
        for (const auto& denied : policy.denied_native_ids) {
            const auto luid_res = win::guid_string_to_luid(denied);
            if (!luid_res) {
                (void)::FwpmTransactionAbort0(engine_);
                return common::Result<AntileakStatus>::err(luid_res.error());
            }
            const UINT64 lv = luid_res.value().Value;
            if (const DWORD rc = add_iface_filter(
                    FWPM_LAYER_ALE_AUTH_CONNECT_V4, lv, FWP_ACTION_BLOCK, 12,
                    deny_name);
                rc != ERROR_SUCCESS) {
                return abort_on_exit(rc, "FwpmFilterAdd0 deny v4 failed");
            }
            if (const DWORD rc = add_iface_filter(
                    FWPM_LAYER_ALE_AUTH_CONNECT_V6, lv, FWP_ACTION_BLOCK, 12,
                    deny_name);
                rc != ERROR_SUCCESS) {
                return abort_on_exit(rc, "FwpmFilterAdd0 deny v6 failed");
            }
        }

        if (policy.strict_unmarked) {
            wchar_t block_all_name[] = L"JumpUp Strict Default Block";
            const auto add_catchall = [&](const GUID& layer_key) -> DWORD {
                FWPM_FILTER_CONDITION0 cond{};
                cond.fieldKey = FWPM_CONDITION_ALE_APP_ID;
                cond.matchType = FWP_MATCH_EQUAL;
                cond.conditionValue.type = FWP_BYTE_BLOB_TYPE;
                cond.conditionValue.byteBlob = app_blob;

                FWPM_FILTER0 f{};
                f.displayData.name = block_all_name;
                f.layerKey = layer_key;
                f.subLayerKey = kJumpUpWfpSubLayerGuid;
                f.weight.type = FWP_UINT8;
                f.weight.uint8 = 1;
                f.action.type = FWP_ACTION_BLOCK;
                f.numFilterConditions = 1;
                f.filterCondition = &cond;

                UINT64 id = 0;
                const DWORD rc = ::FwpmFilterAdd0(engine_, &f, nullptr, &id);
                if (rc == ERROR_SUCCESS) {
                    next_filter_ids.push_back(id);
                }
                return rc;
            };
            if (const DWORD rc = add_catchall(FWPM_LAYER_ALE_AUTH_CONNECT_V4);
                rc != ERROR_SUCCESS) {
                return abort_on_exit(rc, "FwpmFilterAdd0 block-all v4 failed");
            }
            if (const DWORD rc = add_catchall(FWPM_LAYER_ALE_AUTH_CONNECT_V6);
                rc != ERROR_SUCCESS) {
                return abort_on_exit(rc, "FwpmFilterAdd0 block-all v6 failed");
            }
        }

        st = ::FwpmTransactionCommit0(engine_);
        if (st != ERROR_SUCCESS) {
            return abort_on_exit(st, "FwpmTransactionCommit0 failed");
        }
        committed = true;
        filter_ids_ = std::move(next_filter_ids);
        current_policy_ = policy;
        active_ = true;

        return common::Result<AntileakStatus>::ok(build_status_locked());
    }

    common::Result<void> ensure_engine_open_locked() {
        if (engine_ != nullptr) {
            return common::Result<void>::ok();
        }
        FWPM_SESSION0 session{};
        wchar_t sess_name[] = L"JumpUp WFP Dynamic AntiLeak";
        session.displayData.name = sess_name;
        session.flags = FWPM_SESSION_FLAG_DYNAMIC;

        DWORD st = ::FwpmEngineOpen0(nullptr, RPC_C_AUTHN_WINNT, nullptr,
                                     &session, &engine_);
        if (st != ERROR_SUCCESS || engine_ == nullptr) {
            engine_ = nullptr;
            return common::Result<void>::err(
                win::win32_error_to_errno(st),
                (st == ERROR_ACCESS_DENIED || st == 0x8032000Du)
                    ? "Windows WFP anti-leak requires Administrator (elevated UAC) privileges"
                    : "FwpmEngineOpen0 failed");
        }

        FWPM_SUBLAYER0 sublayer{};
        wchar_t sl_name[] = L"JumpUp AntiLeak SubLayer";
        sublayer.subLayerKey = kJumpUpWfpSubLayerGuid;
        sublayer.displayData.name = sl_name;
        sublayer.weight = 0x8000u;

        st = ::FwpmSubLayerAdd0(engine_, &sublayer, nullptr);
        if (st != ERROR_SUCCESS && st != 0x80320009u /* FWP_E_ALREADY_EXISTS */) {
            close_engine_locked();
            return common::Result<void>::err(
                win::win32_error_to_errno(st),
                (st == ERROR_ACCESS_DENIED || st == 0x8032000Du)
                    ? "Windows WFP anti-leak requires Administrator (elevated UAC) privileges"
                    : "FwpmSubLayerAdd0 failed");
        }
        return common::Result<void>::ok();
    }

    void close_engine_locked() noexcept {
        if (engine_ != nullptr) {
            for (const UINT64 fid : filter_ids_) {
                (void)::FwpmFilterDeleteById0(engine_, fid);
            }
            filter_ids_.clear();
            (void)::FwpmSubLayerDeleteByKey0(engine_, &kJumpUpWfpSubLayerGuid);
            ::FwpmEngineClose0(engine_);
            engine_ = nullptr;
        }
    }

    std::wstring resolve_app_path_wide(const AntileakPolicy& policy) const {
        const auto try_abs_utf8 = [](std::string_view utf8) -> std::wstring {
            if (utf8.empty()) {
                return {};
            }
            std::wstring w = win::utf8_to_wide(utf8);
            if (!w.empty() && std::filesystem::path(w).is_absolute()) {
                return w;
            }
            return {};
        };

        if (std::wstring w = try_abs_utf8(policy.app_executable_path);
            !w.empty()) {
            return w;
        }
        if (std::wstring w = try_abs_utf8(app_path_); !w.empty()) {
            return w;
        }

        std::wstring buf(1024u, L'\0');
        while (buf.size() <= 32768u) {
            const DWORD n = ::GetModuleFileNameW(
                nullptr, buf.data(), static_cast<DWORD>(buf.size()));
            if (n == 0u) {
                return L"";
            }
            if (n < buf.size()) {
                buf.resize(n);
                return buf;
            }
            buf.resize(buf.size() * 2u, L'\0');
        }
        return L"";
    }

    AntileakStatus build_status_locked() const {
        AntileakStatus s{};
        s.active = active_;
        s.enforced = active_ && (engine_ != nullptr);
        s.backend_name = "wfp";
        s.detail = s.enforced
                       ? "WFP dynamic ALE_AUTH_CONNECT_V4/V6 filters active"
                       : "WFP anti-leak inactive";
        s.policy = current_policy_;
        return s;
    }

    std::mutex mutex_{};
    std::string app_path_{};
    HANDLE engine_ = nullptr;
    std::vector<UINT64> filter_ids_{};
    AntileakPolicy current_policy_{};
    bool active_ = false;
};

}  // namespace

common::Result<std::unique_ptr<IAntiLeakController>>
create_win_antileak_controller(std::string app_executable_path) {
    return common::Result<std::unique_ptr<IAntiLeakController>>::ok(
        std::make_unique<WinAntiLeakController>(
            std::move(app_executable_path)));
}

}  // namespace jumpup::platform::detail

#endif  // _WIN32
