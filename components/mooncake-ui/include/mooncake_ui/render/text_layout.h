#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/draw_id.h"

namespace mcui::render {

enum class TextAlign : uint8_t {
  kLeft = 0,
  kCenter = 1,
  kRight = 2,
};

struct TextLayoutOptions {
  int16_t max_width = 0;
  int16_t max_lines = 0;
  int16_t line_spacing = 0;
  TextAlign align = TextAlign::kLeft;
  bool ellipsis = true;
};

struct TextLayoutLine {
  std::size_t byte_offset = 0;
  std::size_t byte_length = 0;
  int16_t width = 0;
  int16_t y_offset = 0;
  bool truncated_ellipsis = false;
};

struct TextLayoutResult {
  std::size_t line_count = 0;
  Size bounds{};
  bool truncated = false;
  bool overflowed = false;
};

TextLayoutResult LayoutBitmapText(const char* utf8, std::size_t length, const BitmapFont& font,
                                  const TextLayoutOptions& options, TextLayoutLine* out_lines,
                                  std::size_t line_capacity);
bool DrawBitmapTextLayout(Canvas& canvas, DrawIdGen& id_gen, uint32_t item_key, const Rect& box,
                          const char* utf8, std::size_t length, const BitmapFont& font, Color color,
                          const TextLayoutOptions& options, TextLayoutResult* out_result = nullptr);

#if MCUI_RENDER_TTF
TextLayoutResult LayoutTtfText(const char* utf8, std::size_t length, const TtfFont& font,
                               float size_px, const TextLayoutOptions& options,
                               TextLayoutLine* out_lines, std::size_t line_capacity);
bool DrawTtfTextLayout(Canvas& canvas, DrawIdGen& id_gen, uint32_t item_key, const Rect& box,
                       const char* utf8, std::size_t length, const TtfFont& font, float size_px,
                       Color color, const TextLayoutOptions& options, uint32_t content_version = 0,
                       BlendMode blend = BlendMode::kSrcOver, bool dither = false,
                       TextLayoutResult* out_result = nullptr);
#endif

}
