#include "mooncake_ui/render/text_layout.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <type_traits>

#include "ttf_internal.h"

namespace mcui::render {
namespace {

constexpr int kMaxCoord = std::numeric_limits<int16_t>::max();
constexpr int kMinCoord = std::numeric_limits<int16_t>::min();

int16_t Narrow(int64_t value) {
  return static_cast<int16_t>(std::clamp<int64_t>(value, 0, kMaxCoord));
}

const Glyph* LayoutGlyph(const BitmapFont& font, uint32_t codepoint) {
  const Glyph* glyph = font.FindGlyph(codepoint);
  return glyph == nullptr && codepoint != '?' ? font.FindGlyph('?') : glyph;
}

struct BitmapWidth {
  const BitmapFont& font;
  int width = 0;

  void Add(uint32_t codepoint) {
    if (const Glyph* glyph = LayoutGlyph(font, codepoint)) {
      width += std::min<int>(glyph->x_advance, std::numeric_limits<int>::max() - width);
    }
  }

  int Width() const { return width; }
};

#if MCUI_RENDER_TTF
struct TtfWidth {
  detail::TtfGlyphRun run;

  void Add(uint32_t codepoint) { run.Advance(codepoint); }
  int Width() const { return run.Width(); }
};
#endif

bool Blank(char ch) { return ch == ' ' || ch == '\t'; }

std::size_t NewlineBytes(const char* text, std::size_t size, std::size_t offset) {
  if (offset == size) {
    return 0;
  }
  if (text[offset] == '\n') {
    return 1;
  }
  return text[offset] == '\r' && size - offset > 1 && text[offset + 1] == '\n' ? 2 : 0;
}

template <class Width>
void AddCodepoint(Width& width, const char* text, std::size_t size, std::size_t& cursor) {
#if MCUI_RENDER_TTF
  if constexpr (std::is_same_v<Width, TtfWidth>) {
    const auto first = static_cast<uint8_t>(text[cursor]);
    const auto codepoint = DecodeUtf8Next(text, size, cursor);
    width.Add(first >= 0x80 && codepoint == '?' ? 0xfffd : codepoint);
    return;
  }
#endif
  width.Add(DecodeUtf8Next(text, size, cursor));
}

struct LineScan {
  std::size_t end;
  std::size_t next;
  int width;
  bool has_next;
};

template <class Width>
LineScan ScanLine(const char* text, std::size_t size, std::size_t start, int limit, Width width) {
  std::size_t break_at = start;
  int break_width = 0;
  bool in_blank = false;
  std::size_t cursor = start;
  while (cursor < size) {
    if (const auto newline = NewlineBytes(text, size, cursor)) {
      return {cursor, cursor + newline, width.Width(), true};
    }
    const std::size_t previous = cursor;
    const int previous_width = width.Width();
    const bool blank = Blank(text[cursor]);
    if (blank && !in_blank) {
      break_at = cursor;
      break_width = previous_width;
    }
    in_blank = blank;
    AddCodepoint(width, text, size, cursor);
    if (limit > 0 && width.Width() > limit && previous > start) {
      if (break_at > start) {
        auto next = break_at;
        while (next < size && Blank(text[next])) {
          ++next;
        }
        const auto newline = NewlineBytes(text, size, next);
        return {break_at, next + newline, break_width, next < size};
      }
      return {previous, previous, previous_width, true};
    }
  }
  return {size, size, width.Width(), false};
}

template <class Width>
int WithDots(Width width) {
  width.Add('.');
  width.Add('.');
  width.Add('.');
  return width.Width();
}

template <class Width>
void Ellipsize(const char* text, std::size_t start, int limit, const Width& empty,
               LineScan& scan, bool& dots) {
  const int ellipsis_width = WithDots(empty);
  const std::size_t end = scan.end;
  scan.end = start;
  scan.width = 0;
  if (limit > 0 && ellipsis_width > limit) {
    return;
  }
  dots = true;
  scan.width = ellipsis_width;
  Width width = empty;
  for (std::size_t i = start; i < end;) {
    const bool blank = Blank(text[i]);
    AddCodepoint(width, text, end, i);
    if (limit <= 0) {
      if (i == end) {
        scan.end = end;
        scan.width = WithDots(width);
      }
    } else if (!blank && width.Width() <= limit - ellipsis_width) {
      const int combined = WithDots(width);
      if (combined <= limit) {
        scan.end = i;
        scan.width = combined;
      }
    }
  }
}

template <class Width, class Emit>
TextLayoutResult Layout(const char* text, std::size_t size, int line_height, const Width& width,
                        const TextLayoutOptions& options, const Emit& emit) {
  TextLayoutResult result;
  if (text == nullptr || size == 0 || line_height <= 0) {
    return result;
  }
  const int step = std::max(0, line_height + options.line_spacing);
  int y = 0;
  std::size_t start = 0;
  bool has_next;
  do {
    LineScan line = ScanLine(text, size, start, options.max_width, width);
    has_next = line.has_next;
    const auto line_index = result.line_count++;
    bool dots = false;
    if (has_next && options.max_lines > 0 &&
        result.line_count == static_cast<std::size_t>(options.max_lines)) {
      result.truncated = true;
      has_next = false;
      if (options.ellipsis) {
        Ellipsize(text, start, options.max_width, width, line, dots);
      }
    }
    const TextLayoutLine output{start, line.end - start, Narrow(line.width), Narrow(y), dots};
    result.bounds.width = std::max(result.bounds.width, output.width);
    result.bounds.height = Narrow(y + line_height);
    emit(line_index, output, line.width, y, result);
    start = line.next;
    y = std::min(y + step, kMaxCoord - kMinCoord + 1);
  } while (has_next);
  return result;
}

auto StoreLines(TextLayoutLine* lines, std::size_t capacity) {
  return [=](std::size_t index, const TextLayoutLine& line, int, int, TextLayoutResult& result) {
    if (lines != nullptr) {
      if (index < capacity) {
        lines[index] = line;
      } else {
        result.overflowed = true;
      }
    }
  };
}

std::size_t BitmapLength(const char* text, std::size_t size) {
  if (text == nullptr || size == 0) {
    return 0;
  }
  const auto* terminator = static_cast<const char*>(std::memchr(text, 0, size));
  return terminator == nullptr ? size : static_cast<std::size_t>(terminator - text);
}

bool ValidBitmap(const BitmapFont& font) {
  return font.line_height > 0 && font.glyphs != nullptr && font.glyph_count > 0 &&
         font.bitmap_data != nullptr && (font.bpp == FontBpp::k1Bit || font.bpp == FontBpp::k4Bit);
}

bool HasInk(const BitmapFont& font, const Glyph& glyph) {
  const std::size_t row_bytes =
      font.bpp == FontBpp::k1Bit ? (glyph.width + 7) / 8 : (glyph.width + 1) / 2;
  return glyph.width != 0 && glyph.height != 0 && glyph.bitmap_offset <= font.bitmap_size &&
         row_bytes * glyph.height <= font.bitmap_size - glyph.bitmap_offset;
}

int AlignedX(const Rect& box, TextAlign align, int width) {
  switch (align) {
    case TextAlign::kCenter:
      return box.x + (box.width - width) / 2;
    case TextAlign::kRight:
      return static_cast<int>(std::max<int64_t>(std::numeric_limits<int>::min(),
                                                int64_t{box.x} + box.width - width));
    case TextAlign::kLeft:
      return box.x;
  }
  return box.x;
}

bool DrawBitmapLine(Canvas& canvas, DrawIdGen& id_gen, uint32_t item_key, uint32_t& part,
                    int x, int y, const char* text, const TextLayoutLine& line,
                    const BitmapFont& font, Color color) {
  const std::size_t end = line.byte_offset + line.byte_length;
  std::size_t cursor = line.byte_offset;
  bool dots = line.truncated_ellipsis;
  while (cursor < end || dots) {
    char chunk[sizeof(DrawCmd{}.payload.text.text) + 1]{};
    constexpr auto kCapacity = sizeof(chunk) - 1;
    const std::size_t start = cursor;
    int advance = 0;
    bool ink = false;
    const auto add = [&](uint32_t codepoint) {
      if (const Glyph* glyph = LayoutGlyph(font, codepoint)) {
        advance += glyph->x_advance;
        ink |= HasInk(font, *glyph);
      }
    };
    while (cursor < end) {
      auto next = cursor;
      const auto codepoint = DecodeUtf8Next(text, end, next);
      if (next - start > kCapacity) {
        break;
      }
      add(codepoint);
      cursor = next;
    }
    const auto bytes = cursor - start;
    std::memcpy(chunk, text + start, bytes);
    if (dots && cursor == end && bytes <= kCapacity - 3) {
      std::memcpy(chunk + bytes, "...", 3);
      add('.');
      add('.');
      add('.');
      dots = false;
    }
    if (ink && x >= kMinCoord && x <= kMaxCoord &&
        !canvas.Text(id_gen.Id(item_key, part++),
                     {static_cast<int16_t>(x), static_cast<int16_t>(y)}, chunk, font, color)) {
      return false;
    }
    if (x > kMaxCoord) {
      break;
    }
    x += advance;
  }
  return true;
}

}

TextLayoutResult LayoutBitmapText(const char* utf8, std::size_t length, const BitmapFont& font,
                                  const TextLayoutOptions& options, TextLayoutLine* out_lines,
                                  std::size_t line_capacity) {
  return Layout(utf8, BitmapLength(utf8, length), ValidBitmap(font) ? font.line_height : 0,
                BitmapWidth{font}, options, StoreLines(out_lines, line_capacity));
}

bool DrawBitmapTextLayout(Canvas& canvas, DrawIdGen& id_gen, uint32_t item_key, const Rect& box,
                          const char* utf8, std::size_t length, const BitmapFont& font, Color color,
                          const TextLayoutOptions& options, TextLayoutResult* out_result) {
  if (out_result != nullptr) {
    *out_result = {};
  }
  if ((utf8 == nullptr && length != 0) || !ValidBitmap(font)) {
    return false;
  }
  const bool active = !box.Empty() && canvas.PushClip(box);
  bool ok = active || box.Empty();
  uint32_t part = 0;
  const auto result =
      Layout(utf8, BitmapLength(utf8, length), font.line_height, BitmapWidth{font}, options,
             [&](std::size_t, const TextLayoutLine& line, int width, int offset,
                 TextLayoutResult&) {
               const int y = box.y + offset;
               if (active && ok && y <= kMaxCoord) {
                 ok = DrawBitmapLine(canvas, id_gen, item_key, part,
                                     AlignedX(box, options.align, width), y, utf8, line, font,
                                     color);
               }
             });
  if (active) {
    canvas.PopClip();
  }
  if (out_result != nullptr) {
    *out_result = result;
  }
  return ok;
}

#if MCUI_RENDER_TTF
TextLayoutResult LayoutTtfText(const char* utf8, std::size_t length, const TtfFont& font,
                               float size_px, const TextLayoutOptions& options,
                               TextLayoutLine* out_lines, std::size_t line_capacity) {
  if (!font.Valid() || !std::isfinite(size_px) || size_px <= 0) {
    return {};
  }
  const float size = detail::QuantizeTtfSize(size_px) * 0.25f;
  const TtfWidth width{{font, nullptr, 0, size, {}}};
  return Layout(utf8, length, font.Metrics(size).line_height, width, options,
                StoreLines(out_lines, line_capacity));
}

bool DrawTtfTextLayout(Canvas& canvas, DrawIdGen& id_gen, uint32_t item_key, const Rect& box,
                       const char* utf8, std::size_t length, const TtfFont& font, float size_px,
                       Color color, const TextLayoutOptions& options, uint32_t content_version,
                       BlendMode blend, bool dither, TextLayoutResult* out_result) {
  if (out_result != nullptr) {
    *out_result = {};
  }
  if ((utf8 == nullptr && length != 0) || !font.Valid() || !std::isfinite(size_px) ||
      size_px <= 0) {
    return false;
  }
  const bool active = !box.Empty() && canvas.PushClip(box);
  bool ok = active || box.Empty();
  const float size = detail::QuantizeTtfSize(size_px) * 0.25f;
  const TtfWidth width{{font, nullptr, 0, size, {}}};
  const auto result =
      Layout(utf8, length, font.Metrics(size).line_height, width, options,
             [&](std::size_t index, const TextLayoutLine& line, int advance, int offset,
                 TextLayoutResult&) {
               const int x = AlignedX(box, options.align, advance);
               const int y = box.y + offset;
               if (active && ok && x >= kMinCoord && x <= kMaxCoord && y <= kMaxCoord) {
                 ok = canvas.TextTtfN(
                     id_gen.Id(item_key, static_cast<uint32_t>(index)),
                     {static_cast<int16_t>(x), static_cast<int16_t>(y)}, utf8 + line.byte_offset,
                     line.byte_length, font, size, color, content_version, blend, dither, {},
                     line.truncated_ellipsis ? 3 : 0);
               }
             });
  if (active) {
    canvas.PopClip();
  }
  if (out_result != nullptr) {
    *out_result = result;
  }
  return ok;
}
#endif

}
