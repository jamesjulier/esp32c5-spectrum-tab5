#include "mooncake_ui/render/canvas.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <numbers>
#include <string_view>
#include <utility>

#include "mooncake_ui/render/frame_arena.h"
#include "ttf_internal.h"

namespace mcui::render {
#if MCUI_RENDER_VECTOR
namespace detail {
bool HashStrokePattern(const StrokePattern& pattern, uint64_t& value);
}
#endif

namespace {

bool TranslatePoint(Point& point, int64_t dx, int64_t dy) {
  constexpr int64_t kMin = std::numeric_limits<int16_t>::min();
  constexpr int64_t kMax = std::numeric_limits<int16_t>::max();
  const int64_t x = point.x + dx;
  const int64_t y = point.y + dy;
  if (x < kMin || x > kMax || y < kMin || y > kMax) {
    return false;
  }
  point = {static_cast<int16_t>(x), static_cast<int16_t>(y)};
  return true;
}

void TranslateHint(Rect& hint, int64_t dx, int64_t dy) {
  if (hint.Empty()) {
    return;
  }
  Point origin{hint.x, hint.y};
  constexpr int kMax = std::numeric_limits<int16_t>::max();
  if (!TranslatePoint(origin, dx, dy) || origin.x + hint.width - 1 > kMax ||
      origin.y + hint.height - 1 > kMax) {
    hint = {};
  } else {
    hint.x = origin.x;
    hint.y = origin.y;
  }
}

constexpr bool ValidBlend(BlendMode blend) {
#if MCUI_RENDER_EFFECTS
  return blend <= BlendMode::kSrcIn;
#else
  return blend <= BlendMode::kSrc;
#endif
}

SurfaceView SubSurfaceView(const SurfaceView& src, const Rect& rect) {
  const uint8_t* pixels = src.RowBytes(rect.y) + int32_t{rect.x} * BytesPerPixel(src.format);
  return {pixels, rect.width, rect.height, src.stride_bytes, src.format};
}

std::array<int32_t, 4> SliceEdges(int32_t origin, int32_t size, int32_t first, int32_t last) {
  if (size < first + last) {
    first = size * first / (first + last);
    last = size - first;
  }
  return {origin, origin + first, origin + size - last, origin + size};
}

uint64_t Fnv1a64(const char* bytes, std::size_t length) {
  uint64_t hash = 14695981039346656037ull;
  for (std::size_t i = 0; i < length; ++i) {
    hash = (hash ^ static_cast<uint8_t>(bytes[i])) * 1099511628211ull;
  }
  return hash;
}

std::string_view CopyText(decltype(DrawCmd{}.payload.text)& text, const char* str,
                          FrameArena* arena, uint32_t& truncated_count) {
  std::size_t length = std::strlen(str);
  constexpr std::size_t kInlineCapacity = sizeof(text.text);
  if (length > kInlineCapacity && arena != nullptr) {
    if (length > std::numeric_limits<uint32_t>::max()) {
      return {};
    }
    const char* copied = arena->CopyString(str, length);
    if (copied == nullptr) {
      return {};
    }
    const uint64_t h = Fnv1a64(copied, length);
    text.is_external = true;
    text.external = {copied, static_cast<uint32_t>(length), static_cast<uint32_t>(h),
                     static_cast<uint32_t>(h >> 32)};
    return {copied, length};
  }
  if (length > kInlineCapacity) {
    std::size_t prefix = 0;
    for (std::size_t cursor = 0; cursor < kInlineCapacity;) {
      DecodeUtf8Next(str, length, cursor);
      if (cursor > kInlineCapacity) {
        break;
      }
      prefix = cursor;
    }
    length = prefix;
    ++truncated_count;
  }
  text.text_len = static_cast<uint8_t>(length);
  std::memcpy(text.text, str, length);
  return {text.text, length};
}

}

Canvas::Canvas(DisplayList& list, const Rect& viewport, FrameArena* arena)
    : list_(list), viewport_(viewport), clip_(viewport), arena_(arena) {}

void Canvas::SetFrameArena(FrameArena* arena) { arena_ = arena; }
FrameArena* Canvas::GetFrameArena() const { return arena_; }
uint32_t Canvas::TruncatedTextCount() const { return truncated_text_count_; }
uint32_t Canvas::IgnoredTransformCount() const { return ignored_transform_cmds_; }

void Canvas::SetLayer(uint8_t z_layer) { z_layer_ = z_layer; }
uint8_t Canvas::Layer() const { return z_layer_; }
void Canvas::SetClip(const Rect& clip) { clip_ = ClipBounds().Intersect(clip); }
void Canvas::ResetClip() { clip_ = ClipBounds(); }
Rect Canvas::Clip() const { return clip_; }

const Rect& Canvas::ClipBounds() const {
  return clip_depth_ == 0 ? viewport_ : clip_stack_[clip_depth_ - 1].bounds;
}

bool Canvas::PushClip(const Rect& clip) {
  if (clip_depth_ == kMaxClipStackDepth) {
    return false;
  }
  const Rect bounds = clip_.Intersect(clip);
  clip_stack_[clip_depth_++] = {bounds, clip_};
  clip_ = bounds;
  return true;
}

bool Canvas::PopClip() {
  if (clip_depth_ <= min_clip_depth_) {
    return false;
  }
  clip_ = clip_stack_[--clip_depth_].previous;
  return true;
}

ClipGuard Canvas::EnterClipScope(const Rect& clip) {
  ClipGuard guard{clip_depth_, min_clip_depth_, clip_, z_layer_};
  guard.active = PushClip(clip);
  if (guard.active) {
    guard.saved_transform_depth = transform_depth_;
    guard.saved_min_transform_depth = min_transform_depth_;
    guard.saved_transform = transform_;
    guard.saved_quality = quality_;
    guard.saved_alpha_mask = alpha_mask_;
    min_clip_depth_ = clip_depth_;
    min_transform_depth_ = transform_depth_;
  }
  return guard;
}

void Canvas::ExitClipScope(const ClipGuard& guard) {
  if (!guard.active) {
    return;
  }
  clip_depth_ = guard.saved_depth;
  min_clip_depth_ = guard.saved_min_depth;
  clip_ = guard.saved_clip;
  z_layer_ = guard.saved_layer;
  transform_depth_ = guard.saved_transform_depth;
  min_transform_depth_ = guard.saved_min_transform_depth;
  transform_ = guard.saved_transform;
  quality_ = guard.saved_quality;
  alpha_mask_ = guard.saved_alpha_mask;
}

bool Canvas::PushTransform(const Matrix2D& matrix) {
  if (transform_depth_ == kMaxTransformStackDepth) {
    return false;
  }
  const Matrix2D combined = Matrix2D::Multiply(transform_, matrix);
  if (!combined.IsFinite()) {
    return false;
  }
  transform_stack_[transform_depth_++] = transform_;
  transform_ = combined;
  return true;
}

bool Canvas::PopTransform() {
  if (transform_depth_ <= min_transform_depth_) {
    return false;
  }
  transform_ = transform_stack_[--transform_depth_];
  return true;
}

Matrix2D Canvas::Transform() const { return transform_; }
void Canvas::SetQuality(QualityHint quality) { quality_ = quality; }
QualityHint Canvas::Quality() const { return quality_; }

DrawCmd Canvas::MakeCommand(uint32_t id, CmdType type, const Rect& bounds, Color color,
                            const Rect& dirty_hint) const {
  return {.id = id,
          .z_layer = z_layer_,
          .type = type,
          .bounds = bounds,
          .clip = clip_,
          .dirty_hint = dirty_hint,
          .color = color};
}

bool Canvas::SetAlphaMask(const AlphaMaskDesc* desc) {
  if (desc != nullptr && !desc->Valid()) {
    return false;
  }
  alpha_mask_ = desc;
  return true;
}

void Canvas::ClearAlphaMask() { alpha_mask_ = nullptr; }

const AlphaMaskDesc* Canvas::AlphaMask() const { return alpha_mask_; }

void Canvas::BindAlphaMask(DrawCmd& cmd) const {
  if (alpha_mask_ == nullptr) {
    return;
  }
  const auto& [mask, origin, version] = *alpha_mask_;
  uint64_t hash = 14695981039346656037ull;
  const auto mix = [&](uint64_t value, std::size_t bytes) {
    for (std::size_t i = 0; i < bytes; ++i) {
      hash = (hash ^ static_cast<uint8_t>(value)) * 1099511628211ull;
      value >>= 8;
    }
  };
  mix(reinterpret_cast<std::uintptr_t>(mask.data), sizeof(std::uintptr_t));
  mix(static_cast<uint16_t>(mask.width), sizeof(mask.width));
  mix(static_cast<uint16_t>(mask.height), sizeof(mask.height));
  mix(static_cast<uint32_t>(mask.stride_bytes), sizeof(mask.stride_bytes));
  mix(static_cast<uint8_t>(mask.format), sizeof(mask.format));
  mix(static_cast<uint16_t>(origin.x), sizeof(origin.x));
  mix(static_cast<uint16_t>(origin.y), sizeof(origin.y));
  mix(version, sizeof(version));
  cmd.alpha_mask = alpha_mask_;
  cmd.alpha_mask_hash = hash;
  if (cmd.blend_mode == BlendMode::kSrcOver
#if MCUI_RENDER_EFFECTS
      || cmd.blend_mode == BlendMode::kAdd || cmd.blend_mode == BlendMode::kMultiply ||
          cmd.blend_mode == BlendMode::kScreen
#endif
  ) {
    cmd.clip = cmd.clip.Intersect({origin.x, origin.y, mask.width, mask.height});
  }
}

bool Canvas::PushCommand(DrawCmd cmd) {
  BindAlphaMask(cmd);
  return list_.Push(cmd);
}

Rect Canvas::GeometryBounds(int64_t left, int64_t top, int64_t right, int64_t bottom) const {
  constexpr int kMin = std::numeric_limits<int16_t>::min();
  constexpr int kMax = std::numeric_limits<int16_t>::max();
  if (left < kMin || top < kMin || right - left > kMax || bottom - top > kMax) {
    left = std::max<int64_t>(left, viewport_.x);
    top = std::max<int64_t>(top, viewport_.y);
    right = std::min<int64_t>(right, static_cast<int>(viewport_.x) + viewport_.width);
    bottom = std::min<int64_t>(bottom, static_cast<int>(viewport_.y) + viewport_.height);
  }
  if (left >= right || top >= bottom || left > kMax || top > kMax) {
    return {};
  }
  return {static_cast<int16_t>(left), static_cast<int16_t>(top), static_cast<int16_t>(right - left),
          static_cast<int16_t>(bottom - top)};
}

bool Canvas::GetPrimitiveTranslation(int64_t& dx, int64_t& dy) {
  if (transform_.IsIdentity()) {
    return true;
  }
  if (!detail::IsIntegerTranslation(transform_)) {
    ++ignored_transform_cmds_;
    return true;
  }
  // The nearest float inside either endpoint leaves room for int16_t coordinates and extents.
  constexpr float kLimit = 0x1p63f;
  if (transform_.tx <= -kLimit || transform_.tx >= kLimit ||
      transform_.ty <= -kLimit || transform_.ty >= kLimit) {
    return false;
  }
  dx = static_cast<int64_t>(transform_.tx);
  dy = static_cast<int64_t>(transform_.ty);
  return true;
}

bool Canvas::TranslatePrimitive(Point& origin, Rect& dirty_hint, Point* second) {
  int64_t dx = 0;
  int64_t dy = 0;
  if (!GetPrimitiveTranslation(dx, dy)) {
    return false;
  }
  if (dx == 0 && dy == 0) {
    return true;
  }
  TranslateHint(dirty_hint, dx, dy);
  return TranslatePoint(origin, dx, dy) &&
         (second == nullptr || TranslatePoint(*second, dx, dy));
}

bool Canvas::Clear(uint32_t id, Color color) {
  DrawCmd cmd = MakeCommand(id, CmdType::kFillRect, viewport_, color, {});
  cmd.opaque = color.a == 255;
  return !viewport_.Empty() && list_.Push(cmd);
}

bool Canvas::FillRect(uint32_t id, const Rect& rect, Color color, const Rect& dirty_hint) {
  int64_t dx = 0;
  int64_t dy = 0;
  if (!GetPrimitiveTranslation(dx, dy)) {
    return false;
  }
  Rect bounds = rect;
  Rect hint = dirty_hint;
  if (dx != 0 || dy != 0) {
    const int64_t left = rect.x + dx;
    const int64_t top = rect.y + dy;
    bounds = GeometryBounds(left, top, left + rect.width, top + rect.height);
    if (!bounds.Intersects(viewport_)) {
      return false;
    }
    TranslateHint(hint, dx, dy);
  }
  DrawCmd cmd = MakeCommand(id, CmdType::kFillRect, bounds, color, hint);
  cmd.opaque = color.a == 255;
  return !bounds.Empty() && PushCommand(cmd);
}

bool Canvas::RoundRect(uint32_t id, const Rect& rect, int16_t radius, Color fill_color,
                       int16_t border_width, Color border_color, const Rect& dirty_hint) {
  Point origin{rect.x, rect.y};
  Rect hint = dirty_hint;
  if (!TranslatePrimitive(origin, hint)) {
    return false;
  }
  DrawCmd cmd = MakeCommand(id, CmdType::kRoundRect,
                            {origin.x, origin.y, rect.width, rect.height}, fill_color, hint);
  cmd.opaque = radius <= 0 && fill_color.a == 255 && (border_width <= 0 || border_color.a == 255);
  std::construct_at(&cmd.payload.round_rect,
                    decltype(cmd.payload.round_rect){radius, border_width, border_color});
  return !rect.Empty() && PushCommand(cmd);
}

bool Canvas::Line(uint32_t id, Point p0, Point p1, int16_t thickness, Color color,
                  const Rect& dirty_hint) {
  Rect hint = dirty_hint;
  if (!TranslatePrimitive(p0, hint, &p1) || thickness <= 0) {
    return false;
  }
  const int leading_pad = (thickness + 1) / 2;
  const int trailing_pad = thickness / 2 + 1;
  const Rect bounds = GeometryBounds(std::min(p0.x, p1.x) - leading_pad,
                                     std::min(p0.y, p1.y) - leading_pad,
                                     std::max(p0.x, p1.x) + trailing_pad,
                                     std::max(p0.y, p1.y) + trailing_pad);
  DrawCmd cmd = MakeCommand(id, CmdType::kLine, bounds, color, hint);
  std::construct_at(&cmd.payload.line, decltype(cmd.payload.line){p0, p1, thickness});
  return !bounds.Empty() && PushCommand(cmd);
}

bool Canvas::Arc(uint32_t id, Point center, int16_t radius, int16_t thickness, int16_t start_deg_10,
                 int16_t end_deg_10, Color color, const Rect& dirty_hint) {
  Rect hint = dirty_hint;
  if (!TranslatePrimitive(center, hint) || radius < 0 || thickness <= 0) {
    return false;
  }
  const int leading_extent = radius + (thickness + 1) / 2;
  const int trailing_extent = radius + thickness / 2 + 1;
  Rect bounds = GeometryBounds(center.x - leading_extent, center.y - leading_extent,
                               center.x + trailing_extent, center.y + trailing_extent);
  constexpr int kFullTurn = 3600;
  const int delta = int{end_deg_10} - start_deg_10;
  if (!bounds.Empty() && std::abs(delta) < kFullTurn) {
    constexpr int kQuarterTurn = kFullTurn / 4;
    constexpr float kRadiansPerTenthDegree = std::numbers::pi_v<float> / 1800.0f;
    constexpr float kPad = 2.0f;
    const int start = (start_deg_10 % kFullTurn + kFullTurn) % kFullTurn;
    const int end = start + (delta % kFullTurn + kFullTurn) % kFullTurn;
    const float outer = radius + thickness * 0.5f + 0.5f;
    const float inner = std::max(0.0f, radius - thickness * 0.5f - 0.5f);
    float min_x = outer;
    float min_y = outer;
    float max_x = -outer;
    float max_y = -outer;
    const auto include_angle = [&](int angle) {
      const float cosine = std::cos(angle * kRadiansPerTenthDegree);
      const float sine = std::sin(angle * kRadiansPerTenthDegree);
      min_x = std::min({min_x, inner * cosine, outer * cosine});
      min_y = std::min({min_y, inner * sine, outer * sine});
      max_x = std::max({max_x, inner * cosine, outer * cosine});
      max_y = std::max({max_y, inner * sine, outer * sine});
    };
    include_angle(start);
    include_angle(end);
    for (int angle = (start / kQuarterTurn + 1) * kQuarterTurn; angle < end;
         angle += kQuarterTurn) {
      include_angle(angle);
    }
    const int left = std::max(int{bounds.x}, static_cast<int>(std::floor(center.x + min_x - kPad)));
    const int top = std::max(int{bounds.y}, static_cast<int>(std::floor(center.y + min_y - kPad)));
    const int right = std::min(bounds.x + bounds.width,
                               static_cast<int>(std::ceil(center.x + max_x + kPad)));
    const int bottom = std::min(bounds.y + bounds.height,
                                static_cast<int>(std::ceil(center.y + max_y + kPad)));
    const Rect sector = GeometryBounds(left, top, right, bottom);
    if (!sector.Empty()) {
      bounds = sector;
    }
  }
  DrawCmd cmd = MakeCommand(id, CmdType::kArc, bounds, color, hint);
  std::construct_at(&cmd.payload.arc,
                    decltype(cmd.payload.arc){center, radius, thickness, start_deg_10, end_deg_10});
  return !bounds.Empty() && PushCommand(cmd);
}

bool Canvas::Text(uint32_t id, Point origin, const char* str, uint8_t scale, Color color,
                  const Rect& dirty_hint) {
  Rect hint = dirty_hint;
  if (!TranslatePrimitive(origin, hint) || str == nullptr || scale == 0) {
    return false;
  }
  decltype(DrawCmd{}.payload.text) text{
      .origin = origin, .scale = scale, .text_len = 0, .is_external = false, .text = {}};
  const std::size_t length = CopyText(text, str, arena_, truncated_text_count_).size();
  if (length == 0) {
    return false;
  }
  const int64_t width = (static_cast<int64_t>(length) * 6 - 1) * scale;
  const Rect bounds = GeometryBounds(origin.x, origin.y, origin.x + width, origin.y + 7 * scale);
  DrawCmd cmd = MakeCommand(id, CmdType::kText, bounds, color, hint);
  std::construct_at(&cmd.payload.text, text);
  return !bounds.Empty() && PushCommand(cmd);
}

bool Canvas::Text(uint32_t id, Point origin, const char* str, const BitmapFont& font, Color color,
                  const Rect& dirty_hint) {
  Rect hint = dirty_hint;
  if (!TranslatePrimitive(origin, hint) || str == nullptr) {
    return false;
  }
  decltype(DrawCmd{}.payload.text) text{
      .origin = origin, .scale = 1, .text_len = 0, .is_external = false, .font = &font, .text = {}};
  const std::string_view bytes = CopyText(text, str, arena_, truncated_text_count_);

  int64_t pen_x = origin.x;
  const int baseline_y = origin.y + font.baseline;
  int64_t left = std::numeric_limits<int64_t>::max();
  int64_t right = std::numeric_limits<int64_t>::min();
  int top = std::numeric_limits<int>::max();
  int bottom = std::numeric_limits<int>::min();
  for (std::size_t cursor = 0; cursor < bytes.size();) {
    int advance = 0;
    const auto placement = font.PlaceGlyph(DecodeUtf8Next(bytes.data(), bytes.size(), cursor),
                                           advance, baseline_y);
    if (placement.glyph != nullptr) {
      const int64_t x = pen_x + placement.x;
      left = std::min(left, x);
      top = std::min(top, placement.y);
      right = std::max(right, x + placement.glyph->width);
      bottom = std::max(bottom, placement.y + placement.glyph->height);
    }
    pen_x += advance;
  }
  if (left >= right) {
    return false;
  }
  const Rect bounds = GeometryBounds(left, top, right, bottom);
  DrawCmd cmd = MakeCommand(id, CmdType::kText, bounds, color, hint);
  std::construct_at(&cmd.payload.text, text);
  return !bounds.Empty() && PushCommand(cmd);
}

#if MCUI_RENDER_TTF
bool Canvas::TextTtf(uint32_t id, Point origin, const char* utf8, const TtfFont& font,
                     float size_px, Color color, uint32_t content_version, BlendMode blend,
                     bool dither, const Rect& dirty_hint) {
  Rect hint = dirty_hint;
  if (!TranslatePrimitive(origin, hint) || utf8 == nullptr || !font.Valid() ||
      !std::isfinite(size_px) || size_px <= 0 || !ValidBlend(blend)) {
    return false;
  }
  return PushTtfText(id, origin, utf8, std::strlen(utf8), font, size_px, color, content_version,
                     blend, dither, hint, 0);
}

bool Canvas::TextTtfN(uint32_t id, Point origin, const char* utf8, std::size_t length,
                      const TtfFont& font, float size_px, Color color, uint32_t content_version,
                      BlendMode blend, bool dither, const Rect& dirty_hint,
                      uint8_t trailing_ellipsis_dots) {
  Rect hint = dirty_hint;
  return TranslatePrimitive(origin, hint) &&
         PushTtfText(id, origin, utf8, length, font, size_px, color, content_version, blend,
                     dither, hint, trailing_ellipsis_dots);
}

bool Canvas::PushTtfText(uint32_t id, Point origin, const char* utf8, std::size_t length,
                         const TtfFont& font, float size_px, Color color, uint32_t content_version,
                         BlendMode blend, bool dither, const Rect& dirty_hint,
                         uint8_t trailing_ellipsis_dots) {
  if (trailing_ellipsis_dots > 3 || (length != 0 && utf8 == nullptr)) {
    return false;
  }
  if (length == 0 && trailing_ellipsis_dots == 0) {
    return true;
  }
  if (!font.Valid() || !std::isfinite(size_px) || size_px <= 0 || !ValidBlend(blend)) {
    return false;
  }
  if (length != 0 && arena_ != nullptr) {
    utf8 = arena_->CopyString(utf8, length);
    if (utf8 == nullptr) {
      return false;
    }
  }
  const uint16_t quantized = detail::QuantizeTtfSize(size_px);
  detail::TtfGlyphRun run(font, utf8, length, quantized * 0.25f, origin, trailing_ellipsis_dots);
  detail::TtfPlacement glyph;
  int left = std::numeric_limits<int>::max();
  int top = left;
  int right = std::numeric_limits<int>::min();
  int bottom = right;
  while (run.Next(glyph)) {
    if (glyph.width > 0 && glyph.height > 0) {
      left = std::min(left, glyph.x);
      top = std::min(top, glyph.y);
      right = std::max(right, glyph.x + glyph.width);
      bottom = std::max(bottom, glyph.y + glyph.height);
    }
  }
  if (left >= right || top >= bottom) {
    return true;
  }
  const Rect bounds = GeometryBounds(left, top, right, bottom);
  if (bounds.Empty()) {
    return true;
  }
  const uint64_t hash = (Fnv1a64(utf8, length) ^ trailing_ellipsis_dots) * 1099511628211ull;
  DrawCmd cmd = MakeCommand(id, CmdType::kTtfText, bounds, color, dirty_hint);
  cmd.content_version = content_version;
  cmd.blend_mode = blend;
  cmd.dither = dither;
  std::construct_at(&cmd.payload.ttf_text,
                    decltype(cmd.payload.ttf_text){&font, utf8, length, hash, font.FontId(),
                                                   font.FontVersion(), origin, quantized,
                                                   trailing_ellipsis_dots});
  return PushCommand(cmd);
}
#endif

bool Canvas::Blit(uint32_t id, Point dst, const uint16_t* pixels, int16_t src_w, int16_t src_h,
                  int16_t src_stride, bool opaque, const Rect& dirty_hint) {
  Rect hint = dirty_hint;
  if (!TranslatePrimitive(dst, hint) || pixels == nullptr || src_w <= 0 || src_h <= 0 ||
      src_stride < src_w) {
    return false;
  }
  const Rect bounds{dst.x, dst.y, src_w, src_h};
  DrawCmd cmd = MakeCommand(id, CmdType::kBlit, bounds, {}, hint);
  cmd.opaque = opaque;
  std::construct_at(&cmd.payload.blit,
                    decltype(cmd.payload.blit){pixels, src_w, src_h, src_stride, dst});
  return PushCommand(cmd);
}

bool Canvas::AlphaMask(uint32_t id, Point dst, const uint8_t* mask_data, int16_t src_w,
                       int16_t src_h, int16_t src_stride_bytes, uint8_t bpp, Color color,
                       const Rect& dirty_hint) {
  Rect hint = dirty_hint;
  if (!TranslatePrimitive(dst, hint) || mask_data == nullptr || src_w <= 0 || src_h <= 0 ||
      (bpp != 1 && bpp != 4 && bpp != 8) ||
      src_stride_bytes < (src_w * bpp + 7) / 8) {
    return false;
  }
  const Rect bounds{dst.x, dst.y, src_w, src_h};
  DrawCmd cmd = MakeCommand(id, CmdType::kAlphaMask, bounds, color, hint);
  std::construct_at(
      &cmd.payload.alpha_mask,
      decltype(cmd.payload.alpha_mask){mask_data, src_w, src_h, src_stride_bytes, dst, bpp});
  return PushCommand(cmd);
}

bool Canvas::AlphaMask(uint32_t id, Point dst, const AlphaMaskAsset& asset, Color color,
                       const Rect& dirty_hint) {
  return AlphaMask(id, dst, asset.data, asset.width, asset.height, asset.stride_bytes, asset.bpp,
                   color, dirty_hint);
}

bool Canvas::BlitSurface(uint32_t id, const SurfaceView& src, Point dst, uint32_t content_version,
                         BlendMode blend, bool dither, const Rect& dirty_hint) {
  const SampleMode sample =
      quality_ == QualityHint::kFast ? SampleMode::kNearest : SampleMode::kBilinear;
  return BlitTransform(id, src, Matrix2D::Translate(dst.x, dst.y), sample, content_version, blend,
                       255, dither, dirty_hint);
}

bool Canvas::BlitSubSurface(uint32_t id, const SurfaceView& src, const Rect& src_rect, Point dst,
                            uint32_t content_version, BlendMode blend, bool dither,
                            const Rect& dirty_hint) {
  return src.Valid() && Rect{0, 0, src.width, src.height}.Contains(src_rect) &&
         BlitSurface(id, SubSurfaceView(src, src_rect), dst, content_version, blend, dither,
                     dirty_hint);
}

bool Canvas::BlitNineSlice(uint32_t id_base, const SurfaceView& src, const Rect& src_rect,
                          const NineSliceInsets& insets, const Rect& dst_rect, SampleMode sample,
                          uint32_t content_version, BlendMode blend, uint8_t opacity, bool dither) {
  if (!src.Valid() || !Rect{0, 0, src.width, src.height}.Contains(src_rect) || dst_rect.Empty() ||
      insets.left < 0 || insets.top < 0 || insets.right < 0 || insets.bottom < 0 ||
      int32_t{insets.left} + insets.right > src_rect.width ||
      int32_t{insets.top} + insets.bottom > src_rect.height ||
      id_base > std::numeric_limits<uint32_t>::max() - 8 || !ValidBlend(blend) ||
      sample > SampleMode::kBilinear) {
    return false;
  }

  const auto src_x = SliceEdges(src_rect.x, src_rect.width, insets.left, insets.right);
  const auto src_y = SliceEdges(src_rect.y, src_rect.height, insets.top, insets.bottom);
  const auto dst_x = SliceEdges(dst_rect.x, dst_rect.width, insets.left, insets.right);
  const auto dst_y = SliceEdges(dst_rect.y, dst_rect.height, insets.top, insets.bottom);
  std::array<DrawCmd, 9> commands{};
  std::size_t visible_count = 0;
  for (uint32_t cell = 0; cell < commands.size(); ++cell) {
    const uint32_t col = cell % 3;
    const uint32_t row = cell / 3;
    const Rect cell_src{static_cast<int16_t>(src_x[col]), static_cast<int16_t>(src_y[row]),
                        static_cast<int16_t>(src_x[col + 1] - src_x[col]),
                        static_cast<int16_t>(src_y[row + 1] - src_y[row])};
    const int32_t width = dst_x[col + 1] - dst_x[col];
    const int32_t height = dst_y[row + 1] - dst_y[row];
    if (cell_src.Empty() || width == 0 || height == 0) {
      continue;
    }
    const Matrix2D cell_local{.a = static_cast<float>(width) / cell_src.width,
                              .d = static_cast<float>(height) / cell_src.height,
                              .tx = static_cast<float>(dst_x[col]),
                              .ty = static_cast<float>(dst_y[row])};
    const Matrix2D combined = Matrix2D::Multiply(transform_, cell_local);
    Matrix2D inverse;
    if (!combined.Invert(inverse)) {
      return false;
    }
    if (opacity == 0) {
      continue;
    }
    DrawCmd cmd = MakeCommand(id_base + cell, CmdType::kBlitSurface, {}, Color::FromHex(0xffffff),
                              {});
    cmd.content_version = content_version;
    cmd.blend_mode = blend;
    cmd.dither = dither;
    SetSurfaceGeometry(cmd, SubSurfaceView(src, cell_src), combined, sample, opacity,
                       EdgeMode::kClamp);
    BindAlphaMask(cmd);
    if (!cmd.bounds.Intersect(cmd.clip).Empty()) {
      commands[visible_count++] = cmd;
    }
  }
  if (visible_count == 0) {
    return true;
  }
  if (list_.Data() == nullptr || visible_count > list_.Capacity() - list_.Count()) {
    return false;
  }
  for (std::size_t i = 0; i < visible_count; ++i) {
    if (list_.FindById(commands[i].id) != nullptr) {
      return false;
    }
  }
  list_.Append(commands.data(), visible_count);
  return true;
}

bool Canvas::BlitTransform(uint32_t id, const SurfaceView& src, const Matrix2D& local_transform,
                           SampleMode sample, uint32_t content_version, BlendMode blend,
                           uint8_t opacity, bool dither, const Rect& dirty_hint,
                           EdgeMode edge_mode) {
  DrawCmd cmd = MakeCommand(id, CmdType::kBlitSurface, {}, Color::FromHex(0xffffff), dirty_hint);
  cmd.content_version = content_version;
  cmd.blend_mode = blend;
  cmd.dither = dither;
  return PushSurfaceCommand(cmd, src, local_transform, sample, opacity, edge_mode);
}

bool Canvas::AlphaMaskTransform(uint32_t id, const SurfaceView& alpha8_src,
                                const Matrix2D& local_transform, Color color, SampleMode sample,
                                uint32_t content_version, BlendMode blend, bool dither,
                                const Rect& dirty_hint) {
  if (alpha8_src.format != PixelFormat::kAlpha8) {
    return false;
  }
  DrawCmd cmd = MakeCommand(id, CmdType::kBlitSurface, {}, color, dirty_hint);
  cmd.content_version = content_version;
  cmd.blend_mode = blend;
  cmd.dither = dither;
  return PushSurfaceCommand(cmd, alpha8_src, local_transform, sample, 255,
                            EdgeMode::kTransparent);
}

#if MCUI_RENDER_EFFECTS
bool Canvas::CustomPixelPass(uint32_t id, const Rect& rect, PixelPassFn fn, const void* user_data,
                            uint16_t read_radius, uint32_t content_version,
                            const Rect& dirty_hint) {
  if (fn == nullptr) {
    return false;
  }
  const Rect clip = ClipBounds().Intersect(clip_);
  if (rect.Empty() || clip.Empty()) {
    return true;
  }
  const Rect bounds = detail::AffineBounds(
      transform_, {static_cast<float>(rect.x), static_cast<float>(rect.y)},
      {static_cast<float>(rect.x + rect.width), static_cast<float>(rect.y + rect.height)},
      {static_cast<float>(clip.x), static_cast<float>(clip.y)},
      {static_cast<float>(clip.x + clip.width), static_cast<float>(clip.y + clip.height)});
  if (bounds.Empty()) {
    return true;
  }
  DrawCmd cmd = MakeCommand(id, CmdType::kCustomPass, bounds, {}, dirty_hint);
  cmd.content_version = content_version;
  cmd.payload.custom_pass = {fn, user_data, read_radius};
  return list_.Push(cmd);
}
#endif

#if MCUI_RENDER_VECTOR
namespace {

Rect VectorBounds(RectF bounds, const Matrix2D& matrix, float outset, Rect clip) {
  if (clip.Empty()) {
    return {};
  }
  const float x0 = bounds.left - outset;
  const float x1 = bounds.right + outset;
  const float y0 = bounds.top - outset;
  const float y1 = bounds.bottom + outset;
  const auto range = [](float factor, float min, float max) {
    return factor == 0 ? std::pair{0.0f, 0.0f} : std::minmax({factor * min, factor * max});
  };
  const auto axis = [&](float a, float b, float translation, int start, int end) {
    const auto [lo_x, hi_x] = range(a, x0, x1);
    const auto [lo_y, hi_y] = range(b, y0, y1);
    const float first = floorf(lo_x + lo_y + translation) - 1;
    const float last = ceilf(hi_x + hi_y + translation) + 1;
    if (std::isnan(first) || std::isnan(last)) {
      return std::pair{start, end};
    }
    const auto clamp = [&](float value) {
      return static_cast<int>(
          std::clamp(value, static_cast<float>(start), static_cast<float>(end)));
    };
    return std::pair{clamp(first), clamp(last)};
  };
  const auto [left, right] = axis(matrix.a, matrix.c, matrix.tx, clip.x, clip.x + clip.width);
  const auto [top, bottom] = axis(matrix.b, matrix.d, matrix.ty, clip.y, clip.y + clip.height);
  if (left >= right || top >= bottom || left > std::numeric_limits<int16_t>::max() ||
      top > std::numeric_limits<int16_t>::max()) {
    return {};
  }
  return {static_cast<int16_t>(left), static_cast<int16_t>(top), static_cast<int16_t>(right - left),
          static_cast<int16_t>(bottom - top)};
}

}

bool Canvas::FillPath(uint32_t id, const PathView& path, const Paint& paint, FillRule fill_rule,
                      const Matrix2D& local_transform, uint32_t content_version, BlendMode blend,
                      uint8_t opacity, bool dither, const Rect& dirty_hint) {
  if (fill_rule > FillRule::kEvenOdd) {
    return false;
  }
  DrawCmd cmd = MakeCommand(id, CmdType::kFillPath, {}, {}, dirty_hint);
  cmd.content_version = content_version;
  cmd.blend_mode = blend;
  cmd.dither = dither;
  return PushPathCommand(cmd, path, paint, {}, fill_rule, local_transform, opacity);
}

bool Canvas::StrokePath(uint32_t id, const PathView& path, const Paint& paint,
                        const StrokeStyle& stroke, const Matrix2D& local_transform,
                        uint32_t content_version, BlendMode blend, uint8_t opacity, bool dither,
                        const Rect& dirty_hint) {
  if (!std::isfinite(stroke.width) || stroke.width <= 0 || !std::isfinite(stroke.miter_limit) ||
      stroke.miter_limit < 1 || stroke.cap > LineCap::kSquare || stroke.join > LineJoin::kBevel) {
    return false;
  }
  DrawCmd cmd = MakeCommand(id, CmdType::kStrokePath, {}, {}, dirty_hint);
  cmd.content_version = content_version;
  cmd.blend_mode = blend;
  cmd.dither = dither;
  return PushPathCommand(cmd, path, paint, stroke, FillRule::kNonZero, local_transform, opacity);
}

bool Canvas::PushPathCommand(DrawCmd cmd, const PathView& path, const Paint& paint,
                             const StrokeStyle& stroke, FillRule fill_rule,
                             const Matrix2D& local_transform, uint8_t opacity) {
  const Matrix2D transform = Matrix2D::Multiply(transform_, local_transform);
  uint64_t paint_hash = 0;
  if (!transform.IsFinite() || !path.Valid() || !HashVectorPaint(paint, paint_hash) ||
      !ValidBlend(cmd.blend_mode)) {
    return false;
  }
  if (stroke.pattern != nullptr) {
    if (!detail::HashStrokePattern(*stroke.pattern, paint_hash)) {
      return false;
    }
    if (stroke.pattern->trim_start == stroke.pattern->trim_end) {
      return true;
    }
  }
  Matrix2D inverse;
  bool skip_transparent = true;
#if MCUI_RENDER_EFFECTS
  skip_transparent = cmd.blend_mode != BlendMode::kDstIn && cmd.blend_mode != BlendMode::kSrcIn;
#endif
  if ((opacity == 0 && skip_transparent &&
       (alpha_mask_ == nullptr || cmd.blend_mode != BlendMode::kSrc)) ||
      !transform.Invert(inverse)) {
    return true;
  }

  float outset = 0;
  if (cmd.type == CmdType::kStrokePath) {
    const float join_extent = stroke.join == LineJoin::kMiter ? stroke.miter_limit : 1.42f;
    const float cap_extent = stroke.cap == LineCap::kSquare ? 1.42f : 1.0f;
    outset = stroke.width * 0.5f * std::max(join_extent, cap_extent);
  }
  cmd.bounds =
      VectorBounds(path.ComputeBounds(), transform, outset, ClipBounds().Intersect(cmd.clip));
  BindAlphaMask(cmd);
  if (cmd.bounds.Intersect(cmd.clip).Empty()) {
    return true;
  }
  std::construct_at(&cmd.payload.vector_path,
                    decltype(cmd.payload.vector_path){path, paint, stroke, transform, paint_hash,
                                                      fill_rule, opacity});
  return list_.Push(cmd);
}
#endif

bool Canvas::PushSurfaceCommand(DrawCmd cmd, const SurfaceView& src,
                                const Matrix2D& local_transform, SampleMode sample,
                                uint8_t opacity, EdgeMode edge_mode) {
  if (!ValidBlend(cmd.blend_mode) || sample > SampleMode::kBilinear || !src.Valid()) {
    return false;
  }
  const Matrix2D combined =
      transform_.IsIdentity() ? local_transform : Matrix2D::Multiply(transform_, local_transform);
  Matrix2D inverse;
  if (!detail::IsIntegerTranslation(combined) && !combined.Invert(inverse)) {
    return false;
  }
  SetSurfaceGeometry(cmd, src, combined, sample, opacity, edge_mode);
  return PushCommand(cmd);
}

void Canvas::SetSurfaceGeometry(DrawCmd& cmd, const SurfaceView& src, const Matrix2D& combined,
                                SampleMode sample, uint8_t opacity, EdgeMode edge_mode) const {
  constexpr float kMin = std::numeric_limits<int16_t>::min();
  constexpr float kMax = std::numeric_limits<int16_t>::max();
  const bool translated = detail::IsIntegerTranslation(combined);
  if (translated && combined.tx >= kMin && combined.tx <= kMax && combined.ty >= kMin &&
      combined.ty <= kMax) {
    cmd.bounds = {static_cast<int16_t>(combined.tx), static_cast<int16_t>(combined.ty), src.width,
                  src.height};
  } else {
    const float padding =
        !translated && sample == SampleMode::kBilinear && edge_mode == EdgeMode::kTransparent
            ? 0.5f
            : 0.0f;
    cmd.bounds = detail::AffineBounds(
        combined, {-padding, -padding}, {src.width + padding, src.height + padding},
        {static_cast<float>(viewport_.x), static_cast<float>(viewport_.y)},
        {static_cast<float>(viewport_.x + viewport_.width),
         static_cast<float>(viewport_.y + viewport_.height)});
  }
  cmd.opaque = translated && opacity == 255 && BytesPerPixel(src.format) == 2;
  std::construct_at(&cmd.payload.blit_surface,
                    decltype(cmd.payload.blit_surface){src, combined, sample, opacity, edge_mode});
}
}
