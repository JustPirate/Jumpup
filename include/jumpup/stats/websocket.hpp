#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::stats {

enum class WsOpcode : uint8_t {
    Continuation = 0x0,
    Text = 0x1,
    Binary = 0x2,
    Close = 0x8,
    Ping = 0x9,
    Pong = 0xA
};

struct WsFrame {
    WsOpcode opcode = WsOpcode::Text;
    std::string payload{};
    bool fin = true;

    bool operator==(const WsFrame&) const = default;
};

struct WsDecodeResult {
    enum class Status : uint8_t {
        NeedMoreData = 0,
        FrameReady = 1,
        Error = 2
    };

    Status status = Status::NeedMoreData;
    uint16_t close_code = 1000;
    std::string error_message{};
    std::optional<WsFrame> frame{};
};

// Pure C++20 SHA-1, Base64, and RFC 6455 handshake/frame codecs.
[[nodiscard]] std::array<uint8_t, 20> sha1_digest(std::string_view data);
[[nodiscard]] std::string base64_encode(const uint8_t* data, std::size_t len);
[[nodiscard]] std::string compute_websocket_accept(std::string_view client_key);

// Encodes an unmasked server-to-client RFC 6455 frame.
[[nodiscard]] std::vector<uint8_t> encode_ws_frame(WsOpcode opcode,
                                                   std::string_view payload,
                                                   bool fin = true);

// Encodes a server-to-client RFC 6455 Close frame with big-endian status code.
[[nodiscard]] std::vector<uint8_t> encode_ws_close_frame(
    uint16_t close_code,
    std::string_view reason = {});

// Incremental RFC 6455 frame decoder (enforces masking on client-to-server frames).
class WsFrameDecoder {
public:
    explicit WsFrameDecoder(std::size_t max_frame_bytes = 65536,
                            bool require_masked = true);

    void feed(const uint8_t* data, std::size_t len);
    void feed(std::string_view data);

    [[nodiscard]] WsDecodeResult next_frame();
    void reset() noexcept;

    [[nodiscard]] std::size_t max_frame_bytes() const noexcept {
        return max_frame_bytes_;
    }

private:
    void compact_buffer();

    std::size_t max_frame_bytes_;
    bool require_masked_;
    std::vector<uint8_t> buf_{};
    std::size_t offset_ = 0;

    bool in_fragment_ = false;
    WsOpcode fragment_opcode_ = WsOpcode::Text;
    std::string fragment_buf_{};
};

}  // namespace jumpup::stats
