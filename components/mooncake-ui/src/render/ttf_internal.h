#pragma once

#if MCUI_RENDER_TTF

#include <span>

#include "mooncake_ui/render/ttf.h"

namespace mcui::render::detail {

uint16_t QuantizeTtfSize(float size_px);

struct TtfPlacement {
  int glyph = 0;
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
  int x_off = 0;
  int y_off = 0;
  int advance = 0;
};

class TtfGlyphRun {
 public:
  TtfGlyphRun(const TtfFont& font, const char* utf8, std::size_t length, float size, Point origin,
              uint8_t ellipsis_dots = 0);
  bool Next(TtfPlacement& out);
  bool NextGlyph(int& glyph, int& x, int& y);
  void MeasureGlyph(int glyph, int x, int y, TtfPlacement& out) const;
  int Advance(uint32_t codepoint);
  int Width() const;

 private:
  const TtfFont& font_;
  const char* utf8_;
  std::size_t length_;
  std::size_t cursor_ = 0;
  uint8_t ellipsis_dots_ = 0;
  float scale_;
  Point origin_;
  int baseline_;
  int previous_ = -1;
  int64_t pen_ = 0;
  std::span<const uint8_t> cmap_;
  std::span<const uint8_t> kern_;
  std::span<const uint8_t> gpos_;
};

bool RasterizeTtf(const TtfFont& font, TtfScratch scratch, uint8_t* pixels, int stride,
                  const TtfPlacement& placement, uint16_t size_px_x4, std::size_t& peak);

}

#endif
