#include "jumpup/route/route_manager.hpp"

#include <cerrno>
#include <memory>
#include <nftables/libnftables.h>
#include <string>
#include <string_view>

namespace jumpup::route {

namespace {

class NftCtxGuard {
public:
    explicit NftCtxGuard(struct nft_ctx* ctx) noexcept : ctx_(ctx) {}
    ~NftCtxGuard() {
        if (ctx_ != nullptr) {
            nft_ctx_free(ctx_);
        }
    }
    NftCtxGuard(const NftCtxGuard&) = delete;
    NftCtxGuard& operator=(const NftCtxGuard&) = delete;

    [[nodiscard]] struct nft_ctx* get() const noexcept { return ctx_; }

private:
    struct nft_ctx* ctx_;
};

int classify_nft_errno(std::string_view err_text) noexcept {
    if (err_text.find("Operation not permitted") != std::string_view::npos) {
        return EPERM;
    }
    if (err_text.find("Permission denied") != std::string_view::npos) {
        return EACCES;
    }
    if (err_text.find("No such file or directory") != std::string_view::npos) {
        return ENOENT;
    }
    return EINVAL;
}

class LibnftablesClient final : public INftablesClient {
public:
    common::Result<std::optional<std::string>> list_antileak_json() override {
        NftCtxGuard ctx(nft_ctx_new(NFT_CTX_DEFAULT));
        if (ctx.get() == nullptr) {
            return common::Result<std::optional<std::string>>::err(
                ENOMEM, "nft_ctx_new failed");
        }
        nft_ctx_output_set_flags(ctx.get(), NFT_CTX_OUTPUT_JSON);
        nft_ctx_buffer_output(ctx.get());
        nft_ctx_buffer_error(ctx.get());

        const std::string cmd =
            "list table inet " + std::string(kAntileakTableName);
        const int rc = nft_run_cmd_from_buffer(ctx.get(), cmd.c_str());
        if (rc == 0) {
            const char* out = nft_ctx_get_output_buffer(ctx.get());
            return common::Result<std::optional<std::string>>::ok(
                std::optional<std::string>(out != nullptr ? out : ""));
        }

        const char* err_raw = nft_ctx_get_error_buffer(ctx.get());
        const std::string err_str = (err_raw != nullptr) ? err_raw : "";
        const int err_no = classify_nft_errno(err_str);
        if (err_no == ENOENT) {
            return common::Result<std::optional<std::string>>::ok(
                std::nullopt);
        }
        return common::Result<std::optional<std::string>>::err(
            err_no, err_str.empty() ? "libnftables list failed" : err_str);
    }

    common::Result<void> execute_script(std::string_view script) override {
        NftCtxGuard ctx(nft_ctx_new(NFT_CTX_DEFAULT));
        if (ctx.get() == nullptr) {
            return common::Result<void>::err(ENOMEM, "nft_ctx_new failed");
        }
        nft_ctx_buffer_output(ctx.get());
        nft_ctx_buffer_error(ctx.get());

        const std::string script_str(script);
        const int rc = nft_run_cmd_from_buffer(ctx.get(), script_str.c_str());
        if (rc == 0) {
            return common::Result<void>::ok();
        }
        const char* err_raw = nft_ctx_get_error_buffer(ctx.get());
        const std::string err_str = (err_raw != nullptr) ? err_raw : "";
        const int err_no = classify_nft_errno(err_str);
        return common::Result<void>::err(
            err_no, err_str.empty() ? "libnftables execution failed" : err_str);
    }
};

}  // namespace

std::unique_ptr<INftablesClient> create_libnftables_client() {
    return std::make_unique<LibnftablesClient>();
}

}  // namespace jumpup::route
