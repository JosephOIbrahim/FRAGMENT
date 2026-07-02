// src/carwash/Handshake.h
//
// The producer→consumer handshake file: a tiny, dependency-free JSON object
// carrying everything the importing process needs to open the shared
// allocation by name. Written by the delegate side (hython producer), read by
// the standalone importer (M3) and, later, the Copernicus HDK node (M4).
//
// Hand-rolled JSON (flat object, string + decimal values only) so both the C++
// producer and the C++ importer agree exactly and no third-party dependency
// enters the transport path. Backslashes in the OS handle names are escaped.
#pragma once

#include "VulkanExternal.h"

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

namespace cw {

inline std::string jsonEscape(const std::string& s) {
  std::string out;
  for (char c : s) {
    if (c == '\\' || c == '"') out.push_back('\\');
    out.push_back(c);
  }
  return out;
}

inline std::string uuidToHex(const uint8_t (&uuid)[VK_UUID_SIZE]) {
  static const char* k = "0123456789abcdef";
  std::string out;
  for (int i = 0; i < VK_UUID_SIZE; ++i) {
    out.push_back(k[(uuid[i] >> 4) & 0xF]);
    out.push_back(k[uuid[i] & 0xF]);
  }
  return out;
}

inline void hexToUuid(const std::string& hex, uint8_t (&uuid)[VK_UUID_SIZE]) {
  auto nib = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
  };
  for (int i = 0; i < VK_UUID_SIZE && (2 * i + 1) < static_cast<int>(hex.size()); ++i)
    uuid[i] = static_cast<uint8_t>((nib(hex[2 * i]) << 4) | nib(hex[2 * i + 1]));
}

inline bool WriteHandshake(const std::string& path, const ExternalImageDesc& d) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) return false;
  f << "{\n"
    << "  \"seed\": "           << d.seed           << ",\n"
    << "  \"width\": "          << d.width          << ",\n"
    << "  \"height\": "         << d.height         << ",\n"
    << "  \"allocationSize\": " << d.allocationSize << ",\n"
    << "  \"rowPitch\": "       << d.rowPitch       << ",\n"
    << "  \"imageOffset\": "    << d.imageOffset    << ",\n"
    << "  \"deviceUUID\": \""   << uuidToHex(d.deviceUUID) << "\",\n"
    << "  \"memoryName\": \""    << jsonEscape(d.memoryName)    << "\",\n"
    << "  \"semaphoreName\": \"" << jsonEscape(d.semaphoreName) << "\"\n"
    << "}\n";
  return static_cast<bool>(f);
}

// Minimal flat-JSON reader for the exact schema WriteHandshake emits.
inline bool ReadHandshake(const std::string& path, ExternalImageDesc& d) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  std::stringstream ss;
  ss << f.rdbuf();
  const std::string s = ss.str();

  auto findColon = [&](const std::string& key) -> size_t {
    const std::string needle = "\"" + key + "\"";
    size_t k = s.find(needle);
    if (k == std::string::npos) return std::string::npos;
    size_t c = s.find(':', k + needle.size());
    return c;
  };
  auto readNum = [&](const std::string& key, uint64_t& out) -> bool {
    size_t c = findColon(key);
    if (c == std::string::npos) return false;
    size_t i = c + 1;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    size_t j = i;
    while (j < s.size() && (s[j] >= '0' && s[j] <= '9')) ++j;
    if (j == i) return false;
    out = std::strtoull(s.substr(i, j - i).c_str(), nullptr, 10);
    return true;
  };
  auto readStr = [&](const std::string& key, std::string& out) -> bool {
    size_t c = findColon(key);
    if (c == std::string::npos) return false;
    size_t q = s.find('"', c + 1);
    if (q == std::string::npos) return false;
    out.clear();
    for (size_t i = q + 1; i < s.size(); ++i) {
      if (s[i] == '\\' && i + 1 < s.size()) { out.push_back(s[++i]); continue; }
      if (s[i] == '"') return true;
      out.push_back(s[i]);
    }
    return false;
  };

  uint64_t v = 0;
  if (!readNum("seed", v))           return false; d.seed = v;
  if (!readNum("width", v))          return false; d.width = static_cast<uint32_t>(v);
  if (!readNum("height", v))         return false; d.height = static_cast<uint32_t>(v);
  if (!readNum("allocationSize", v)) return false; d.allocationSize = v;
  if (!readNum("rowPitch", v))       return false; d.rowPitch = v;
  if (!readNum("imageOffset", v))    return false; d.imageOffset = v;
  std::string hex;
  if (!readStr("deviceUUID", hex))          return false; hexToUuid(hex, d.deviceUUID);
  if (!readStr("memoryName", d.memoryName)) return false;
  if (!readStr("semaphoreName", d.semaphoreName)) return false;
  return true;
}

}  // namespace cw
