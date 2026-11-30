#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/types.h"

namespace mcui::render {

enum class FontBpp : uint8_t {
  k1Bit = 1,
  k4Bit = 4,
};

struct Glyph {
  uint32_t codepoint = 0;
  uint8_t width = 0;
  uint8_t height = 0;
  int8_t x_offset = 0;
  int8_t y_offset = 0;
  uint8_t x_advance = 0;
  uint32_t bitmap_offset = 0;
};

struct BitmapFont {
  uint8_t line_height = 0;
  uint8_t baseline = 0;
  FontBpp bpp = FontBpp::k4Bit;
  const Glyph* glyphs = nullptr;
  uint16_t glyph_count = 0;
  const uint8_t* bitmap_data = nullptr;
  std::size_t bitmap_size = 0;

  const Glyph* FindGlyph(uint32_t codepoint) const;
  Size MeasureText(const char* utf8, std::size_t max_bytes) const;

 private:
  friend class Canvas;
  friend class SoftwareRasterizer;

  struct Placement {
    const Glyph* glyph;
    int x;
    int y;
    std::size_t row_bytes;
  };

  const Glyph* FindWithFallback(uint32_t codepoint) const;
  Placement PlaceGlyph(uint32_t codepoint, int& pen_x, int baseline_y) const;
};

uint32_t DecodeUtf8Next(const char* str, std::size_t len, std::size_t& cursor);

}
