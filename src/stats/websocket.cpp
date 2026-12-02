#include "jumpup/stats/websocket.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace jumpup::stats {

namespace {

constexpr uint32_t rotl32(uint32_t v, unsigned bits) noexcept {
    return (v << bits) | (v >> (32u - bits));
}

void sha1_process_block(const uint8_t block[64], uint32_t state[5]) noexcept {
    uint32_t w[80]{};
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
               (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
               (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
               static_cast<uint32_t>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 80; ++i) {
        w[i] = rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1u);
    }

    uint32_t a = state[0];
    uint32_t b = state[1];
    uint32_t c = state[2];
    uint32_t d = state[3];
    uint32_t e = state[4];

    for (int i = 0; i < 80; ++i) {
        uint32_t f = 0;
        uint32_t k = 0;
        if (i < 20) {
            f = (b & c) | ((~b) & d);
            k = 0x5A827999u;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1u;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDCu;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6u;
        }
        const uint32_t temp = rotl32(a, 5u) + f + e + k + w[i];
        e = d;
        d = c;
        c = rotl32(b, 30u);
        b = a;
        a = temp;
    }

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
}

constexpr bool is_known_opcode(uint8_t op) noexcept {
    return op == 0x0u || op == 0x1u || op == 0x2u || op == 0x8u ||
           op == 0x9u || op == 0xAu;
}

constexpr bool is_control_opcode(uint8_t op) noexcept {
    return op >= 0x8u;
}

WsDecodeResult make_decode_error(uint16_t code, std::string msg) {
    WsDecodeResult res{};
    res.status = WsDecodeResult::Status::Error;
    res.close_code = code;
    res.error_message = std::move(msg);
    return res;
}

}  // namespace

std::array<uint8_t, 20> sha1_digest(std::string_view data) {
    uint32_t state[5]{
        0x67452301u,
        0xEFCDAB89u,
        0x98BADCFEu,
        0x10325476u,
        0xC3D2E1F0u,
    };

    const std::size_t len = data.size();
    const std::size_t full_blocks = len / 64u;
    for (std::size_t i = 0; i < full_blocks; ++i) {
        sha1_process_block(
            reinterpret_cast<const uint8_t*>(data.data() + i * 64u), state);
    }

    uint8_t tail[128]{};
    const std::size_t rem = len % 64u;
    if (rem > 0u) {
        std::memcpy(tail, data.data() + full_blocks * 64u, rem);
    }
    tail[rem] = 0x80u;
    const std::size_t total_tail = (rem < 56u) ? 64u : 128u;
    const uint64_t bit_len = static_cast<uint64_t>(len) * 8ULL;
    for (int i = 0; i < 8; ++i) {
        tail[total_tail - 1u - static_cast<std::size_t>(i)] =
            static_cast<uint8_t>((bit_len >> (i * 8)) & 0xFFu);
    }

    sha1_process_block(tail, state);
    if (total_tail == 128u) {
        sha1_process_block(tail + 64u, state);
    }

    std::array<uint8_t, 20> out{};
    for (int i = 0; i < 5; ++i) {
        out[static_cast<std::size_t>(i * 4)] =
            static_cast<uint8_t>((state[i] >> 24) & 0xFFu);
        out[static_cast<std::size_t>(i * 4 + 1)] =
            static_cast<uint8_t>((state[i] >> 16) & 0xFFu);
        out[static_cast<std::size_t>(i * 4 + 2)] =
            static_cast<uint8_t>((state[i] >> 8) & 0xFFu);
        out[static_cast<std::size_t>(i * 4 + 3)] =
            static_cast<uint8_t>(state[i] & 0xFFu);
    }
    return out;
}

std::string base64_encode(const uint8_t* data, std::size_t len) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (data == nullptr || len == 0u) {
        return {};
    }
    std::string out;
    out.reserve(((len + 2u) / 3u) * 4u);

    for (std::size_t i = 0; i < len; i += 3u) {
        const uint32_t b0 = data[i];
        const bool has_b1 = (i + 1u) < len;
        const bool has_b2 = (i + 2u) < len;
        const uint32_t b1 = has_b1 ? data[i + 1u] : 0u;
        const uint32_t b2 = has_b2 ? data[i + 2u] : 0u;
        const uint32_t triple = (b0 << 16) | (b1 << 8) | b2;

        out.push_back(kAlphabet[(triple >> 18) & 0x3Fu]);
        out.push_back(kAlphabet[(triple >> 12) & 0x3Fu]);
        out.push_back(has_b1 ? kAlphabet[(triple >> 6) & 0x3Fu] : '=');
        out.push_back(has_b2 ? kAlphabet[triple & 0x3Fu] : '=');
    }
    return out;
}

std::string compute_websocket_accept(std::string_view client_key) {
    static constexpr std::string_view kWsGuid =
        "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    std::string combined;
    combined.reserve(client_key.size() + kWsGuid.size());
    combined.append(client_key);
    combined.append(kWsGuid);
    const auto digest = sha1_digest(combined);
    return base64_encode(digest.data(), digest.size());
}

std::vector<uint8_t> encode_ws_frame(WsOpcode opcode,
                                     std::string_view payload,
                                     bool fin) {
    const std::size_t len = payload.size();
    std::vector<uint8_t> frame;
    frame.reserve(10u + len);

    const uint8_t b0 =
        static_cast<uint8_t>((fin ? 0x80u : 0x00u) |
                             (static_cast<uint8_t>(opcode) & 0x0Fu));
    frame.push_back(b0);

    if (len < 126u) {
        frame.push_back(static_cast<uint8_t>(len));
    } else if (len <= 0xFFFFu) {
        frame.push_back(126u);
        frame.push_back(static_cast<uint8_t>((len >> 8) & 0xFFu));
        frame.push_back(static_cast<uint8_t>(len & 0xFFu));
    } else {
        frame.push_back(127u);
        const uint64_t ulen = static_cast<uint64_t>(len);
        for (int shift = 56; shift >= 0; shift -= 8) {
            frame.push_back(static_cast<uint8_t>((ulen >> shift) & 0xFFu));
        }
    }

    frame.insert(frame.end(),
                 reinterpret_cast<const uint8_t*>(payload.data()),
                 reinterpret_cast<const uint8_t*>(payload.data()) + len);
    return frame;
}

std::vector<uint8_t> encode_ws_close_frame(uint16_t close_code,
                                           std::string_view reason) {
    std::string payload;
    const std::size_t max_reason = 123u;
    const std::size_t clipped = std::min(reason.size(), max_reason);
    payload.reserve(2u + clipped);
    payload.push_back(static_cast<char>((close_code >> 8) & 0xFFu));
    payload.push_back(static_cast<char>(close_code & 0xFFu));
    payload.append(reason.data(), clipped);
    return encode_ws_frame(WsOpcode::Close, payload, true);
}

WsFrameDecoder::WsFrameDecoder(std::size_t max_frame_bytes, bool require_masked)
    : max_frame_bytes_(max_frame_bytes), require_masked_(require_masked) {}

void WsFrameDecoder::feed(const uint8_t* data, std::size_t len) {
    if (data == nullptr || len == 0u) {
        return;
    }
    buf_.insert(buf_.end(), data, data + len);
}

void WsFrameDecoder::feed(std::string_view data) {
    if (data.empty()) {
        return;
    }
    feed(reinterpret_cast<const uint8_t*>(data.data()), data.size());
}

void WsFrameDecoder::reset() noexcept {
    buf_.clear();
    offset_ = 0;
    in_fragment_ = false;
    fragment_opcode_ = WsOpcode::Text;
    fragment_buf_.clear();
}

void WsFrameDecoder::compact_buffer() {
    if (offset_ == buf_.size()) {
        buf_.clear();
        offset_ = 0;
        return;
    }
    if (offset_ >= 65536u || offset_ * 2u >= buf_.size()) {
        buf_.erase(buf_.begin(),
                   buf_.begin() + static_cast<std::ptrdiff_t>(offset_));
        offset_ = 0;
    }
}

WsDecodeResult WsFrameDecoder::next_frame() {
    while (true) {
        const std::size_t avail = buf_.size() - offset_;
        if (avail < 2u) {
            compact_buffer();
            return WsDecodeResult{};
        }

        const uint8_t* p = buf_.data() + offset_;
        const uint8_t b0 = p[0];
        const uint8_t b1 = p[1];

        const bool fin = (b0 & 0x80u) != 0u;
        const uint8_t rsv = b0 & 0x70u;
        const uint8_t raw_opcode = b0 & 0x0Fu;

        if (rsv != 0u) {
            return make_decode_error(
                1002, "RFC 6455 reserved bits must be zero");
        }
        if (!is_known_opcode(raw_opcode)) {
            return make_decode_error(
                1002, "unsupported RFC 6455 opcode");
        }

        const bool masked = (b1 & 0x80u) != 0u;
        if (require_masked_ && !masked) {
            return make_decode_error(
                1002, "client-to-server WebSocket frames must be masked");
        }

        const uint8_t len7 = b1 & 0x7Fu;
        std::size_t header_len = 2u;
        uint64_t payload_len = len7;

        if (len7 == 126u) {
            header_len = 4u;
            if (avail < header_len) {
                return WsDecodeResult{};
            }
            payload_len = (static_cast<uint64_t>(p[2]) << 8) |
                          static_cast<uint64_t>(p[3]);
        } else if (len7 == 127u) {
            header_len = 10u;
            if (avail < header_len) {
                return WsDecodeResult{};
            }
            if ((p[2] & 0x80u) != 0u) {
                return make_decode_error(
                    1002, "RFC 6455 64-bit payload length MSB must be zero");
            }
            payload_len = 0u;
            for (int i = 0; i < 8; ++i) {
                payload_len = (payload_len << 8) | static_cast<uint64_t>(p[2 + i]);
            }
        }

        if (is_control_opcode(raw_opcode)) {
            if (!fin) {
                return make_decode_error(
                    1002, "RFC 6455 control frames must not be fragmented");
            }
            if (payload_len > 125u) {
                return make_decode_error(
                    1002, "RFC 6455 control frame payload exceeds 125 bytes");
            }
        }

        if (payload_len > static_cast<uint64_t>(max_frame_bytes_)) {
            return make_decode_error(
                1009, "WebSocket frame exceeds max_frame_bytes");
        }

        const std::size_t mask_len = masked ? 4u : 0u;
        const std::size_t total_len =
            header_len + mask_len + static_cast<std::size_t>(payload_len);
        if (avail < total_len) {
            return WsDecodeResult{};
        }

        const uint8_t* mask_key = p + header_len;
        const uint8_t* payload_ptr = p + header_len + mask_len;
        std::string payload(static_cast<std::size_t>(payload_len), '\0');
        if (masked) {
            for (std::size_t i = 0; i < static_cast<std::size_t>(payload_len);
                 ++i) {
                payload[i] = static_cast<char>(payload_ptr[i] ^ mask_key[i & 3u]);
            }
        } else if (payload_len > 0u) {
            std::memcpy(payload.data(), payload_ptr,
                        static_cast<std::size_t>(payload_len));
        }

        offset_ += total_len;
        compact_buffer();

        const WsOpcode opcode = static_cast<WsOpcode>(raw_opcode);
        if (is_control_opcode(raw_opcode)) {
            WsDecodeResult res{};
            res.status = WsDecodeResult::Status::FrameReady;
            res.frame = WsFrame{opcode, std::move(payload), true};
            return res;
        }

        if (opcode == WsOpcode::Continuation) {
            if (!in_fragment_) {
                return make_decode_error(
                    1002, "unexpected RFC 6455 continuation frame");
            }
            if (fragment_buf_.size() + payload.size() > max_frame_bytes_) {
                return make_decode_error(
                    1009, "fragmented WebSocket message exceeds max_frame_bytes");
            }
            fragment_buf_.append(payload);
            if (fin) {
                in_fragment_ = false;
                WsDecodeResult res{};
                res.status = WsDecodeResult::Status::FrameReady;
                res.frame = WsFrame{
                    fragment_opcode_, std::move(fragment_buf_), true};
                fragment_buf_.clear();
                return res;
            }
            continue;
        }

        // Text or Binary frame.
        if (in_fragment_) {
            return make_decode_error(
                1002, "interleaved data frame during fragmented WebSocket message");
        }
        if (fin) {
            WsDecodeResult res{};
            res.status = WsDecodeResult::Status::FrameReady;
            res.frame = WsFrame{opcode, std::move(payload), true};
            return res;
        }
        in_fragment_ = true;
        fragment_opcode_ = opcode;
        fragment_buf_ = std::move(payload);
    }
}

}  // namespace jumpup::stats
