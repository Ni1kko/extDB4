#include "core/md5.hpp"

#include <array>
#include <charconv>
#include <cstring>

namespace extdb4 {
namespace {

constexpr std::array<uint32_t, 64> kShift = {
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21
};

constexpr std::array<uint32_t, 64> kTable = {
    0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu,
    0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
    0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu,
    0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
    0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau,
    0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
    0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu,
    0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
    0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu,
    0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
    0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u,
    0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
    0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u,
    0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
    0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u,
    0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u
};

inline uint32_t rotl(uint32_t x, uint32_t s) {
    return (x << s) | (x >> (32u - s));
}

inline uint32_t load_le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

void transform_block(uint32_t state[4], const uint8_t block[64]) {
    uint32_t m[16];
    for (int i = 0; i < 16; ++i) {
        m[i] = load_le32(block + i * 4);
    }
    uint32_t a = state[0];
    uint32_t b = state[1];
    uint32_t c = state[2];
    uint32_t d = state[3];

    for (uint32_t i = 0; i < 64; ++i) {
        uint32_t f = 0;
        uint32_t g = 0;
        if (i < 16) {
            f = (b & c) | ((~b) & d);
            g = i;
        } else if (i < 32) {
            f = (d & b) | ((~d) & c);
            g = (5 * i + 1) & 15;
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (3 * i + 5) & 15;
        } else {
            f = c ^ (b | (~d));
            g = (7 * i) & 15;
        }
        uint32_t temp = d;
        d = c;
        c = b;
        b = b + rotl(a + f + kTable[i] + m[g], kShift[i]);
        a = temp;
    }

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

} // namespace

std::string md5_hex(const void* data, std::size_t len) {
    uint32_t state[4] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u};
    const auto* bytes = static_cast<const uint8_t*>(data);

    std::size_t offset = 0;
    while (len - offset >= 64) {
        transform_block(state, bytes + offset);
        offset += 64;
    }

    uint8_t tail[128] = {};
    const std::size_t rem = len - offset;
    if (rem > 0) {
        std::memcpy(tail, bytes + offset, rem);
    }
    tail[rem] = 0x80;

    const std::size_t padded_len = (rem < 56) ? 64 : 128;
    const uint64_t bit_len = static_cast<uint64_t>(len) * 8ULL;
    for (int i = 0; i < 8; ++i) {
        tail[padded_len - 8 + i] = static_cast<uint8_t>((bit_len >> (i * 8)) & 0xFFu);
    }

    transform_block(state, tail);
    if (padded_len == 128) {
        transform_block(state, tail + 64);
    }

    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(32, '0');
    for (int i = 0; i < 4; ++i) {
        for (int b = 0; b < 4; ++b) {
            const uint8_t byte = static_cast<uint8_t>((state[i] >> (b * 8)) & 0xFFu);
            out[(i * 4 + b) * 2] = kHex[byte >> 4];
            out[(i * 4 + b) * 2 + 1] = kHex[byte & 0x0Fu];
        }
    }
    return out;
}

std::string md5_hex(std::string_view input) {
    return md5_hex(input.data(), input.size());
}

std::string steamid64_to_beguid(std::string_view steamid_str) {
    while (!steamid_str.empty() && (steamid_str.front() == ' ' || steamid_str.front() == '\t' || steamid_str.front() == '"' || steamid_str.front() == '\'')) {
        steamid_str.remove_prefix(1);
    }
    while (!steamid_str.empty() && (steamid_str.back() == ' ' || steamid_str.back() == '\t' || steamid_str.back() == '"' || steamid_str.back() == '\'')) {
        steamid_str.remove_suffix(1);
    }
    if (steamid_str.empty()) {
        return {};
    }

    uint64_t sid = 0;
    const auto [ptr, ec] = std::from_chars(steamid_str.data(), steamid_str.data() + steamid_str.size(), sid);
    if (ec != std::errc{} || ptr != steamid_str.data() + steamid_str.size()) {
        return {};
    }

    uint8_t buf[10];
    buf[0] = 'B';
    buf[1] = 'E';
    for (int i = 0; i < 8; ++i) {
        buf[2 + i] = static_cast<uint8_t>((sid >> (i * 8)) & 0xFFu);
    }
    return md5_hex(buf, sizeof(buf));
}

} // namespace extdb4
