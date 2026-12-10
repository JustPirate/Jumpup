#include "jumpup/common/crypto.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstring>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace jumpup::common::crypto {

namespace {

constexpr std::array<uint32_t, 64> kSha256K = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

constexpr uint32_t rotr32(uint32_t x, uint32_t n) noexcept {
    return (x >> n) | (x << (32u - n));
}

void secure_zero(void* ptr, std::size_t len) noexcept {
    volatile uint8_t* p = static_cast<volatile uint8_t*>(ptr);
    for (std::size_t i = 0; i < len; ++i) {
        p[i] = 0u;
    }
}

struct Sha256State {
    uint32_t state[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
    };
    uint64_t total_bytes = 0;
    uint8_t buffer[64]{};
    std::size_t buffer_len = 0;

    void transform(const uint8_t block[64]) noexcept {
        uint32_t w[64]{};
        for (std::size_t i = 0; i < 16u; ++i) {
            w[i] = (static_cast<uint32_t>(block[i * 4u]) << 24) |
                   (static_cast<uint32_t>(block[i * 4u + 1u]) << 16) |
                   (static_cast<uint32_t>(block[i * 4u + 2u]) << 8) |
                   static_cast<uint32_t>(block[i * 4u + 3u]);
        }
        for (std::size_t i = 16u; i < 64u; ++i) {
            const uint32_t s0 =
                rotr32(w[i - 15u], 7u) ^ rotr32(w[i - 15u], 18u) ^ (w[i - 15u] >> 3);
            const uint32_t s1 =
                rotr32(w[i - 2u], 17u) ^ rotr32(w[i - 2u], 19u) ^ (w[i - 2u] >> 10);
            w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
        }

        uint32_t a = state[0];
        uint32_t b = state[1];
        uint32_t c = state[2];
        uint32_t d = state[3];
        uint32_t e = state[4];
        uint32_t f = state[5];
        uint32_t g = state[6];
        uint32_t h = state[7];

        for (std::size_t i = 0; i < 64u; ++i) {
            const uint32_t S1 = rotr32(e, 6u) ^ rotr32(e, 11u) ^ rotr32(e, 25u);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t temp1 = h + S1 + ch + kSha256K[i] + w[i];
            const uint32_t S0 = rotr32(a, 2u) ^ rotr32(a, 13u) ^ rotr32(a, 22u);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = S0 + maj;

            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
        state[5] += f;
        state[6] += g;
        state[7] += h;
        secure_zero(w, sizeof(w));
    }

    void update(const uint8_t* data, std::size_t len) noexcept {
        if (len == 0u || data == nullptr) {
            return;
        }
        total_bytes += static_cast<uint64_t>(len);
        std::size_t offset = 0;
        if (buffer_len > 0u) {
            const std::size_t take = std::min(64u - buffer_len, len);
            std::memcpy(buffer + buffer_len, data, take);
            buffer_len += take;
            offset += take;
            if (buffer_len == 64u) {
                transform(buffer);
                buffer_len = 0u;
            }
        }
        while (offset + 64u <= len) {
            transform(data + offset);
            offset += 64u;
        }
        if (offset < len) {
            const std::size_t rem = len - offset;
            std::memcpy(buffer, data + offset, rem);
            buffer_len = rem;
        }
    }

    std::array<uint8_t, 32> finalize() noexcept {
        const uint64_t bit_len = total_bytes * 8ULL;
        const uint8_t one = 0x80u;
        update(&one, 1u);

        if (buffer_len > 56u) {
            std::memset(buffer + buffer_len, 0, 64u - buffer_len);
            transform(buffer);
            buffer_len = 0u;
        }
        std::memset(buffer + buffer_len, 0, 56u - buffer_len);
        for (std::size_t i = 0; i < 8u; ++i) {
            buffer[56u + i] = static_cast<uint8_t>((bit_len >> (56u - i * 8u)) & 0xFFu);
        }
        transform(buffer);

        std::array<uint8_t, 32> digest{};
        for (std::size_t i = 0; i < 8u; ++i) {
            digest[i * 4u] = static_cast<uint8_t>((state[i] >> 24) & 0xFFu);
            digest[i * 4u + 1u] = static_cast<uint8_t>((state[i] >> 16) & 0xFFu);
            digest[i * 4u + 2u] = static_cast<uint8_t>((state[i] >> 8) & 0xFFu);
            digest[i * 4u + 3u] = static_cast<uint8_t>(state[i] & 0xFFu);
        }
        return digest;
    }
};

struct HmacSha256Ctx {
    Sha256State ipad_base;
    Sha256State opad_base;

    explicit HmacSha256Ctx(std::string_view key) noexcept {
        uint8_t k0[64]{};
        if (key.size() > 64u) {
            const auto hashed = sha256(key);
            std::memcpy(k0, hashed.data(), hashed.size());
        } else if (!key.empty()) {
            std::memcpy(k0, key.data(), key.size());
        }

        uint8_t ipad[64]{};
        uint8_t opad[64]{};
        for (std::size_t i = 0; i < 64u; ++i) {
            ipad[i] = static_cast<uint8_t>(k0[i] ^ 0x36u);
            opad[i] = static_cast<uint8_t>(k0[i] ^ 0x5cu);
        }
        ipad_base.update(ipad, 64u);
        opad_base.update(opad, 64u);
        secure_zero(k0, sizeof(k0));
        secure_zero(ipad, sizeof(ipad));
        secure_zero(opad, sizeof(opad));
    }

    std::array<uint8_t, 32> mac(const uint8_t* msg, std::size_t len) const noexcept {
        Sha256State inner = ipad_base;
        inner.update(msg, len);
        const auto inner_digest = inner.finalize();

        Sha256State outer = opad_base;
        outer.update(inner_digest.data(), inner_digest.size());
        return outer.finalize();
    }
};

common::Result<std::vector<uint8_t>> generate_random_bytes(std::size_t num_bytes) {
    if (num_bytes == 0u) {
        return common::Result<std::vector<uint8_t>>::err(
            EINVAL, "random byte count must be > 0");
    }
    std::vector<uint8_t> buf(num_bytes, 0u);
#if defined(_WIN32)
    const NTSTATUS status = ::BCryptGenRandom(
        nullptr,
        buf.data(),
        static_cast<ULONG>(buf.size()),
        BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (status < 0) {
        return common::Result<std::vector<uint8_t>>::err(
            EIO, "BCryptGenRandom failed");
    }
    return common::Result<std::vector<uint8_t>>::ok(std::move(buf));
#else
    int flags = O_RDONLY;
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    const int fd = ::open("/dev/urandom", flags);
    if (fd < 0) {
        const int err = errno != 0 ? errno : EIO;
        return common::Result<std::vector<uint8_t>>::err(
            common::Error::from_errno(err, "open /dev/urandom"));
    }
    std::size_t total = 0;
    while (total < num_bytes) {
        const auto n = ::read(fd, buf.data() + total, num_bytes - total);
        if (n > 0) {
            total += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        const int err = (n < 0 && errno != 0) ? errno : EIO;
        ::close(fd);
        return common::Result<std::vector<uint8_t>>::err(
            common::Error::from_errno(err, "read /dev/urandom"));
    }
    ::close(fd);
    return common::Result<std::vector<uint8_t>>::ok(std::move(buf));
#endif
}

int hex_nibble(char ch) noexcept {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return 10 + (ch - 'a');
    }
    if (ch >= 'A' && ch <= 'F') {
        return 10 + (ch - 'A');
    }
    return -1;
}

bool decode_hex(std::string_view hex, std::vector<uint8_t>& out) noexcept {
    if ((hex.size() % 2u) != 0u) {
        return false;
    }
    out.clear();
    out.reserve(hex.size() / 2u);
    for (std::size_t i = 0; i < hex.size(); i += 2u) {
        const int hi = hex_nibble(hex[i]);
        const int lo = hex_nibble(hex[i + 1u]);
        if (hi < 0 || lo < 0) {
            out.clear();
            return false;
        }
        out.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return true;
}

std::string to_lower_hex_string(std::string_view hex) {
    std::string out(hex.size(), '\0');
    for (std::size_t i = 0; i < hex.size(); ++i) {
        const char ch = hex[i];
        out[i] = (ch >= 'A' && ch <= 'F') ? static_cast<char>(ch - 'A' + 'a') : ch;
    }
    return out;
}

struct ParsedPasswordHash {
    uint32_t iterations = 0;
    std::string_view salt_hex{};
    std::string_view dk_hex{};
};

bool parse_password_hash(std::string_view encoded_hash,
                         ParsedPasswordHash& out) noexcept {
    constexpr std::string_view kPrefix = "pbkdf2-sha256$";
    if (encoded_hash.rfind(kPrefix, 0) != 0) {
        return false;
    }
    const std::string_view rest = encoded_hash.substr(kPrefix.size());
    const std::size_t d1 = rest.find('$');
    if (d1 == std::string_view::npos || d1 == 0u) {
        return false;
    }
    const std::string_view iter_sv = rest.substr(0, d1);
    if (iter_sv.size() > 1u && iter_sv.front() == '0') {
        return false;
    }
    for (const char ch : iter_sv) {
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    uint32_t iterations = 0;
    const auto [ptr, ec] =
        std::from_chars(iter_sv.data(), iter_sv.data() + iter_sv.size(), iterations, 10);
    if (ec != std::errc{} || ptr != iter_sv.data() + iter_sv.size() ||
        iterations < kMinPbkdf2Iterations || iterations > kMaxPbkdf2Iterations) {
        return false;
    }

    const std::string_view after_iter = rest.substr(d1 + 1u);
    const std::size_t d2 = after_iter.find('$');
    if (d2 == std::string_view::npos) {
        return false;
    }
    const std::string_view salt_hex = after_iter.substr(0, d2);
    const std::string_view dk_hex = after_iter.substr(d2 + 1u);
    if (dk_hex.find('$') != std::string_view::npos) {
        return false;
    }
    if (salt_hex.size() != 32u || dk_hex.size() != 64u) {
        return false;
    }
    for (const char ch : salt_hex) {
        if (hex_nibble(ch) < 0) {
            return false;
        }
    }
    for (const char ch : dk_hex) {
        if (hex_nibble(ch) < 0) {
            return false;
        }
    }

    out.iterations = iterations;
    out.salt_hex = salt_hex;
    out.dk_hex = dk_hex;
    return true;
}

}  // namespace

std::array<uint8_t, 32> sha256(std::string_view data) {
    Sha256State ctx;
    if (!data.empty()) {
        ctx.update(reinterpret_cast<const uint8_t*>(data.data()), data.size());
    }
    return ctx.finalize();
}

std::array<uint8_t, 32> hmac_sha256(std::string_view key,
                                    std::string_view message) {
    HmacSha256Ctx ctx(key);
    const auto* msg_ptr = message.empty()
                              ? nullptr
                              : reinterpret_cast<const uint8_t*>(message.data());
    return ctx.mac(msg_ptr, message.size());
}

std::array<uint8_t, 32> pbkdf2_hmac_sha256(std::string_view password,
                                           std::string_view salt,
                                           uint32_t iterations) {
    std::array<uint8_t, 32> dk{};
    if (iterations == 0u) {
        return dk;
    }

    HmacSha256Ctx hmac(password);

    // U_1 = PRF(Password, Salt || INT_32_BE(1))
    Sha256State inner = hmac.ipad_base;
    if (!salt.empty()) {
        inner.update(reinterpret_cast<const uint8_t*>(salt.data()), salt.size());
    }
    const uint8_t block_idx[4] = {0x00u, 0x00u, 0x00u, 0x01u};
    inner.update(block_idx, 4u);
    const auto inner_digest = inner.finalize();

    Sha256State outer = hmac.opad_base;
    outer.update(inner_digest.data(), inner_digest.size());
    std::array<uint8_t, 32> u = outer.finalize();
    dk = u;

    for (uint32_t i = 2u; i <= iterations; ++i) {
        u = hmac.mac(u.data(), u.size());
        for (std::size_t j = 0; j < dk.size(); ++j) {
            dk[j] ^= u[j];
        }
    }
    secure_zero(u.data(), u.size());
    return dk;
}

std::string to_hex_lower(const uint8_t* data, std::size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    if (data == nullptr || len == 0u) {
        return {};
    }
    std::string out;
    out.reserve(len * 2u);
    for (std::size_t i = 0; i < len; ++i) {
        const uint8_t b = data[i];
        out.push_back(kHex[(b >> 4) & 0x0Fu]);
        out.push_back(kHex[b & 0x0Fu]);
    }
    return out;
}

bool constant_time_equals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    volatile uint8_t diff = 0u;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const uint8_t x = static_cast<uint8_t>(a[i]);
        const uint8_t y = static_cast<uint8_t>(b[i]);
        diff = static_cast<uint8_t>(diff | static_cast<uint8_t>(x ^ y));
    }
    return diff == 0u;
}

common::Result<std::string> generate_random_hex_token(std::size_t num_bytes) {
    auto bytes_res = generate_random_bytes(num_bytes);
    if (!bytes_res) {
        return common::Result<std::string>::err(bytes_res.error());
    }
    std::string hex = to_hex_lower(bytes_res.value().data(),
                                   bytes_res.value().size());
    secure_zero(bytes_res.value().data(), bytes_res.value().size());
    return common::Result<std::string>::ok(std::move(hex));
}

bool is_valid_password_hash(std::string_view encoded_hash) noexcept {
    ParsedPasswordHash parsed{};
    return parse_password_hash(encoded_hash, parsed);
}

std::string hash_password(std::string_view password, uint32_t iterations) {
    const uint32_t effective_iters =
        std::clamp(iterations, kMinPbkdf2Iterations, kMaxPbkdf2Iterations);
    auto salt_res = generate_random_bytes(16u);
    if (!salt_res) {
        return {};
    }
    const auto& salt_bytes = salt_res.value();
    const std::string_view salt_sv(
        reinterpret_cast<const char*>(salt_bytes.data()), salt_bytes.size());
    const auto dk = pbkdf2_hmac_sha256(password, salt_sv, effective_iters);

    std::string out = "pbkdf2-sha256$";
    out.append(std::to_string(effective_iters));
    out.push_back('$');
    out.append(to_hex_lower(salt_bytes.data(), salt_bytes.size()));
    out.push_back('$');
    out.append(to_hex_lower(dk.data(), dk.size()));
    return out;
}

bool verify_password(std::string_view password,
                     std::string_view encoded_hash) noexcept {
    try {
        ParsedPasswordHash parsed{};
        if (!parse_password_hash(encoded_hash, parsed)) {
            return false;
        }
        std::vector<uint8_t> salt_bytes;
        if (!decode_hex(parsed.salt_hex, salt_bytes)) {
            return false;
        }
        const std::string_view salt_sv(
            reinterpret_cast<const char*>(salt_bytes.data()), salt_bytes.size());
        const auto dk = pbkdf2_hmac_sha256(password, salt_sv, parsed.iterations);
        const std::string computed_hex = to_hex_lower(dk.data(), dk.size());
        const std::string expected_hex = to_lower_hex_string(parsed.dk_hex);
        return constant_time_equals(computed_hex, expected_hex);
    } catch (...) {
        return false;
    }
}

}  // namespace jumpup::common::crypto
