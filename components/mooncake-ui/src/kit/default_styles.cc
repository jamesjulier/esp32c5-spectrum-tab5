#include "kit_internal.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

#include "mooncake_ui/kit/builder.h"
#include "mooncake_ui/kit/style.h"
#include "mooncake_ui/render/draw_cmd.h"

namespace mcui::kit::internal {

namespace {

using core::WidgetId;
using render::Canvas;
using render::Color;
using render::Point;
using render::Rect;
using render::TextAlign;
using render::TextLayoutLine;
using render::TextLayoutOptions;
using render::TextLayoutResult;

constexpr auto kTransparent = Color::FromHex(0, 0);
constexpr int kBuiltInGlyphHeight = 7;
constexpr int kBuiltInGlyphAdvance = 6;
constexpr std::size_t kTextCapacity = sizeof(render::DrawCmd{}.payload.text.text);
constexpr TextLayoutOptions kSingleLine{.max_lines = 1, .ellipsis = false};

struct TextFace {
  const render::BitmapFont* bitmap;
  uint8_t scale;
#if MCUI_RENDER_TTF
  const render::TtfFont* ttf = nullptr;
  float size = 0.0f;
#endif
};

bool ValidBitmap(const render::BitmapFont* font) {
  return font != nullptr && font->line_height > 0 && font->glyphs != nullptr &&
         font->glyph_count > 0 && font->bitmap_data != nullptr &&
         (font->bpp == render::FontBpp::k1Bit || font->bpp == render::FontBpp::k4Bit);
}

#if MCUI_RENDER_TTF
bool ValidTtf(const render::TtfFont* font, float size) {
  return font != nullptr && font->Valid() && std::isfinite(size) && size > 0.0f;
}
#endif

TextFace FaceFor(TextRole role, const Theme& theme) {
  if (role == TextRole::kTitle) {
#if MCUI_RENDER_TTF
    if (ValidTtf(theme.title_ttf, theme.title_ttf_size)) {
      return {nullptr, 0, theme.title_ttf, theme.title_ttf_size};
    }
#endif
    return {ValidBitmap(theme.title_font) ? theme.title_font : nullptr, theme.title_scale};
  }
  if (role == TextRole::kCaption) {
#if MCUI_RENDER_TTF
    if (ValidTtf(theme.caption_ttf, theme.caption_ttf_size)) {
      return {nullptr, 0, theme.caption_ttf, theme.caption_ttf_size};
    }
#endif
    if (ValidBitmap(theme.caption_font)) {
      return {theme.caption_font, theme.caption_scale};
    }
  }
#if MCUI_RENDER_TTF
  const float size = role == TextRole::kCaption ? theme.caption_ttf_size : theme.body_ttf_size;
  if (ValidTtf(theme.body_ttf, size)) {
    return {nullptr, 0, theme.body_ttf, size};
  }
#endif
  return {ValidBitmap(theme.body_font) ? theme.body_font : nullptr,
          role == TextRole::kCaption ? theme.caption_scale : theme.body_scale};
}

std::size_t TextLength(const char* text) { return text == nullptr ? 0 : std::strlen(text); }

int16_t Coordinate(int value) {
  return static_cast<int16_t>(std::clamp<int>(value, std::numeric_limits<int16_t>::min(),
                                              std::numeric_limits<int16_t>::max()));
}

Rect OffsetRect(const Rect& rect, int x, int y, int width, int height) {
  return {Coordinate(rect.x + x), Coordinate(rect.y + y), static_cast<int16_t>(width),
          static_cast<int16_t>(height)};
}

std::size_t NewlineBytes(const char* text, std::size_t size, std::size_t cursor) {
  if (cursor == size) {
    return 0;
  }
  if (text[cursor] == '\n') {
    return 1;
  }
  return text[cursor] == '\r' && size - cursor > 1 && text[cursor + 1] == '\n' ? 2 : 0;
}

bool IsBlank(char byte) { return byte == ' ' || byte == '\t'; }

int BuiltInWidth(std::size_t bytes, uint8_t scale) {
  if (bytes == 0) {
    return 0;
  }
  constexpr int kMaxWidth = std::numeric_limits<int>::max();
  const auto capped = static_cast<int64_t>(std::min(bytes, static_cast<std::size_t>(kMaxWidth)));
  const int64_t width = (capped * kBuiltInGlyphAdvance - 1) * scale;
  return static_cast<int>(std::min<int64_t>(width, kMaxWidth));
}

struct BuiltInLine {
  std::size_t end;
  std::size_t next;
  bool has_next;
};

BuiltInLine ScanBuiltInLine(const char* text, std::size_t size, std::size_t start, int limit,
                            uint8_t scale) {
  std::size_t break_at = start;
  bool in_blank = false;
  for (auto cursor = start; cursor < size; ++cursor) {
    if (const auto newline = NewlineBytes(text, size, cursor)) {
      return {cursor, cursor + newline, true};
    }
    const bool blank = IsBlank(text[cursor]);
    if (blank && !in_blank) {
      break_at = cursor;
    }
    in_blank = blank;
    if (limit > 0 && cursor > start && BuiltInWidth(cursor - start + 1, scale) > limit) {
      if (break_at == start) {
        return {cursor, cursor, true};
      }
      auto next = break_at;
      while (next < size && IsBlank(text[next])) {
        ++next;
      }
      return {break_at, next + NewlineBytes(text, size, next), next < size};
    }
  }
  return {size, size, false};
}

template <typename Emit>
TextLayoutResult LayoutBuiltIn(const char* text, std::size_t size, uint8_t scale,
                               const TextLayoutOptions& options, Emit emit) {
  TextLayoutResult result;
  if (size == 0 || scale == 0) {
    return result;
  }
  const int line_height = kBuiltInGlyphHeight * scale;
  const int step = std::max(0, line_height + options.line_spacing);
  int y = 0;
  std::size_t start = 0;
  bool has_next;
  do {
    const auto scan = ScanBuiltInLine(text, size, start, options.max_width, scale);
    has_next = scan.has_next;
    const auto index = result.line_count++;
    auto length = scan.end - start;
    bool dots = false;
    if (has_next && options.max_lines > 0 &&
        result.line_count == static_cast<std::size_t>(options.max_lines)) {
      result.truncated = true;
      has_next = false;
      if (options.ellipsis) {
        const int limit = options.max_width;
        dots = limit <= 0 || BuiltInWidth(3, scale) <= limit;
        if (!dots) {
          length = 0;
        } else if (limit > 0) {
          const auto max_bytes =
              static_cast<std::size_t>((limit / scale + 1) / kBuiltInGlyphAdvance);
          length = std::min(length, max_bytes - 3);
          while (length > 0 && IsBlank(text[start + length - 1])) {
            --length;
          }
        }
      }
    }
    const int width = BuiltInWidth(length + (dots ? 3 : 0), scale);
    const TextLayoutLine line{start, length, Coordinate(width), Coordinate(y), dots};
    result.bounds.width = std::max(result.bounds.width, line.width);
    result.bounds.height = Coordinate(y + line_height);
    if (!emit(index, line, width, y)) {
      break;
    }
    start = scan.next;
    y = std::min(y + step, 65536);
  } while (has_next);
  return result;
}

TextLayoutResult LayoutText(const TextFace& face, const char* text, std::size_t length,
                            const TextLayoutOptions& options, TextLayoutLine* first = nullptr) {
  const std::size_t capacity = first == nullptr ? 0 : 1;
#if MCUI_RENDER_TTF
  if (face.ttf != nullptr) {
    return render::LayoutTtfText(text, length, *face.ttf, face.size, options, first, capacity);
  }
#endif
  if (face.bitmap != nullptr) {
    return render::LayoutBitmapText(text, length, *face.bitmap, options, first, capacity);
  }
  return LayoutBuiltIn(text, length, face.scale, options,
                       [first](std::size_t index, const TextLayoutLine& line, int, int) {
                         if (index == 0 && first != nullptr) {
                           *first = line;
                         }
                         return true;
                       });
}

int LineHeight(const TextFace& face) {
#if MCUI_RENDER_TTF
  if (face.ttf != nullptr) {
    const float size = std::lround(std::clamp(face.size * 4.0f, 1.0f, 65535.0f)) * 0.25f;
    return face.ttf->Metrics(size).line_height;
  }
#endif
  return face.bitmap == nullptr ? kBuiltInGlyphHeight * face.scale : face.bitmap->line_height;
}

TextLayoutOptions LabelOptions(const LabelProps& props, int16_t width) {
  return {.max_width = props.wrap || props.ellipsis ? width : int16_t{0},
          .max_lines = !props.wrap && props.ellipsis ? int16_t{1} : props.max_lines,
          .line_spacing = props.line_spacing,
          .align = props.align,
          .ellipsis = width > 0 && props.ellipsis};
}

int64_t AlignedX(const Rect& box, TextAlign align, int width) {
  const int64_t remaining = int64_t{box.width} - width;
  if (align == TextAlign::kCenter) {
    return box.x + remaining / 2;
  }
  return align == TextAlign::kRight ? box.x + remaining : box.x;
}

bool HasBitmapInk(const render::BitmapFont& font, const char* text, std::size_t length) {
  for (std::size_t i = 0; i < length;) {
    const auto codepoint = render::DecodeUtf8Next(text, length, i);
    const auto* glyph = font.FindGlyph(codepoint);
    if (glyph == nullptr && codepoint != '?') {
      glyph = font.FindGlyph('?');
    }
    if (glyph == nullptr || glyph->width == 0 || glyph->height == 0 ||
        glyph->bitmap_offset > font.bitmap_size) {
      continue;
    }
    const std::size_t row_bytes =
        font.bpp == render::FontBpp::k1Bit ? (glyph->width + 7) / 8 : (glyph->width + 1) / 2;
    if (row_bytes * glyph->height <= font.bitmap_size - glyph->bitmap_offset) {
      return true;
    }
  }
  return false;
}

bool DrawBuiltInLine(Canvas& canvas, render::DrawIdGen& ids, uint32_t id, uint32_t& part,
                     const char* text, const TextLayoutLine& line, int64_t x, int y, uint8_t scale,
                     Color color) {
  const auto size = line.byte_length + (line.truncated_ellipsis ? 3 : 0);
  for (std::size_t cursor = 0; cursor < size && x <= std::numeric_limits<int16_t>::max();) {
    char chunk[kTextCapacity + 1]{};
    const auto count = std::min(size - cursor, kTextCapacity);
    if (x >= std::numeric_limits<int16_t>::min()) {
      const auto bytes =
          std::min(cursor + count, line.byte_length) - std::min(cursor, line.byte_length);
      std::memcpy(chunk, text + line.byte_offset + std::min(cursor, line.byte_length), bytes);
      std::memset(chunk + bytes, '.', count - bytes);
      if (!canvas.Text(ids.Id(id, part++), {Coordinate(static_cast<int>(x)), Coordinate(y)}, chunk,
                       scale, color)) {
        return false;
      }
    }
    cursor += count;
    x += static_cast<int>(count) * kBuiltInGlyphAdvance * scale;
  }
  return true;
}

int ProportionalLength(int extent, float normalized) {
  return static_cast<int>(std::lround(extent * normalized));
}

}

Color InterpolateColor(Color from, Color to, float position) {
  if (position == 0.0f) {
    return from;
  }
  if (position == 1.0f) {
    return to;
  }
  const auto channel = [position](uint8_t start, uint8_t end) {
    return static_cast<uint8_t>(
        std::lround(std::lerp(static_cast<float>(start), static_cast<float>(end), position)));
  };
  return {channel(from.r, to.r), channel(from.g, to.g), channel(from.b, to.b),
          channel(from.a, to.a)};
}

void CountDropped(void* data, bool accepted) {
  if (!accepted && data != nullptr) {
    ++static_cast<PageDiagnostics*>(data)->dropped_cmds;
  }
}

namespace {

bool DrawText(Canvas& canvas, uint32_t id, const Rect& box, const Rect& clip, const char* text,
              std::size_t length, const TextFace& face, Color color,
              const TextLayoutOptions& options, const TextLayoutResult& layout,
              const TextLayoutLine& first) {
  if (layout.line_count == 0 ||
      (layout.line_count == 1 && first.byte_length == 0 && !first.truncated_ellipsis)) {
    return true;
  }
#if MCUI_RENDER_TTF
  if (face.ttf != nullptr &&
      std::all_of(text, text + length, [](char byte) { return byte == ' '; })) {
    return true;
  }
#endif
  const Rect previous_clip = canvas.Clip();
  const Rect text_clip = previous_clip.Intersect(clip);
  if (text_clip.Empty()) {
    return true;
  }

  bool fast = layout.line_count == 1 && !layout.truncated && first.byte_length == length &&
              !first.truncated_ellipsis && first.width < std::numeric_limits<int16_t>::max();
#if MCUI_RENDER_TTF
  fast = fast && (face.ttf != nullptr || length <= kTextCapacity);
#else
  fast = fast && length <= kTextCapacity;
#endif
  canvas.SetClip(text_clip);
  bool accepted;
  if (fast) {
    const auto x = AlignedX(box, options.align, first.width);
    const Point origin{Coordinate(static_cast<int>(x)), box.y};
#if MCUI_RENDER_TTF
    if (face.ttf != nullptr) {
      accepted = canvas.TextTtf(id, origin, text, *face.ttf, face.size, color);
    } else
#endif
        if (face.bitmap != nullptr) {
      accepted = !HasBitmapInk(*face.bitmap, text, length) ||
                 canvas.Text(id, origin, text, *face.bitmap, color);
    } else {
      accepted = canvas.Text(id, origin, text, face.scale, color);
    }
  } else {
    render::DrawIdGen ids;
#if MCUI_RENDER_TTF
    if (face.ttf != nullptr) {
      accepted = render::DrawTtfTextLayout(canvas, ids, id, box, text, length, *face.ttf, face.size,
                                           color, options);
    } else
#endif
        if (face.bitmap != nullptr) {
      accepted = render::DrawBitmapTextLayout(canvas, ids, id, box, text, length, *face.bitmap,
                                              color, options);
    } else if (canvas.PushClip(box)) {
      uint32_t part = 0;
      accepted = true;
      LayoutBuiltIn(text, length, face.scale, options,
                    [&](std::size_t, const TextLayoutLine& line, int width, int offset) {
                      const int y = box.y + offset;
                      if (y > std::numeric_limits<int16_t>::max()) {
                        return false;
                      }
                      accepted = DrawBuiltInLine(canvas, ids, id, part, text, line,
                                                 AlignedX(box, options.align, width), y, face.scale,
                                                 color);
                      return accepted;
                    });
      canvas.PopClip();
    } else {
      accepted = false;
    }
  }
  canvas.SetClip(previous_clip);
  return accepted;
}

bool PaintText(Canvas& canvas, uint32_t id, const Rect& rect, const char* text, TextRole role,
               Color color, const Theme& theme, bool centered) {
  const auto face = FaceFor(role, theme);
  const auto length = TextLength(text);
  TextLayoutLine first{};
  const auto layout = LayoutText(face, text, length, kSingleLine, &first);
  const int x = centered ? std::max(0, (rect.width - layout.bounds.width) / 2) : 0;
  const int y = std::max(0, (rect.height - LineHeight(face)) / 2);
  const Rect box = OffsetRect(rect, x, y, rect.width - x, rect.height - y);
  return DrawText(canvas, id, box, rect, text, length, face, color, kSingleLine, layout, first);
}

}

bool PaintFocus(Canvas& canvas, uint32_t id, const Rect& rect, int16_t radius, const Theme& theme) {
  return canvas.RoundRect(id, rect, radius, kTransparent, 1, theme.focus_ring);
}

bool IsDarkTheme(const Theme& theme) { return theme.bg.r < theme.text_primary.r; }

namespace {

int16_t PillRadius(const Rect& rect) { return std::min(rect.width, rect.height) / 2; }

void DrawCard(Canvas& canvas, WidgetId id, const Rect& rect, const Theme& theme, void* data) {
  if (theme.card_background != nullptr && theme.card_background->surface.Valid()) {
    DrawCardSkin(canvas, id, rect, *theme.card_background, data);
    return;
  }
  const auto radius = Coordinate(theme.radius + 2);
  CountDropped(data,
               canvas.RoundRect(SubDrawId(id, 0), rect, radius, theme.surface, 1, theme.border));
}

void DrawLabel(Canvas& canvas, WidgetId id, const Rect& rect, const LabelProps& props,
               const Theme& theme, void* data) {
  const Color role_color =
      props.role == TextRole::kCaption ? theme.text_secondary : theme.text_primary;
  const Color color = props.use_color_override ? props.color_override : role_color;
  const auto length = TextLength(props.text);
  const auto face = FaceFor(props.role, theme);
  const auto options = LabelOptions(props, rect.width);
  TextLayoutLine first{};
  const auto layout = LayoutText(face, props.text, length, options, &first);
  const int y = std::max(0, (rect.height - layout.bounds.height) / 2);
  const Rect box = OffsetRect(rect, 0, y, rect.width, rect.height - y);
  CountDropped(data, DrawText(canvas, SubDrawId(id, 0), box, box, props.text, length, face, color,
                              options, layout, first));
}

void DrawDivider(Canvas& canvas, WidgetId id, const Rect& rect, const Theme& theme, void* data) {
  CountDropped(data, canvas.FillRect(SubDrawId(id, 0), rect, theme.border));
}

void DrawProgressBar(Canvas& canvas, WidgetId id, const Rect& rect, float normalized,
                     const Theme& theme, void* data) {
  const int16_t radius = rect.height / 2;
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 0), rect, radius, theme.accent_muted));
  const Rect fill = OffsetRect(rect, 0, 0, ProportionalLength(rect.width, normalized), rect.height);
  if (!fill.Empty()) {
    CountDropped(data, canvas.RoundRect(SubDrawId(id, 1), fill, radius, theme.accent));
  }
}

void DrawProgressArc(Canvas& canvas, WidgetId id, const Rect& rect, float normalized,
                     int16_t thickness, const Theme& theme, void* data) {
  if (thickness <= 0) {
    return;
  }
  const int diameter = std::min(rect.width, rect.height);
  const Point center{Coordinate(rect.x + (rect.width - 1) / 2),
                     Coordinate(rect.y + (rect.height - 1) / 2)};
  const auto stroke = std::min<int16_t>(thickness, diameter);
  const auto radius = static_cast<int16_t>(std::max(0, (diameter - 1) / 2 - stroke / 2));
  constexpr int16_t kTop = -900;
  constexpr int16_t kFullTurn = 3600;
  CountDropped(data, canvas.Arc(SubDrawId(id, 0), center, radius, stroke, kTop, kTop + kFullTurn,
                                theme.accent_muted));
  const int sweep = ProportionalLength(kFullTurn, normalized);
  if (sweep > 0) {
    CountDropped(data, canvas.Arc(SubDrawId(id, 1), center, radius, stroke, kTop, kTop + sweep,
                                  theme.text_secondary));
  }
}

void DrawButton(Canvas& canvas, WidgetId id, const Rect& rect, const ButtonProps& props,
                const core::ClickableResult& state, const Theme& theme, void* data) {
  const bool primary = props.variant == ButtonVariant::kPrimary;
  const int16_t radius = PillRadius(rect);
  const int focus_gap = primary && state.focused && std::min(rect.width, rect.height) > 4 ? 2 : 0;
  if (primary) {
    const Color fill = !props.enabled  ? theme.disabled
                       : state.pressed ? theme.text_secondary
                                       : theme.accent;
    const Rect face = OffsetRect(rect, focus_gap, focus_gap, rect.width - 2 * focus_gap,
                                 rect.height - 2 * focus_gap);
    CountDropped(data, canvas.RoundRect(SubDrawId(id, 0), face, PillRadius(face), fill));
  } else {
    const Color fill = state.pressed ? theme.surface_pressed : theme.surface;
    CountDropped(data, canvas.RoundRect(SubDrawId(id, 0), rect, radius, fill, 1,
                                        props.enabled ? theme.border : theme.disabled));
  }

  const int inset = std::min<int>(radius, (rect.width - 1) / 2);
  const int progress = ProportionalLength(rect.width - 2 * inset, state.hold_progress);
  if (progress > 0) {
    const int height = std::min<int>(2, rect.height);
    const int y = std::max(0, rect.height - height - focus_gap - 2);
    CountDropped(data,
                 canvas.FillRect(SubDrawId(id, 1), OffsetRect(rect, inset, y, progress, height),
                                 primary ? theme.on_accent : theme.text_secondary));
  }
  const Color text_color =
      primary ? theme.on_accent : (props.enabled ? theme.text_primary : theme.disabled);
  const int padding = std::clamp<int>(theme.padding, 0, (rect.width - 1) / 2);
  const Rect text_rect = OffsetRect(rect, padding, 0, rect.width - 2 * padding, rect.height);
  CountDropped(data, PaintText(canvas, SubDrawId(id, 2), text_rect, props.label, TextRole::kBody,
                               text_color, theme, true));
  if (state.focused) {
    CountDropped(data, PaintFocus(canvas, SubDrawId(id, 3), rect, radius, theme));
  }
}

int SegmentEdge(uint64_t index, int width, std::size_t count) {
  const uint64_t scaled = index * width;
  return scaled == 0 ? 0 : static_cast<int>(1 + (scaled - 1) / count);
}

Rect SegmentRect(const Rect& rect, uint64_t index, std::size_t count) {
  const int start = SegmentEdge(index, rect.width, count);
  const int end = SegmentEdge(index + 1, rect.width, count);
  const int gap = std::clamp((end - start - 1) / 2, 0, 2);
  const int left = start + std::min(gap, start == 0 ? 2 : 1);
  const int right = end - std::min(gap, end == rect.width ? 2 : 1);
  const int inset = std::min(2, (rect.height - 1) / 2);
  return OffsetRect(rect, left, inset, right - left, rect.height - 2 * inset);
}

Rect SegmentSelectionRect(const Rect& rect, std::size_t count, std::size_t selected,
                          float visual_position) {
  if (visual_position == static_cast<float>(selected)) {
    return SegmentRect(rect, selected, count);
  }
  const auto last = std::min<std::size_t>(count - 1, std::numeric_limits<int>::max());
  const double position =
      std::isnan(visual_position) ? 0.0 : std::clamp<double>(visual_position, 0, last);
  const auto index = static_cast<std::size_t>(position);
  const double fraction = position - index;
  const Rect start = SegmentRect(rect, index, count);
  if (fraction == 0.0) {
    return start;
  }
  const Rect end = SegmentRect(rect, index + 1, count);
  const auto left = static_cast<int16_t>(std::lround(std::lerp(start.x, end.x, fraction)));
  const auto right =
      static_cast<int16_t>(std::lround(std::lerp(start.Right(), end.Right(), fraction)));
  return {left, start.y, static_cast<int16_t>(right - left), start.height};
}

void DrawSegmented(Canvas& canvas, WidgetId id, const Rect& rect,
                   const SegmentedControlProps& props, const SegmentedControlResult& state,
                   const Theme& theme, void* data) {
  if (props.option_count == 0 || props.options == nullptr) {
    return;
  }
  const int16_t radius = PillRadius(rect);
  const bool dark = IsDarkTheme(theme);
  const Color track = dark ? theme.surface : theme.surface_pressed;
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 0), rect, radius, track, 1, theme.border));
  const auto selected =
      std::min(static_cast<std::size_t>(std::max(0, state.selected)), props.option_count - 1);
  const Rect active = SegmentSelectionRect(rect, props.option_count, selected,
                                           state.visual_position);
  if (!active.Empty()) {
    const Color fill = dark ? theme.accent_muted : theme.surface;
    CountDropped(data, canvas.RoundRect(SubDrawId(id, 1), active, PillRadius(active), fill,
                                        dark ? 0 : 1, theme.border));
  }
  if (props.option_count <= static_cast<std::size_t>(rect.width)) {
    for (std::size_t i = 0; i < props.option_count; ++i) {
      const Rect segment = SegmentRect(rect, i, props.option_count);
      const int padding = std::min(2, segment.width / 2);
      const Rect text =
          OffsetRect(segment, padding, 0, segment.width - 2 * padding, segment.height);
      const Color enabled_color = i == selected ? theme.text_primary : theme.text_secondary;
      const Color color = props.enabled ? enabled_color : theme.disabled;
      CountDropped(data, PaintText(canvas, SubDrawId(id, static_cast<uint32_t>(i + 3)), text,
                                   props.options[i], TextRole::kBody, color, theme, true));
    }
  }
  if (state.focused) {
    CountDropped(data, PaintFocus(canvas, SubDrawId(id, 2), rect, radius, theme));
  }
}

void DrawSwitch(Canvas& canvas, WidgetId id, const Rect& rect, const SwitchProps& props,
                const core::ToggleableResult& state, const Theme& theme, void* data) {
  const int16_t radius = PillRadius(rect);
  const bool dark = IsDarkTheme(theme);
  const float t = std::isnan(state.visual_position)
                      ? 0.0f
                      : std::clamp(state.visual_position, 0.0f, 1.0f);
  Color track_color = theme.disabled;
  Color thumb_color = dark ? theme.surface_pressed : theme.surface;
  if (props.enabled) {
    const Color off_track = state.pressed ? theme.surface_pressed : theme.accent_muted;
    const Color off_thumb = dark ? theme.text_secondary : theme.surface;
    track_color = InterpolateColor(off_track, theme.accent, t);
    thumb_color = InterpolateColor(off_thumb, theme.on_accent, t);
  }
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 0), rect, radius, track_color));
  const int inset = std::min<int>(3, std::max(0, (std::min(rect.width, rect.height) - 1) / 2));
  const int diameter = std::min(rect.width, rect.height) - 2 * inset;
  const int x = inset + ProportionalLength(rect.width - 2 * inset - diameter, t);
  const Rect thumb = OffsetRect(rect, x, (rect.height - diameter) / 2, diameter, diameter);
  const bool outlined = props.enabled && !dark && t < 1.0f;
  const Color outline = outlined ? InterpolateColor(theme.border, thumb_color, t) : theme.border;
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 1), thumb, diameter / 2, thumb_color,
                                      outlined ? 1 : 0, outline));
  if (state.focused) {
    CountDropped(data, PaintFocus(canvas, SubDrawId(id, 2), rect, radius, theme));
  }
}

Rect SliderRect(const Rect& rect, bool horizontal, int along, int across, int length, int width) {
  return horizontal ? OffsetRect(rect, along, across, length, width)
                    : OffsetRect(rect, across, along, width, length);
}

void DrawSlider(Canvas& canvas, WidgetId id, const Rect& rect, const SliderProps& props,
                const core::RangeResult& state, const Theme& theme, void* data) {
  const bool horizontal = props.axis == core::Axis::kHorizontal;
  const int main_size = horizontal ? rect.width : rect.height;
  const int cross_size = horizontal ? rect.height : rect.width;
  const int diameter = std::min({14, main_size, cross_size});
  const int track_thickness = std::min(4, cross_size);
  const int track_start = diameter / 2;
  const int travel = main_size - diameter;
  const int track_cross = (cross_size - track_thickness) / 2;
  const int offset = ProportionalLength(travel, state.normalized);
  const Rect track =
      SliderRect(rect, horizontal, track_start, track_cross, travel + 1, track_thickness);
  const Rect fill =
      SliderRect(rect, horizontal, track_start, track_cross, offset + 1, track_thickness);
  const Rect thumb =
      SliderRect(rect, horizontal, offset, (cross_size - diameter) / 2, diameter, diameter);
  CountDropped(data,
               canvas.RoundRect(SubDrawId(id, 0), track, track_thickness / 2, theme.accent_muted));
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 1), fill, track_thickness / 2,
                                      props.enabled ? theme.accent : theme.disabled));
  const bool dark = IsDarkTheme(theme);
  const Color enabled_thumb = dark ? theme.text_primary : theme.surface;
  const Color thumb_color = props.enabled ? enabled_thumb : theme.disabled;
  const bool outlined = props.enabled && (!dark || state.dragging);
  const Color light_outline = state.dragging ? theme.accent : theme.text_secondary;
  const Color outline = dark ? theme.border : light_outline;
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 2), thumb, diameter / 2, thumb_color,
                                      outlined ? 1 : 0, outline));
  if (state.focused) {
    CountDropped(data, PaintFocus(canvas, SubDrawId(id, 3), rect, theme.radius, theme));
  }
}

void DrawIcon(Canvas& canvas, WidgetId id, const Rect& rect, const IconProps& props,
              const Theme& theme, void* data) {
  const auto& asset = *props.asset;
  const Point origin{Coordinate(rect.x + (rect.width - asset.width) / 2),
                     Coordinate(rect.y + (rect.height - asset.height) / 2)};
  const Color color = props.use_color_override ? props.color_override : theme.text_primary;
  CountDropped(data, canvas.AlphaMask(SubDrawId(id, 0), origin, asset, color));
}

void DrawImage(Canvas& canvas, WidgetId id, const Rect& rect, const ImageProps& props, const Theme&,
               void* data) {
  if (props.sample > render::SampleMode::kBilinear) {
    CountDropped(data, false);
    return;
  }
  const auto& surface = props.surface;
  const Rect src = SourceRect(surface, props.src_rect);
  const render::SurfaceView view{
      surface.RowBytes(src.y) + src.x * render::BytesPerPixel(surface.format), src.width,
      src.height, surface.stride_bytes, surface.format};
  float sx = static_cast<float>(rect.width) / src.width;
  float sy = static_cast<float>(rect.height) / src.height;
  switch (props.fit) {
    case ImageFit::kCenter:
      sx = sy = 1.0f;
      break;
    case ImageFit::kFill:
      break;
    case ImageFit::kContain:
      sx = sy = std::min(sx, sy);
      break;
    case ImageFit::kCover:
      sx = sy = std::max(sx, sy);
      break;
  }
  const bool unit_scale = sx == 1.0f && sy == 1.0f;
  const bool fill = props.fit == ImageFit::kFill;
  const int int_dx = rect.x + (fill ? 0 : (rect.width - src.width) / 2);
  const int int_dy = rect.y + (fill ? 0 : (rect.height - src.height) / 2);
  const auto t = canvas.Transform();
  const bool integer_translation = t.a == 1.0f && t.b == 0.0f && t.c == 0.0f && t.d == 1.0f &&
                                   std::isfinite(t.tx) && std::isfinite(t.ty) &&
                                   t.tx == std::trunc(t.tx) && t.ty == std::trunc(t.ty);
  const uint32_t draw_id = SubDrawId(id, 0);
  if (integer_translation && unit_scale && props.opacity == 255 && int_dx == Coordinate(int_dx) &&
      int_dy == Coordinate(int_dy)) {
    CountDropped(data, canvas.BlitSurface(draw_id, view, {Coordinate(int_dx), Coordinate(int_dy)},
                                          props.content_version, props.blend, props.dither));
    return;
  }
  const float dx = fill || unit_scale ? static_cast<float>(int_dx)
                                      : rect.x + (rect.width - src.width * sx) * 0.5f;
  const float dy = fill || unit_scale ? static_cast<float>(int_dy)
                                      : rect.y + (rect.height - src.height * sy) * 0.5f;
  using render::Matrix2D;
  const auto matrix = Matrix2D::Multiply(Matrix2D::Translate(dx, dy), Matrix2D::Scale(sx, sy));
  CountDropped(data, canvas.BlitTransform(draw_id, view, matrix, props.sample,
                                          props.content_version, props.blend, props.opacity,
                                          props.dither, {}, render::EdgeMode::kClamp));
}

void DrawBackdrop(Canvas& canvas, WidgetId id, const Rect& rect, const BackdropProps& props,
                  const Theme&, void* data) {
#if MCUI_RENDER_EFFECTS
  if (props.blur != nullptr && props.blur->radius > 0 && canvas.Transform().IsIdentity()) {
    CountDropped(data, canvas.CustomPixelPass(SubDrawId(id, 0), rect, render::EffectsPassStackBlur,
                                              props.blur, props.blur->radius,
                                              props.content_version));
    return;
  }
#endif
  if (props.fallback_tint.a != 0) {
    CountDropped(data, canvas.FillRect(SubDrawId(id, 0), rect, props.fallback_tint));
  }
}

void DrawListItem(Canvas& canvas, WidgetId id, const Rect& rect, const ListItemProps& props,
                  const core::ClickableResult& state, const Theme& theme, void* data) {
  const Color primary = props.enabled ? theme.text_primary : theme.disabled;
  const Color secondary = props.enabled ? theme.text_secondary : theme.disabled;
  const Color fill = state.pressed ? theme.surface_pressed : theme.surface;
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 0), rect, theme.radius, fill, 1,
                                      props.enabled ? theme.border : theme.disabled));

  const int padding = std::clamp<int>(theme.padding, 0, (rect.width - 1) / 2);
  int left = padding;
  int right = rect.width - padding;
  if (props.icon != nullptr && props.icon->data != nullptr) {
    const Point origin{Coordinate(rect.x + left),
                       Coordinate(rect.y + (rect.height - props.icon->height) / 2)};
    CountDropped(data, canvas.AlphaMask(SubDrawId(id, 1), origin, *props.icon, primary));
    left += props.icon->width + padding;
  }
  if (props.show_chevron) {
    constexpr int kChevronWidth = 5;
    constexpr int kChevronHalfHeight = 4;
    const int16_t x = Coordinate(rect.x + right - kChevronWidth);
    const int16_t y = Coordinate(rect.y + rect.height / 2);
    const Point top{x, Coordinate(y - kChevronHalfHeight)};
    const Point middle{Coordinate(x + kChevronWidth - 1), y};
    const Point bottom{x, Coordinate(y + kChevronHalfHeight)};
    CountDropped(data, canvas.Line(SubDrawId(id, 5), top, middle, 1, secondary));
    CountDropped(data, canvas.Line(SubDrawId(id, 6), middle, bottom, 1, secondary));
    right -= kChevronWidth + padding;
  }
  if (TextLength(props.trailing_text) != 0) {
    const int width = std::min(TextWidth(props.trailing_text, TextRole::kCaption, theme),
                               std::max(0, right - left - padding));
    const Rect trailing = OffsetRect(rect, right - width, 0, width, rect.height);
    CountDropped(data, PaintText(canvas, SubDrawId(id, 4), trailing, props.trailing_text,
                                 TextRole::kCaption, secondary, theme, false));
    right -= width + padding;
  }
  const int text_width = std::max(0, right - left);
  const bool has_subtitle = TextLength(props.subtitle) != 0;
  const int line_gap = has_subtitle ? 3 : 0;
  const int title_height = has_subtitle ? TextHeight(TextRole::kBody, theme) : rect.height;
  const int subtitle_height = has_subtitle ? TextHeight(TextRole::kCaption, theme) : 0;
  const int top = std::max(0, (rect.height - title_height - line_gap - subtitle_height) / 2);
  const Rect title = OffsetRect(rect, left, top, text_width, title_height);
  CountDropped(data, PaintText(canvas, SubDrawId(id, 2), title, props.title, TextRole::kBody,
                               primary, theme, false));
  if (has_subtitle) {
    const Rect subtitle =
        OffsetRect(rect, left, top + title_height + line_gap, text_width, subtitle_height);
    CountDropped(data, PaintText(canvas, SubDrawId(id, 3), subtitle, props.subtitle,
                                 TextRole::kCaption, secondary, theme, false));
  }
  if (state.focused) {
    CountDropped(data, PaintFocus(canvas, SubDrawId(id, 7), rect, theme.radius, theme));
  }
}

void DrawScrollbar(Canvas& canvas, WidgetId id, const Rect& viewport, const ScrollbarState& state,
                   const Theme& theme, void* data) {
  constexpr int kThickness = 3;
  constexpr int kMinimumLength = 12;
  const bool horizontal = state.axis == core::Axis::kHorizontal;
  const int extent = horizontal ? viewport.width : viewport.height;
  const int across = horizontal ? viewport.height : viewport.width;
  const float fraction = state.viewport_extent / (state.viewport_extent + state.max_offset);
  const int length =
      std::clamp(ProportionalLength(extent, fraction), std::min(kMinimumLength, extent), extent);
  const float normalized =
      std::isfinite(state.offset) ? std::clamp(state.offset / state.max_offset, 0.0f, 1.0f) : 0.0f;
  const int along = ProportionalLength(extent - length, normalized);
  const int thickness = std::min(kThickness, across);
  const Rect thumb = SliderRect(viewport, horizontal, along, across - thickness, length, thickness);
  CountDropped(data, canvas.RoundRect(SubDrawId(id, 0), thumb, thickness / 2,
                                      state.dragging ? theme.focus_ring : theme.text_secondary));
}
}

int TextWidth(const char* text, TextRole role, const Theme& theme) {
  return LayoutText(FaceFor(role, theme), text, TextLength(text), kSingleLine).bounds.width;
}

int TextHeight(TextRole role, const Theme& theme) { return LineHeight(FaceFor(role, theme)); }

render::Size MeasureLabel(const LabelProps& props, const Theme& theme, int16_t width) {
  return LayoutText(FaceFor(props.role, theme), props.text, TextLength(props.text),
                    LabelOptions(props, width))
      .bounds;
}

bool DrawClippedText(Canvas& canvas, uint32_t id, const Rect& box, const Rect& clip,
                     const char* text, TextRole role, Color color, const Theme& theme,
                     TextAlign align) {
  if (color.a == 0 || clip.Empty() || box.Empty()) {
    return true;
  }
  const auto face = FaceFor(role, theme);
  const auto length = TextLength(text);
  auto options = kSingleLine;
  options.align = align;
  TextLayoutLine first{};
  const auto layout = LayoutText(face, text, length, options, &first);
  return DrawText(canvas, id, box, clip, text, length, face, color, options, layout, first);
}

Color ScaleAlpha(Color color, float opacity) {
  color.a = static_cast<uint8_t>(std::lround(color.a * opacity));
  return color;
}

Rect SourceRect(const render::SurfaceView& surface, const Rect& requested) {
  if (!surface.Valid()) {
    return {};
  }
  const Rect full{0, 0, surface.width, surface.height};
  return requested.Empty() ? full : full.Intersect(requested);
}

void DrawCardSkin(Canvas& canvas, WidgetId id, const Rect& rect, const NineSliceSurface& skin,
                  void* data) {
  const Rect src = SourceRect(skin.surface, skin.src_rect);
  if (skin.opacity == 0 || src.Empty()) {
    return;
  }
  const auto base = std::min(SubDrawId(id, 0), std::numeric_limits<uint32_t>::max() - 8u);
  CountDropped(data,
               canvas.BlitNineSlice(base, skin.surface, src, skin.insets, rect, skin.sample,
                                    skin.content_version, skin.blend, skin.opacity, skin.dither));
}

const StyleHooks& DefaultStyles() {
  static constexpr StyleHooks kStyles{
      .draw_card = DrawCard,
      .draw_label = DrawLabel,
      .draw_divider = DrawDivider,
      .draw_progress_bar = DrawProgressBar,
      .draw_progress_arc = DrawProgressArc,
      .draw_button = DrawButton,
      .draw_switch = DrawSwitch,
      .draw_slider = DrawSlider,
      .draw_icon = DrawIcon,
      .draw_list_item = DrawListItem,
      .draw_scrollbar = DrawScrollbar,
      .draw_segmented = DrawSegmented,
      .draw_image = DrawImage,
      .draw_backdrop = DrawBackdrop,
  };
  return kStyles;
}

}
