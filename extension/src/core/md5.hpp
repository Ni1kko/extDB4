#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace extdb4 {

std::string md5_hex(const void* data, std::size_t len);
std::string md5_hex(std::string_view input);

// Computes standard BattlEye GUID from a 64-bit SteamID string ("BE" + 8-byte little-endian uint64 -> MD5 hex)
std::string steamid64_to_beguid(std::string_view steamid_str);

} // namespace extdb4
