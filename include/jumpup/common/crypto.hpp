#pragma once

#include "jumpup/common/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace jumpup::common::crypto {

inline constexpr uint32_t kDefaultPbkdf2Iterations = 100000u;
inline constexpr uint32_t kMinPbkdf2Iterations = 10000u;
inline constexpr uint32_t kMaxPbkdf2Iterations = 10000000u;

[[nodiscard]] std::array<uint8_t, 32> sha256(std::string_view data);

[[nodiscard]] std::array<uint8_t, 32> hmac_sha256(std::string_view key,
                                                  std::string_view message);

[[nodiscard]] std::array<uint8_t, 32> pbkdf2_hmac_sha256(
    std::string_view password,
    std::string_view salt,
    uint32_t iterations = kDefaultPbkdf2Iterations);

[[nodiscard]] std::string to_hex_lower(const uint8_t* data, std::size_t len);

[[nodiscard]] bool constant_time_equals(std::string_view a,
                                        std::string_view b) noexcept;

[[nodiscard]] common::Result<std::string> generate_random_hex_token(
    std::size_t num_bytes = 32);

// Password hash format: "pbkdf2-sha256$<iterations>$<32-hex-salt>$<64-hex-dk>"
[[nodiscard]] bool is_valid_password_hash(std::string_view encoded_hash) noexcept;

[[nodiscard]] std::string hash_password(
    std::string_view password,
    uint32_t iterations = kDefaultPbkdf2Iterations);

[[nodiscard]] bool verify_password(std::string_view password,
                                   std::string_view encoded_hash) noexcept;

}  // namespace jumpup::common::crypto
