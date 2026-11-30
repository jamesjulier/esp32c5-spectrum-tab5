#include "mooncake_ui/render/font.h"

#include <algorithm>
#include <limits>

namespace mcui::render {

const Glyph* BitmapFont::FindGlyph(uint32_t codepoint) const {
  if (glyphs == nullptr || glyph_count == 0) {
    return nullptr;
  }
  const Glyph* end = glyphs + glyph_count;
  const Glyph* found =
      std::lower_bound(glyphs, end, codepoint,
                       [](const Glyph& glyph, uint32_t value) { return glyph.codepoint < value; });
  return found != end && found->codepoint == codepoint ? found : nullptr;
}

const Glyph* BitmapFont::FindWithFallback(uint32_t codepoint) const {
  const Glyph* glyph = FindGlyph(codepoint);
  return glyph == nullptr && codepoint != '?' ? FindGlyph('?') : glyph;
}

Size BitmapFont::MeasureText(const char* utf8, std::size_t max_bytes) const {
  if (utf8 == nullptr || max_bytes == 0 || *utf8 == '\0' || glyphs == nullptr || glyph_count == 0 ||
      bitmap_data == nullptr || line_height == 0 ||
      (bpp != FontBpp::k1Bit && bpp != FontBpp::k4Bit)) {
    return {};
  }
  constexpr int kMaxWidth = std::numeric_limits<int16_t>::max();
  int advance = 0;
  for (std::size_t cursor = 0; advance < kMaxWidth && cursor < max_bytes && utf8[cursor] != '\0';) {
    const Glyph* glyph = FindWithFallback(DecodeUtf8Next(utf8, max_bytes, cursor));
    if (glyph != nullptr) {
      advance += glyph->x_advance;
    }
  }
  return {static_cast<int16_t>(std::min(advance, kMaxWidth)), line_height};
}

BitmapFont::Placement BitmapFont::PlaceGlyph(uint32_t codepoint, int& pen_x, int baseline_y) const {
  const Glyph* glyph = FindWithFallback(codepoint);
  if (glyph == nullptr) {
    return {};
  }
  const int x = pen_x + glyph->x_offset;
  pen_x += glyph->x_advance;
  if (bitmap_data == nullptr || glyph->width == 0 || glyph->height == 0 ||
      glyph->bitmap_offset > bitmap_size || (bpp != FontBpp::k1Bit && bpp != FontBpp::k4Bit)) {
    return {};
  }
  const std::size_t row_bytes =
      bpp == FontBpp::k1Bit ? (glyph->width + 7) / 8 : (glyph->width + 1) / 2;
  if (row_bytes * glyph->height > bitmap_size - glyph->bitmap_offset) {
    return {};
  }
  return {glyph, x, baseline_y + glyph->y_offset, row_bytes};
}

uint32_t DecodeUtf8Next(const char* str, std::size_t len, std::size_t& cursor) {
  if (str == nullptr || cursor >= len) {
    return '?';
  }
  const uint8_t first = static_cast<uint8_t>(str[cursor++]);
  if (first < 0x80) {
    return first;
  }
  if (first < 0xc2 || first > 0xf4) {
    return '?';
  }
  const std::size_t remaining = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
  if (remaining > len - cursor) {
    return '?';
  }
  uint32_t codepoint = first & (0x3fu >> remaining);
  for (std::size_t i = 0; i < remaining; ++i) {
    const uint8_t byte = static_cast<uint8_t>(str[cursor + i]);
    if ((byte & 0xc0) != 0x80) {
      return '?';
    }
    codepoint = (codepoint << 6) | (byte & 0x3f);
  }
  if ((remaining == 2 && codepoint < 0x800) || (remaining == 3 && codepoint < 0x10000) ||
      (codepoint >= 0xd800 && codepoint <= 0xdfff) || codepoint > 0x10ffff) {
    return '?';
  }
  cursor += remaining;
  return codepoint;
}

}
