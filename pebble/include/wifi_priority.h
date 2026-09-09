#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace pebble_wifi {
constexpr size_t kMaxOrderBytes = 6 + 16 * 33;
struct Priority {
  uint32_t revision = 0;
  uint8_t count = 0;
  struct Name { uint8_t size = 0; uint8_t bytes[32] = {}; } names[16];
};

// Decode only after authenticating the remote envelope (or loading trusted NVS).
inline bool decodePriority(const uint8_t *data, size_t size, Priority &out) {
  if (size < 6 || size > kMaxOrderBytes || data[0] != 1 || data[5] > 16) return false;
  Priority parsed;
  parsed.revision = (uint32_t(data[1]) << 24) | (uint32_t(data[2]) << 16) |
                    (uint32_t(data[3]) << 8) | data[4];
  if (!parsed.revision || parsed.revision > 0x7fffffff) return false;
  parsed.count = data[5];
  size_t at = 6;
  for (uint8_t i = 0; i < parsed.count; ++i) {
    if (at >= size) return false;
    const uint8_t len = data[at++];
    if (!len || len > 32 || size - at < len) return false;
    parsed.names[i].size = len;
    std::memcpy(parsed.names[i].bytes, data + at, len);
    at += len;
    for (uint8_t j = 0; j < i; ++j) {
      if (parsed.names[j].size == len && !std::memcmp(parsed.names[j].bytes, parsed.names[i].bytes, len)) return false;
    }
  }
  if (at != size) return false;
  out = parsed;
  return true;
}

// Permute whole credential pairs by index, preserving every local network.
// Unknown remote names are ignored. Local extras append in their prior order.
inline void priorityPermutation(const Priority &order, const char *const *names,
                                const size_t *lengths, size_t count, size_t *indices) {
  bool used[16] = {};
  size_t at = 0;
  for (uint8_t p = 0; p < order.count; ++p) {
    for (size_t i = 0; i < count; ++i) {
      if (!used[i] && lengths[i] == order.names[p].size &&
          !std::memcmp(names[i], order.names[p].bytes, lengths[i])) {
        indices[at++] = i; used[i] = true; break;
      }
    }
  }
  for (size_t i = 0; i < count; ++i) if (!used[i]) indices[at++] = i;
}
}
