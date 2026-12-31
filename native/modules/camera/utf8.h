#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>

// Shared by the work catalogue and the Android EIEM adapter. Neither path
// should cut a code point or invent replacement characters in an asset ID.
namespace BetterEndfieldNext::CameraText {
inline bool NextUtf8(std::string_view s, size_t& i, uint32_t& cp) {
  const auto lead = static_cast<uint8_t>(s[i++]);
  if (lead < 0x80) { cp = lead; return true; }
  int extra;
  uint32_t minimum;
  if (lead >= 0xc2 && lead <= 0xdf) { extra = 1; minimum = 0x80; cp = lead & 31; }
  else if (lead >= 0xe0 && lead <= 0xef) { extra = 2; minimum = 0x800; cp = lead & 15; }
  else if (lead >= 0xf0 && lead <= 0xf4) { extra = 3; minimum = 0x10000; cp = lead & 7; }
  else return false;
  while (extra--) {
    if (i == s.size()) return false;
    const auto byte = static_cast<uint8_t>(s[i++]);
    if ((byte & 0xc0) != 0x80) return false;
    cp = (cp << 6) | (byte & 63);
  }
  return cp >= minimum && cp <= 0x10ffff && !(cp >= 0xd800 && cp <= 0xdfff);
}
inline bool ValidUtf8(std::string_view s) {
  size_t i = 0; uint32_t cp;
  while (i < s.size()) if (!NextUtf8(s, i, cp)) return false;
  return true;
}
inline std::string_view Prefix(std::string_view text, size_t characters) {
    size_t pos = 0;
    while (pos < text.size() && characters > 0) {
        size_t next = pos;
        uint32_t cp = 0;
        if (!NextUtf8(text, next, cp) || !cp) break;
        pos = next;
        --characters;
    }
    return text.substr(0, pos);
}
} // namespace BetterEndfieldNext::CameraText
