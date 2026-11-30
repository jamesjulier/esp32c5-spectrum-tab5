#include "mooncake_ui/render/software_rasterizer.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <numbers>
#include <type_traits>

#include "mooncake_ui/render/font.h"

#if MCUI_RENDER_VECTOR || MCUI_RENDER_TTF
#include "mooncake_ui/render/display_list.h"
#endif

#include "effects_blend.h"
#include "pixel_encoding.h"
#include "ttf_internal.h"

namespace mcui::render {

namespace {

using detail::DecodeRgb565;
using detail::Div255Round;
using detail::Quantize;
using detail::ScaleChannel;

constexpr int kGlyphWidth = 5;
constexpr int kGlyphHeight = 7;
constexpr int kGlyphAdvance = 6;
constexpr uint8_t kGlyphs[95][kGlyphHeight] = {
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04},
    {0x0a, 0x0a, 0x0a, 0x00, 0x00, 0x00, 0x00}, {0x0a, 0x1f, 0x0a, 0x0a, 0x1f, 0x0a, 0x00},
    {0x04, 0x0f, 0x14, 0x0e, 0x05, 0x1e, 0x04}, {0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03},
    {0x0c, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0d}, {0x04, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00},
    {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02}, {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08},
    {0x00, 0x15, 0x0e, 0x1f, 0x0e, 0x15, 0x00}, {0x00, 0x04, 0x04, 0x1f, 0x04, 0x04, 0x00},
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x08}, {0x00, 0x00, 0x00, 0x1f, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04}, {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10},
    {0x0e, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0e}, {0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e},
    {0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f}, {0x1e, 0x01, 0x01, 0x0e, 0x01, 0x01, 0x1e},
    {0x02, 0x06, 0x0a, 0x12, 0x1f, 0x02, 0x02}, {0x1f, 0x10, 0x10, 0x1e, 0x01, 0x11, 0x0e},
    {0x06, 0x08, 0x10, 0x1e, 0x11, 0x11, 0x0e}, {0x1f, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    {0x0e, 0x11, 0x11, 0x0e, 0x11, 0x11, 0x0e}, {0x0e, 0x11, 0x11, 0x0f, 0x01, 0x02, 0x0c},
    {0x00, 0x00, 0x04, 0x00, 0x04, 0x00, 0x00}, {0x00, 0x00, 0x04, 0x00, 0x04, 0x04, 0x08},
    {0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02}, {0x00, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x00},
    {0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08}, {0x0e, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04},
    {0x0e, 0x11, 0x17, 0x15, 0x17, 0x10, 0x0e}, {0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11},
    {0x1e, 0x11, 0x11, 0x1e, 0x11, 0x11, 0x1e}, {0x0e, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0e},
    {0x1e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1e}, {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x1f},
    {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x10}, {0x0e, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0f},
    {0x11, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11}, {0x0e, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0e},
    {0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0c}, {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11},
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1f}, {0x11, 0x1b, 0x15, 0x15, 0x11, 0x11, 0x11},
    {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}, {0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e},
    {0x1e, 0x11, 0x11, 0x1e, 0x10, 0x10, 0x10}, {0x0e, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0d},
    {0x1e, 0x11, 0x11, 0x1e, 0x14, 0x12, 0x11}, {0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e},
    {0x1f, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e},
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0a, 0x04}, {0x11, 0x11, 0x11, 0x15, 0x15, 0x1b, 0x11},
    {0x11, 0x11, 0x0a, 0x04, 0x0a, 0x11, 0x11}, {0x11, 0x11, 0x0a, 0x04, 0x04, 0x04, 0x04},
    {0x1f, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1f}, {0x0e, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0e},
    {0x10, 0x08, 0x08, 0x04, 0x02, 0x02, 0x01}, {0x0e, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0e},
    {0x04, 0x0a, 0x11, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1f},
    {0x08, 0x04, 0x02, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x0e, 0x01, 0x0f, 0x11, 0x0f},
    {0x10, 0x10, 0x1e, 0x11, 0x11, 0x11, 0x1e}, {0x00, 0x00, 0x0e, 0x11, 0x10, 0x11, 0x0e},
    {0x01, 0x01, 0x0f, 0x11, 0x11, 0x11, 0x0f}, {0x00, 0x00, 0x0e, 0x11, 0x1f, 0x10, 0x0e},
    {0x06, 0x09, 0x08, 0x1c, 0x08, 0x08, 0x08}, {0x00, 0x0f, 0x11, 0x11, 0x0f, 0x01, 0x0e},
    {0x10, 0x10, 0x1e, 0x11, 0x11, 0x11, 0x11}, {0x04, 0x00, 0x0c, 0x04, 0x04, 0x04, 0x0e},
    {0x02, 0x00, 0x06, 0x02, 0x02, 0x12, 0x0c}, {0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12},
    {0x0c, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0e}, {0x00, 0x00, 0x1a, 0x15, 0x15, 0x15, 0x15},
    {0x00, 0x00, 0x1e, 0x11, 0x11, 0x11, 0x11}, {0x00, 0x00, 0x0e, 0x11, 0x11, 0x11, 0x0e},
    {0x00, 0x1e, 0x11, 0x11, 0x1e, 0x10, 0x10}, {0x00, 0x0f, 0x11, 0x11, 0x0f, 0x01, 0x01},
    {0x00, 0x00, 0x16, 0x19, 0x10, 0x10, 0x10}, {0x00, 0x00, 0x0f, 0x10, 0x0e, 0x01, 0x1e},
    {0x08, 0x08, 0x1e, 0x08, 0x08, 0x09, 0x06}, {0x00, 0x00, 0x11, 0x11, 0x11, 0x13, 0x0d},
    {0x00, 0x00, 0x11, 0x11, 0x11, 0x0a, 0x04}, {0x00, 0x00, 0x11, 0x11, 0x15, 0x15, 0x0a},
    {0x00, 0x00, 0x11, 0x0a, 0x04, 0x0a, 0x11}, {0x00, 0x11, 0x11, 0x11, 0x0f, 0x01, 0x0e},
    {0x00, 0x00, 0x1f, 0x02, 0x04, 0x08, 0x1f}, {0x03, 0x04, 0x04, 0x08, 0x04, 0x04, 0x03},
    {0x04, 0x04, 0x04, 0x00, 0x04, 0x04, 0x04}, {0x18, 0x04, 0x04, 0x02, 0x04, 0x04, 0x18},
    {0x00, 0x00, 0x09, 0x16, 0x00, 0x00, 0x00},
};

constexpr uint16_t SwapBytes(uint16_t value) {
  return static_cast<uint16_t>((value << 8) | (value >> 8));
}

constexpr uint8_t BlendChannel(int src, int dst, int alpha) {
  return Div255Round(src * alpha + dst * (255 - alpha));
}

void PutLegacyPixel(uint16_t& pixel, Color color, bool swapped) {
  if (color.a == 0) {
    return;
  }
  if (color.a != 255) {
    const Color dst = DecodeRgb565(swapped ? SwapBytes(pixel) : pixel);
    color =
        Color::FromRgb(BlendChannel(color.r, dst.r, color.a), BlendChannel(color.g, dst.g, color.a),
                       BlendChannel(color.b, dst.b, color.a));
  }
  pixel = swapped ? color.ToRgb565Swapped() : color.ToRgb565();
}

template <bool Swapped>
void PaintAlphaRowRgb565(uint16_t* row, int count, Color color) {
  const int alpha = color.a;
  const int inv_alpha = 255 - alpha;
  const int src_r = color.r * alpha;
  const int src_g = color.g * alpha;
  const int src_b = color.b * alpha;
  const auto blend_one = [&](uint16_t raw) {
    const Color dst = DecodeRgb565(Swapped ? SwapBytes(raw) : raw);
    const uint8_t r = Div255Round(src_r + dst.r * inv_alpha);
    const uint8_t g = Div255Round(src_g + dst.g * inv_alpha);
    const uint8_t b = Div255Round(src_b + dst.b * inv_alpha);
    const uint16_t out = Color::FromRgb(r, g, b).ToRgb565();
    return Swapped ? SwapBytes(out) : out;
  };

  uint16_t last_in = row[0];
  uint16_t last_out = blend_one(last_in);
  row[0] = last_out;
  for (int i = 1; i < count; ++i) {
    const uint16_t raw = row[i];
    if (raw != last_in) {
      last_in = raw;
      last_out = blend_one(raw);
    }
    row[i] = last_out;
  }
}

struct PremulPixel {
  uint8_t r;
  uint8_t g;
  uint8_t b;
  uint8_t a;

  static constexpr PremulPixel FromPacked(uint32_t value) {
    return {static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 8),
            static_cast<uint8_t>(value), static_cast<uint8_t>(value >> 24)};
  }

  static constexpr PremulPixel FromColor(Color color) {
    return PremulPixel{color.r, color.g, color.b, 255}.Scale(color.a);
  }

  constexpr uint32_t Pack() const {
    return (uint32_t{a} << 24) | (uint32_t{r} << 16) | (uint32_t{g} << 8) | b;
  }

  constexpr PremulPixel Scale(uint8_t opacity) const {
    return {ScaleChannel(r, opacity), ScaleChannel(g, opacity), ScaleChannel(b, opacity),
            ScaleChannel(a, opacity)};
  }

  constexpr PremulPixel Over(PremulPixel dst) const {
    const auto mix = [inverse = 255 - a](int src, int dest) {
      return static_cast<uint8_t>(src + ScaleChannel(dest, inverse));
    };
    return {mix(r, dst.r), mix(g, dst.g), mix(b, dst.b), mix(a, dst.a)};
  }
};

template <typename Pixel>
Pixel ReadPixel(const uint8_t* address) {
  Pixel value;
  std::memcpy(&value, address, sizeof(value));
  return value;
}

template <typename Pixel>
void StorePixel(uint8_t* address, Pixel value) {
  std::memcpy(address, &value, sizeof(value));
}

Color ReadRgb565(const uint8_t* address, bool swapped) {
  const uint16_t value = ReadPixel<uint16_t>(address);
  return DecodeRgb565(swapped ? SwapBytes(value) : value);
}

void StoreRgb565(uint8_t* address, Color color, bool swapped, int x, int y, bool dither) {
  const uint16_t value = Quantize(color, PixelFormat::kRgb565, x, y, dither);
  StorePixel(address, swapped ? SwapBytes(value) : value);
}

#if MCUI_RENDER_EFFECTS
constexpr bool BlendsZeroCoverage(BlendMode blend) {
  return blend == BlendMode::kDstIn || blend == BlendMode::kSrcIn;
}

void PutEffectsPixel(uint8_t* address, PixelFormat format, BlendMode blend, bool dither,
                     int x, int y, PremulPixel src) {
  const Color color{src.r, src.g, src.b, src.a};
  switch (format) {
    case PixelFormat::kArgb8888: {
      const auto pixel = PremulPixel::FromPacked(ReadPixel<uint32_t>(address));
      const Color out = detail::BlendEffects(color, {pixel.r, pixel.g, pixel.b, pixel.a}, blend);
      StorePixel(address, PremulPixel{out.r, out.g, out.b, out.a}.Pack());
      break;
    }
    case PixelFormat::kAlpha8:
      *address = detail::BlendEffects({0, 0, 0, src.a}, {0, 0, 0, *address}, blend).a;
      break;
    case PixelFormat::kRgb565:
    case PixelFormat::kRgb565Swapped: {
      const bool swapped = format == PixelFormat::kRgb565Swapped;
      const Color out = detail::BlendEffects<true>(color, ReadRgb565(address, swapped), blend);
      StoreRgb565(address, out, swapped, x, y, dither);
      break;
    }
  }
}
#endif

void PutPremulPixel(uint8_t* address, PixelFormat format, BlendMode blend, bool dither, int x,
                    int y, PremulPixel src) {
#if MCUI_RENDER_EFFECTS
  if (blend > BlendMode::kSrc) {
    PutEffectsPixel(address, format, blend, dither, x, y, src);
    return;
  }
#endif
  const bool over = blend == BlendMode::kSrcOver;
  if (over && src.a == 0) {
    return;
  }
  switch (format) {
    case PixelFormat::kArgb8888:
      if (over && src.a != 255) {
        src = src.Over(PremulPixel::FromPacked(ReadPixel<uint32_t>(address)));
      }
      StorePixel(address, src.Pack());
      break;
    case PixelFormat::kAlpha8:
      *address = over && src.a != 255
                     ? static_cast<uint8_t>(src.a + ScaleChannel(*address, 255 - src.a))
                     : src.a;
      break;
    case PixelFormat::kRgb565:
    case PixelFormat::kRgb565Swapped: {
      const bool swapped = format == PixelFormat::kRgb565Swapped;
      if (!over) {
        const Color straight = Color::FromPremulArgb8888(src.Pack());
        StoreRgb565(address, straight, swapped, x, y, dither);
        break;
      }
      if (src.a != 255) {
        const Color dst = ReadRgb565(address, swapped);
        src = src.Over({dst.r, dst.g, dst.b, 255});
      }
      StoreRgb565(address, {src.r, src.g, src.b, src.a}, swapped, x, y, dither);
      break;
    }
  }
}

bool ClearsZeroMask(BlendMode blend) {
#if MCUI_RENDER_EFFECTS
  if (BlendsZeroCoverage(blend)) {
    return true;
  }
#endif
  return blend == BlendMode::kSrc;
}

struct ClipEdges {
  int left;
  int top;
  int right;
  int bottom;

  ClipEdges Intersect(int x0, int y0, int x1, int y1) const {
    return {std::max(left, x0), std::max(top, y0), std::min(right, x1), std::min(bottom, y1)};
  }

  bool Empty() const { return left >= right || top >= bottom; }

  bool FitsRect() const {
    constexpr int kMin = std::numeric_limits<int16_t>::min();
    constexpr int kMax = std::numeric_limits<int16_t>::max();
    return left >= kMin && top >= kMin && right <= kMax && bottom <= kMax;
  }

  Rect ToRect() const {
    return {static_cast<int16_t>(left), static_cast<int16_t>(top),
            static_cast<int16_t>(right - left), static_cast<int16_t>(bottom - top)};
  }
};

ClipEdges ClipToTarget(const Rect& clip, const Surface& target, Point origin) {
  return ClipEdges{clip.x, clip.y, clip.x + clip.width, clip.y + clip.height}.Intersect(
      origin.x, origin.y, origin.x + target.width, origin.y + target.height);
}

template <bool Legacy>
struct RasterArea {
  const Surface& target;
  Point origin;
  Rect clip;
  const IMaskSpanProvider* mask;
  BlendMode blend = BlendMode::kSrcOver;
  bool dither = false;
  const AlphaMaskDesc* alpha_mask = nullptr;

  using Pixel = std::conditional_t<Legacy, uint16_t, uint8_t>;

  template <typename DrawRow>
  void VisitRows(const DrawRow& draw_row) const {
    VisitRows(clip.x, clip.y, static_cast<int>(clip.x) + clip.width,
              static_cast<int>(clip.y) + clip.height, draw_row);
  }

  template <typename DrawRow>
  void VisitRows(int left, int top, int right, int bottom, const DrawRow& draw_row) const {
    if (!target.Valid() || clip.Empty()) {
      return;
    }
    left = std::max({left, static_cast<int>(clip.x), static_cast<int>(origin.x)});
    top = std::max({top, static_cast<int>(clip.y), static_cast<int>(origin.y)});
    right = std::min(
        {right, static_cast<int>(clip.x) + clip.width, static_cast<int>(origin.x) + target.width});
    bottom = std::min({bottom, static_cast<int>(clip.y) + clip.height,
                       static_cast<int>(origin.y) + target.height});

    const std::size_t stride = target.EffectiveStrideBytes();
    const int bpp = Legacy ? 2 : BytesPerPixel(target.format);
    uint8_t* base = target.BytesData();
    for (int y = top; y < bottom && left < right; ++y) {
      int first = left;
      int last = right;
      if (mask != nullptr) {
        if (y > std::numeric_limits<int16_t>::max()) {
          break;
        }
        const Span span = mask->RowSpan(static_cast<int16_t>(y));
        first = std::max<int>(first, span.x_min);
        last = std::min<int>(last, span.x_max);
      }
      if (first < last) {
        uint8_t* pixels =
            base + static_cast<std::size_t>(y - origin.y) * stride + (first - origin.x) * bpp;
        draw_row(reinterpret_cast<Pixel*>(pixels), first, last, y);
      }
    }
  }

  bool Swapped() const { return target.format == PixelFormat::kRgb565Swapped; }

  bool SkipsColor(Color color) const { return blend == BlendMode::kSrcOver && color.a == 0; }

  uint8_t AlphaCoverage(int x, int y) const {
    const SurfaceView& surface = alpha_mask->mask;
    const Point offset = alpha_mask->origin;
    const int sx = x - offset.x;
    const int sy = y - offset.y;
    if (sx < 0 || sy < 0 || sx >= surface.width || sy >= surface.height) {
      return 0;
    }
    return static_cast<const uint8_t*>(surface.data)[
        static_cast<std::size_t>(sy) * surface.stride_bytes + sx];
  }

  void PutPremul(uint8_t* address, int x, int y, PremulPixel src) const {
    if (alpha_mask != nullptr) {
      const uint8_t coverage = AlphaCoverage(x, y);
      if (coverage == 0) {
        return;
      }
      src = src.Scale(coverage);
    }
    PutPremulPixel(address, target.format, blend, dither, x, y, src);
  }

  void ClearZeroMask() const {
    if (alpha_mask == nullptr || !ClearsZeroMask(blend)) {
      return;
    }
    VisitRows([&](uint8_t* row, int first, int last, int y) {
      for (int x = first; x < last; ++x) {
        if (AlphaCoverage(x, y) == 0) {
          PutPremulPixel(Advance(row, x - first), target.format, blend, dither, x, y, {});
        }
      }
    });
  }

  void PutColor(Pixel* row, int offset, int x, int y, Color color) const {
    if constexpr (Legacy) {
      PutLegacyPixel(row[offset], color, Swapped());
    } else {
      uint8_t* address = Advance(row, offset);
      if (alpha_mask != nullptr) {
        PutPremul(address, x, y, PremulPixel::FromColor(color));
        return;
      }
#if MCUI_RENDER_EFFECTS
      if (blend > BlendMode::kSrc) {
        PutEffectsPixel(address, target.format, blend, dither, x, y, PremulPixel::FromColor(color));
        return;
      }
#endif
      if (BytesPerPixel(target.format) == 2) {
        if (SkipsColor(color)) {
          return;
        }
        const bool swapped = Swapped();
        if (blend == BlendMode::kSrcOver && color.a != 255) {
          const Color dst = ReadRgb565(address, swapped);
          color.r = BlendChannel(color.r, dst.r, color.a);
          color.g = BlendChannel(color.g, dst.g, color.a);
          color.b = BlendChannel(color.b, dst.b, color.a);
        }
        StoreRgb565(address, color, swapped, x, y, dither);
      } else {
        PutPremulPixel(address, target.format, blend, dither, x, y, PremulPixel::FromColor(color));
      }
    }
  }

  void PaintRow(Pixel* row, int first, int last, int y, Color color) const {
    if constexpr (Legacy) {
      const int count = last - first;
      if (count <= 0 || color.a == 0) {
        return;
      }
      if (color.a == 255) {
        std::fill_n(row, count, Swapped() ? color.ToRgb565Swapped() : color.ToRgb565());
      } else if (Swapped()) {
        PaintAlphaRowRgb565<true>(row, count, color);
      } else {
        PaintAlphaRowRgb565<false>(row, count, color);
      }
    } else {
      for (int x = first; x < last; ++x) {
        PutColor(row, x - first, x, y, color);
      }
    }
  }

  Pixel* Advance(Pixel* row, int count) const {
    return row + count * (Legacy ? 1 : BytesPerPixel(target.format));
  }
};

template <bool Legacy, typename CoversPixel>
void DrawShape(const RasterArea<Legacy>& area, Color color, const CoversPixel& covers) {
  if (area.SkipsColor(color)) {
    return;
  }
  area.VisitRows([&](auto* pixels, int first, int last, int y) {
    for (int x = first; x < last; ++x) {
      if (covers(x, y)) {
        area.PutColor(pixels, x - first, x, y, color);
      }
    }
  });
}

template <bool Legacy>
void Fill(const RasterArea<Legacy>& area, Color color) {
  area.VisitRows([&](auto* pixels, int first, int last, int y) {
    area.PaintRow(pixels, first, last, y, color);
  });
}

uint8_t Coverage(float distance) {
  return static_cast<uint8_t>(std::clamp(0.5f - distance, 0.0f, 1.0f) * 255.0f + 0.5f);
}

Color WithCoverage(Color color, int coverage) {
  color.a = ScaleChannel(coverage, color.a);
  return color;
}

template <bool Legacy, typename SignedDistance>
void DrawAntialiasedShape(const RasterArea<Legacy>& area, Color color,
                          const SignedDistance& distance) {
  if (area.SkipsColor(color)) {
    return;
  }
  area.VisitRows([&](auto* pixels, int first, int last, int y) {
    const float py = y + 0.5f;
    for (int x = first; x < last; ++x) {
      const uint8_t coverage = Coverage(distance(x + 0.5f, py));
      if (Legacy || coverage != 0) {
        area.PutColor(pixels, x - first, x, y, WithCoverage(color, coverage));
      }
    }
  });
}

struct RoundedRect {
  float half_width;
  float half_height;
  float radius;

  float Distance(float x, float y) const {
    const float dx = x - (half_width - radius);
    const float dy = y - (half_height - radius);
    if (dx > 0.0f && dy > 0.0f) {
      return std::sqrt(dx * dx + dy * dy) - radius;
    }
    return std::max(dx, dy) - radius;
  }
};

Color RoundRectColor(Color fill, Color border, int outer_coverage, int inner_coverage) {
  fill = WithCoverage(fill, inner_coverage);
  border = WithCoverage(border, outer_coverage - inner_coverage);
  if (fill.a == 0) {
    return border;
  }
  if (border.a == 0) {
    return fill;
  }
  const int alpha = fill.a + border.a;
  const auto mix = [&](int fill_channel, int border_channel) {
    return static_cast<uint8_t>(
        (fill_channel * fill.a + border_channel * border.a + alpha / 2) / alpha);
  };
  return Color::FromRgb(mix(fill.r, border.r), mix(fill.g, border.g), mix(fill.b, border.b),
                        static_cast<uint8_t>(alpha));
}

struct RoundRectGeometry {
  explicit RoundRectGeometry(const DrawCmd& cmd)
      : width(cmd.bounds.width),
        height(cmd.bounds.height),
        radius(std::clamp<int>(cmd.payload.round_rect.radius, 0, std::min(width, height) / 2)),
        border(std::max<int>(cmd.payload.round_rect.border_width, 0)) {}

  bool HasInterior() const { return width > 2 * border && height > 2 * border; }
  int MiddleInset() const { return std::max(radius, border); }

  int width;
  int height;
  int radius;
  int border;
};

template <bool SkipMiddleFill = false, bool Legacy>
void DrawRoundRect(const RasterArea<Legacy>& area, const DrawCmd& cmd) {
  const RoundRectGeometry geometry(cmd);
  const auto& [width, height, radius, border] = geometry;
  const auto& shape = cmd.payload.round_rect;
  if (Legacy && border == 0 && cmd.color.a == 0) {
    return;
  }
  if (radius == 0 && border == 0 && cmd.color.a == 255) {
    Fill(area, cmd.color);
    return;
  }

  const RoundedRect outer{width * 0.5f, height * 0.5f, static_cast<float>(radius)};
  const RoundedRect inner{outer.half_width - border, outer.half_height - border,
                          static_cast<float>(std::max(0, radius - border))};
  const bool has_interior = geometry.HasInterior();
  const float center_x = cmd.bounds.x + outer.half_width;
  const float center_y = cmd.bounds.y + outer.half_height;
  const int middle_inset = geometry.MiddleInset();

  area.VisitRows([&](auto* pixels, int first, int last, int y) {
    const int row = y - cmd.bounds.y;
    if ((Legacy || cmd.color.a == 255) && has_interior && row >= middle_inset &&
        row < height - middle_inset) {
      const int fill_first = std::clamp(cmd.bounds.x + border, first, last);
      const int fill_last = std::clamp(cmd.bounds.x + width - border, first, last);
      if (first < fill_first) {
        area.PaintRow(pixels, first, fill_first, y, shape.border_color);
      }
      if constexpr (!SkipMiddleFill) {
        if (fill_first < fill_last) {
          area.PaintRow(area.Advance(pixels, fill_first - first), fill_first, fill_last, y,
                        cmd.color);
        }
      }
      if (fill_last < last) {
        area.PaintRow(area.Advance(pixels, fill_last - first), fill_last, last, y,
                      shape.border_color);
      }
      return;
    }

    const float dy = std::abs(y + 0.5f - center_y);
    if constexpr (Legacy) {
      if (border == 0 && cmd.color.a > 0) {
        constexpr float kCoverageMargin = 0.55f;
        const float inner_x = outer.half_width - outer.radius;
        const float qy = dy - (outer.half_height - outer.radius);
        const float r_outer = outer.radius + kCoverageMargin;
        if (qy >= r_outer) {
          return;
        }
        const float outer_half_x = inner_x + std::sqrt(r_outer * r_outer - qy * qy);
        const int span_first = std::clamp(
            static_cast<int>(std::floor(center_x - outer_half_x - 0.5f)), first, last);
        const int span_last = std::clamp(
            static_cast<int>(std::ceil(center_x + outer_half_x - 0.5f)) + 1, span_first, last);
        if (span_first == span_last) {
          return;
        }

        int solid_first = span_last;
        int solid_last = span_last;
        const float r_solid = outer.radius - kCoverageMargin;
        if (r_solid > 0.0f && qy < r_solid) {
          const float solid_half_x = inner_x + std::sqrt(r_solid * r_solid - qy * qy);
          solid_first = std::clamp(static_cast<int>(std::ceil(center_x - solid_half_x - 0.5f)),
                                   span_first, span_last);
          solid_last = std::clamp(static_cast<int>(std::floor(center_x + solid_half_x - 0.5f)) + 1,
                                  solid_first, span_last);
        }

        const auto paint_edge = [&](int start, int end) {
          for (int x = start; x < end; ++x) {
            const float dx = std::abs(x + 0.5f - center_x);
            const int coverage = Coverage(outer.Distance(dx, dy));
            if (coverage != 0) {
              area.PutColor(pixels, x - first, x, y, WithCoverage(cmd.color, coverage));
            }
          }
        };
        paint_edge(span_first, solid_first);
        if (solid_first < solid_last) {
          area.PaintRow(area.Advance(pixels, solid_first - first), solid_first, solid_last, y,
                        cmd.color);
        }
        paint_edge(solid_last, span_last);
        return;
      }
    }

    const auto paint = [&](int begin, int end) {
      for (int x = begin; x < end; ++x) {
        const float dx = std::abs(x + 0.5f - center_x);
        const int coverage = Coverage(outer.Distance(dx, dy));
        if (coverage == 0) {
          continue;
        }
        if (border == 0) {
          area.PutColor(pixels, x - first, x, y, WithCoverage(cmd.color, coverage));
          continue;
        }
        const int inner_coverage = has_interior ? Coverage(inner.Distance(dx, dy)) : 0;
        area.PutColor(pixels, x - first, x, y,
                      RoundRectColor(cmd.color, shape.border_color, coverage,
                                     std::min(coverage, inner_coverage)));
      }
    };
    if constexpr (Legacy) {
      if (border > 0 && border <= radius && has_interior) {
        const int straight_first = std::clamp(cmd.bounds.x + radius, first, last);
        const int straight_last = std::clamp(cmd.bounds.x + width - radius, first, last);
        paint(first, straight_first);
        if (straight_first < straight_last) {
          const Color color = row < border || row >= height - border ? shape.border_color
                                                                    : cmd.color;
          area.PaintRow(area.Advance(pixels, straight_first - first), straight_first,
                        straight_last, y, color);
        }
        paint(straight_last, last);
        return;
      }
    }
    paint(first, last);
  });
}

template <bool Legacy>
void DrawRoundRectWithAccelerator(const RasterArea<Legacy>& area, const DrawCmd& cmd,
                                  const Rect& middle, IBlitFillAccelerator& accelerator) {
  DrawRoundRect<true>(area, cmd);
  if (!accelerator.TryFillRect(area.target, area.origin, middle, cmd.color, cmd.blend_mode)) {
    auto middle_area = area;
    middle_area.clip = middle;
    Fill(middle_area, cmd.color);
  }
}

bool TryDrawRoundRect(IBlitFillAccelerator& accelerator, const Surface& target,
                      const Point& origin, const ClipEdges& clip, const DrawCmd& cmd) {
  if (cmd.color.a != 255) {
    return false;
  }
  const Rect effective_clip = clip.ToRect();
  const RoundRectGeometry geometry(cmd);
  if (geometry.radius == 0 && geometry.border == 0) {
    return accelerator.TryFillRect(target, origin, effective_clip, cmd.color, cmd.blend_mode);
  }
  if (!geometry.HasInterior()) {
    return false;
  }

  const int x = cmd.bounds.x;
  const int y = cmd.bounds.y;
  const int inset = geometry.MiddleInset();
  const int border = geometry.border;
  const ClipEdges middle = clip.Intersect(x + border, y + inset, x + geometry.width - border,
                                           y + geometry.height - inset);
  if (middle.Empty() || !middle.FitsRect()) {
    return false;
  }

  const Rect mid_rect = middle.ToRect();
  accelerator.FinishSurface(target);
  if (BytesPerPixel(target.format) == 2 && cmd.blend_mode == BlendMode::kSrcOver) {
    DrawRoundRectWithAccelerator(RasterArea<true>{target, origin, effective_clip, nullptr}, cmd,
                                 mid_rect, accelerator);
  } else {
    DrawRoundRectWithAccelerator(
        RasterArea<false>{target, origin, effective_clip, nullptr, cmd.blend_mode}, cmd,
        mid_rect, accelerator);
  }
  return true;
}

template <bool Legacy>
void DrawLine(const RasterArea<Legacy>& area, const DrawCmd& cmd) {
  const auto& line = cmd.payload.line;
  if (line.thickness <= 0) {
    return;
  }
  const float dx = line.p1.x - line.p0.x;
  const float dy = line.p1.y - line.p0.y;
  const float length_squared = dx * dx + dy * dy;
  const float inverse_length_squared = length_squared == 0.0f ? 0.0f : 1.0f / length_squared;
  const float radius = line.thickness * 0.5f;
  const float outer = radius + 0.5f;
  DrawAntialiasedShape(area, cmd.color, [&](float x, float y) {
    const float px = x - line.p0.x;
    const float py = y - line.p0.y;
    const float t = std::clamp((px * dx + py * dy) * inverse_length_squared, 0.0f, 1.0f);
    const float ex = px - t * dx;
    const float ey = py - t * dy;
    const float distance_squared = ex * ex + ey * ey;
    return distance_squared < outer * outer ? std::sqrt(distance_squared) - radius : 0.5f;
  });
}

constexpr float kArcMargin = 0.65f;

int ClampArcCoordinate(float value, int first, int last) {
  return static_cast<int>(std::clamp<float>(value, first, last));
}

struct ArcSpan {
  int first = 0;
  int last = 0;

  bool Empty() const { return first >= last; }

  ArcSpan Intersect(ArcSpan other) const {
    return {std::max(first, other.first), std::min(last, other.last)};
  }
};

using ArcSpans = std::array<ArcSpan, 2>;

ArcSpans UnionArcSpans(ArcSpan left, ArcSpan right) {
  if (right.first < left.first) {
    std::swap(left, right);
  }
  if (right.first <= left.last) {
    return {ArcSpan{left.first, std::max(left.last, right.last)}, {}};
  }
  return {left, right};
}

struct ArcRaySpans {
  ArcSpan inside;
  ArcSpan visible;
};

struct ArcRay {
  float nx = 0.0f;
  float ny = 0.0f;
  float inverse_x = 0.0f;

  void SetNormal(float x, float y) {
    nx = x;
    ny = y;
    inverse_x = std::abs(x) < 1e-6f ? 0.0f : 1.0f / x;
  }

  ArcRaySpans Classify(ArcSpan span, float cx, float dy) const {
    const float offset = dy * ny;
    if (inverse_x == 0.0f) {
      const float left = (span.first + 0.5f - cx) * nx + offset;
      const float right = (span.last - 0.5f - cx) * nx + offset;
      return {std::min(left, right) >= kArcMargin ? span : ArcSpan{},
              std::max(left, right) > -kArcMargin ? span : ArcSpan{}};
    }
    const float origin = cx - 0.5f;
    const float inside = origin + (kArcMargin - offset) * inverse_x;
    const float outside = origin + (-kArcMargin - offset) * inverse_x;
    if (nx > 0.0f) {
      return {{ClampArcCoordinate(std::ceil(inside), span.first, span.last), span.last},
              {ClampArcCoordinate(std::floor(outside) + 1.0f, span.first, span.last), span.last}};
    }
    return {{span.first, ClampArcCoordinate(std::floor(inside) + 1.0f, span.first, span.last)},
            {span.first, ClampArcCoordinate(std::ceil(outside), span.first, span.last)}};
  }
};

template <typename PaintGap, typename PaintSpan>
void PaintArcSpans(ArcSpan span, const ArcSpans& inner, const PaintGap& paint_gap,
                   const PaintSpan& paint_span) {
  if (span.Empty()) {
    return;
  }
  int cursor = span.first;
  for (ArcSpan part : inner) {
    part = span.Intersect(part);
    if (!part.Empty()) {
      paint_gap({cursor, part.first});
      paint_span(part);
      cursor = part.last;
    }
  }
  paint_gap({cursor, span.last});
}

ArcSpans ArcSolidSpans(ArcSpan span, float cx, float dy2, float outer2, float inner2) {
  if (dy2 >= outer2) {
    return {};
  }
  const float outer_dx = std::sqrt(outer2 - dy2);
  const int first = ClampArcCoordinate(std::ceil(cx - outer_dx - 0.5f), span.first, span.last);
  const int last = ClampArcCoordinate(std::floor(cx + outer_dx - 0.5f) + 1.0f, first, span.last);
  if (dy2 >= inner2) {
    return {ArcSpan{first, last}, {}};
  }
  const float inner_dx = std::sqrt(inner2 - dy2);
  const int hole_first = ClampArcCoordinate(std::floor(cx - inner_dx - 0.5f) + 1.0f, first, last);
  const int hole_last = ClampArcCoordinate(std::ceil(cx + inner_dx - 0.5f), first, last);
  return {ArcSpan{first, hole_first}, ArcSpan{hole_last, last}};
}

template <bool Legacy>
void DrawArc(const RasterArea<Legacy>& area, const DrawCmd& cmd) {
  const auto& arc = cmd.payload.arc;
  if (arc.radius < 0 || arc.thickness <= 0 || area.SkipsColor(cmd.color)) {
    return;
  }
  constexpr int kFullTurn = 3600;
  const int delta = arc.end_deg_10 - arc.start_deg_10;
  const bool full = std::abs(delta) >= kFullTurn;
  const int sweep = (delta % kFullTurn + kFullTurn) % kFullTurn;
  const int start = (arc.start_deg_10 % kFullTurn + kFullTurn) % kFullTurn;
  constexpr float kPi = std::numbers::pi_v<float>;
  constexpr float kRadiansPerTenthDegree = kPi / 1800.0f;
  const float half_sweep = sweep * (0.5f * kRadiansPerTenthDegree);
  float middle_angle = start * kRadiansPerTenthDegree + half_sweep;
  if (middle_angle > kPi) {
    middle_angle -= 2.0f * kPi;
  }
  ArcRay start_ray;
  ArcRay end_ray;
  if (!full) {
    const float start_angle = middle_angle - half_sweep;
    const float end_angle = middle_angle + half_sweep;
    start_ray.SetNormal(-std::sin(start_angle), std::cos(start_angle));
    end_ray.SetNormal(std::sin(end_angle), -std::cos(end_angle));
  }
  const float radius = arc.radius;
  const float half_thickness = arc.thickness * 0.5f;
  const float outer = radius + half_thickness + 0.5f;
  const float inner = std::max(0.0f, radius - half_thickness - 0.5f);
  const float outer_solid = radius + half_thickness - kArcMargin;
  const float inner_solid = std::max(0.0f, radius - half_thickness + kArcMargin);
  const float outer_solid2 = outer_solid > inner_solid ? outer_solid * outer_solid : 0.0f;
  const float inner_solid2 = inner_solid * inner_solid;
  const float cx = static_cast<float>(arc.center.x);
  const float cy = static_cast<float>(arc.center.y);
  const Rect& clip = area.clip;
  const int clip_bottom = clip.y + clip.height;
  const int top = ClampArcCoordinate(std::floor(cy - outer - 0.5f), clip.y, clip_bottom);
  const int bottom = ClampArcCoordinate(std::ceil(cy + outer + 0.5f) + 1.0f, clip.y, clip_bottom);
  if (top >= bottom) {
    return;
  }

  const float outer2 = outer * outer;
  const float inner2 = inner * inner;
  const auto distance = [&](float dx, float dy, bool angular) {
    const float distance_squared = dx * dx + dy * dy;
    if (distance_squared < inner2 || distance_squared > outer2) {
      return 0.5f;
    }
    const float r = std::sqrt(distance_squared);
    const float radial_distance = std::abs(r - radius) - half_thickness;
    if (!angular || radial_distance >= 0.5f) {
      return radial_distance;
    }
    const float angle = std::abs(std::atan2(dy, dx) - middle_angle);
    const float offset = std::min(angle, 2.0f * kPi - angle);
    return std::max(radial_distance, (offset - half_sweep) * r);
  };
  const auto draw_row = [&](auto* pixels, int first, int last, int y) {
    const float dy = y + 0.5f - cy;
    const float dy2 = dy * dy;
    if (dy2 > outer2) {
      return;
    }
    const float outer_dx = std::sqrt(outer2 - dy2);
    const ArcSpan span{ClampArcCoordinate(std::floor(cx - outer_dx - 0.5f) - 1.0f, first, last),
                       ClampArcCoordinate(std::ceil(cx + outer_dx - 0.5f) + 1.0f, first, last)};
    if (span.Empty()) {
      return;
    }

    ArcSpans visible{span, {}};
    ArcSpans inside{span, {}};
    if (!full) {
      const ArcRaySpans start_spans = start_ray.Classify(span, cx, dy);
      const ArcRaySpans end_spans = end_ray.Classify(span, cx, dy);
      if (sweep <= kFullTurn / 2) {
        visible = {start_spans.visible.Intersect(end_spans.visible), {}};
        inside = {start_spans.inside.Intersect(end_spans.inside), {}};
      } else {
        visible = UnionArcSpans(start_spans.visible, end_spans.visible);
        inside = UnionArcSpans(start_spans.inside, end_spans.inside);
      }
    }
    if (visible[0].Empty() && visible[1].Empty()) {
      return;
    }

    ArcSpans ring{span, {}};
    if (dy2 < inner2) {
      const float inner_dx = std::sqrt(inner2 - dy2);
      const int hole_first = ClampArcCoordinate(std::ceil(cx - inner_dx + 0.5f), span.first,
                                                span.last);
      const int hole_last = ClampArcCoordinate(std::floor(cx + inner_dx - 0.5f), span.first,
                                               span.last);
      if (hole_first < hole_last) {
        ring = {ArcSpan{span.first, hole_first}, ArcSpan{hole_last, span.last}};
      }
    }

    const ArcSpans solid = ArcSolidSpans(span, cx, dy2, outer_solid2, inner_solid2);
    const auto paint_pixels = [&](ArcSpan section, bool angular) {
      for (int x = section.first; x < section.last; ++x) {
        const uint8_t coverage = Coverage(distance(x + 0.5f - cx, dy, angular));
        if (coverage != 0) {
          area.PutColor(pixels, x - first, x, y, WithCoverage(cmd.color, coverage));
        }
      }
    };
    const auto paint_radial = [&](ArcSpan section) {
      PaintArcSpans(section, solid, [&](ArcSpan edge) { paint_pixels(edge, false); },
                    [&](ArcSpan fill) {
                      area.PaintRow(area.Advance(pixels, fill.first - first), fill.first,
                                    fill.last, y, cmd.color);
                    });
    };
    for (ArcSpan band : ring) {
      if (full) {
        paint_radial(band);
        continue;
      }
      for (ArcSpan section : visible) {
        PaintArcSpans(band.Intersect(section), inside,
                      [&](ArcSpan edge) { paint_pixels(edge, true); }, paint_radial);
      }
    }
  };
  area.VisitRows(clip.x, top, clip.x + clip.width, bottom, draw_row);
}

template <bool Legacy>
void DrawText(const RasterArea<Legacy>& area, const DrawCmd& cmd) {
  const auto& text = cmd.payload.text;
  if (text.scale == 0) {
    return;
  }
  const char* bytes = text.is_external ? text.external.ptr : text.text;
  const std::size_t length = text.is_external
                                 ? text.external.len
                                 : std::min<std::size_t>(text.text_len, sizeof(text.text));
  DrawShape(area, cmd.color, [&](int x, int y) {
    const int dx = x - text.origin.x;
    const int dy = y - text.origin.y;
    if (dx < 0 || dy < 0) {
      return false;
    }
    const int row = dy / text.scale;
    const int column = dx / text.scale;
    const int letter = column / kGlyphAdvance;
    const int bit = column % kGlyphAdvance;
    if (row >= kGlyphHeight || static_cast<std::size_t>(letter) >= length || bit >= kGlyphWidth) {
      return false;
    }
    const unsigned char ch = static_cast<unsigned char>(bytes[letter]);
    const uint8_t glyph_row = kGlyphs[(ch >= ' ' && ch <= '~' ? ch : '?') - ' '][row];
    return (glyph_row & (1 << (kGlyphWidth - 1 - bit))) != 0;
  });
}

int MaskCoverage(const uint8_t* row, int x, uint8_t bpp) {
  if (bpp == 8) {
    return row[x];
  }
  if (bpp == 1) {
    return ((row[x / 8] >> (7 - x % 8)) & 1) * 255;
  }
  const int nibble = (row[x / 2] >> (x % 2 == 0 ? 4 : 0)) & 0x0f;
  return (nibble * 255 + 7) / 15;
}

template <bool Legacy>
void DrawAlphaMask(const RasterArea<Legacy>& area, const DrawCmd& cmd) {
  const auto& mask = cmd.payload.alpha_mask;
  if (mask.mask_data == nullptr || mask.src_w <= 0 || mask.src_h <= 0 ||
      (mask.bpp != 1 && mask.bpp != 4 && mask.bpp != 8) ||
      mask.src_stride_bytes < (mask.src_w * mask.bpp + 7) / 8 || area.SkipsColor(cmd.color)) {
    return;
  }
  area.VisitRows(mask.dst.x, mask.dst.y, mask.dst.x + mask.src_w, mask.dst.y + mask.src_h,
                 [&](auto* pixels, int first, int last, int y) {
                   const auto offset =
                       static_cast<std::size_t>(y - mask.dst.y) * mask.src_stride_bytes;
                   const auto* row = mask.mask_data + offset;
                   for (int x = first; x < last; ++x) {
                     const int coverage = MaskCoverage(row, x - mask.dst.x, mask.bpp);
                     area.PutColor(pixels, x - first, x, y, WithCoverage(cmd.color, coverage));
                   }
                 });
}

bool SkipsBlit(const DrawCmd& cmd) {
  const auto& blit = cmd.payload.blit;
  return blit.pixels == nullptr || blit.src_w <= 0 || blit.src_h <= 0 ||
         blit.src_stride < blit.src_w ||
         (cmd.blend_mode == BlendMode::kSrcOver && cmd.color.a == 0);
}

template <bool Legacy>
void DrawBlit(const RasterArea<Legacy>& area, const DrawCmd& cmd) {
  if (SkipsBlit(cmd)) {
    return;
  }
  const auto& blit = cmd.payload.blit;
  const bool swapped = area.Swapped();
  RasterArea<Legacy> blit_area = area;
  blit_area.clip = area.clip.Intersect({blit.dst.x, blit.dst.y, blit.src_w, blit.src_h});
  blit_area.VisitRows([&](auto* pixels, int first, int last, int y) {
    const auto* src = blit.pixels + static_cast<std::size_t>(y - blit.dst.y) * blit.src_stride +
                      (first - blit.dst.x);
    for (int i = 0; i < last - first; ++i) {
      if constexpr (Legacy) {
        if (cmd.color.a == 255) {
          pixels[i] = swapped ? SwapBytes(src[i]) : src[i];
          continue;
        }
      }
      Color color = DecodeRgb565(src[i]);
      color.a = cmd.color.a;
      area.PutColor(pixels, i, first + i, y, color);
    }
  });
}

PremulPixel ReadTexel(const SurfaceView& src, const uint8_t* row, int x) {
  switch (src.format) {
    case PixelFormat::kRgb565:
    case PixelFormat::kRgb565Swapped: {
      const Color color = ReadRgb565(row + x * 2, src.format == PixelFormat::kRgb565Swapped);
      return {color.r, color.g, color.b, 255};
    }
    case PixelFormat::kArgb8888:
      return PremulPixel::FromPacked(ReadPixel<uint32_t>(row + x * 4));
    case PixelFormat::kAlpha8:
      return {0, 0, 0, row[x]};
  }
  return {};
}

PremulPixel ReadTexel(const SurfaceView& src, int x, int y) {
  if (x < 0 || x >= src.width || y < 0 || y >= src.height) {
    return {};
  }
  const auto* row =
      static_cast<const uint8_t*>(src.data) + static_cast<std::size_t>(y) * src.stride_bytes;
  return ReadTexel(src, row, x);
}

uint32_t ReadArgbTexel(const SurfaceView& src, int x, int y) {
  if (x < 0 || x >= src.width || y < 0 || y >= src.height) {
    return 0;
  }
  const auto* row =
      static_cast<const uint8_t*>(src.data) + static_cast<std::size_t>(y) * src.stride_bytes;
  return ReadPixel<uint32_t>(row + x * 4);
}

PremulPixel InterpolateTexels(PremulPixel p00, PremulPixel p10, PremulPixel p01, PremulPixel p11,
                              float dx, float dy) {
  const auto mix = [&](uint8_t PremulPixel::* channel) {
    const float top = p00.*channel + (p10.*channel - p00.*channel) * dx;
    const float bottom = p01.*channel + (p11.*channel - p01.*channel) * dx;
    return static_cast<uint8_t>(top + (bottom - top) * dy + 0.5f);
  };
  return {mix(&PremulPixel::r), mix(&PremulPixel::g), mix(&PremulPixel::b), mix(&PremulPixel::a)};
}

template <bool FlatArgb>
PremulPixel SampleBilinear(const SurfaceView& src, PointF p, bool clamp) {
  float texel_x = p.x - 0.5f;
  float texel_y = p.y - 0.5f;
  if (clamp) {
    texel_x = std::clamp(texel_x, 0.0f, static_cast<float>(src.width - 1));
    texel_y = std::clamp(texel_y, 0.0f, static_cast<float>(src.height - 1));
  }
  const int x = static_cast<int>(std::floor(texel_x));
  const int y = static_cast<int>(std::floor(texel_y));
  const int next_x = clamp ? std::min(x + 1, src.width - 1) : x + 1;
  const int next_y = clamp ? std::min(y + 1, src.height - 1) : y + 1;
  if constexpr (FlatArgb) {
    const uint32_t p00 = ReadArgbTexel(src, x, y);
    const uint32_t p10 = ReadArgbTexel(src, next_x, y);
    const uint32_t p01 = ReadArgbTexel(src, x, next_y);
    const uint32_t p11 = ReadArgbTexel(src, next_x, next_y);
    if (p00 == p10 && p00 == p01 && p00 == p11) {
      return PremulPixel::FromPacked(p00);
    }
    return InterpolateTexels(PremulPixel::FromPacked(p00), PremulPixel::FromPacked(p10),
                             PremulPixel::FromPacked(p01), PremulPixel::FromPacked(p11),
                             texel_x - x, texel_y - y);
  } else {
    return InterpolateTexels(ReadTexel(src, x, y), ReadTexel(src, next_x, y),
                             ReadTexel(src, x, next_y), ReadTexel(src, next_x, next_y),
                             texel_x - x, texel_y - y);
  }
}

struct SurfacePaint {
  const SurfaceView& src;
  const RasterArea<false>& area;
  const DrawCmd& cmd;

  void Put(uint8_t* row, int offset, int x, int y, PremulPixel sample) const {
    if (src.format == PixelFormat::kAlpha8) {
      sample = PremulPixel::FromColor(WithCoverage(cmd.color, sample.a));
    }
    if (cmd.payload.blit_surface.opacity != 255) {
      sample = sample.Scale(cmd.payload.blit_surface.opacity);
    }
    area.PutPremul(area.Advance(row, offset), x, y, sample);
  }
};

void DrawTranslatedSurface(const SurfacePaint& paint, const Matrix2D& translation) {
  constexpr int kMin = std::numeric_limits<int16_t>::min();
  constexpr int kMax = std::numeric_limits<int16_t>::max();
  const SurfaceView& src = paint.src;
  if (translation.tx < 2 * kMin || translation.tx > 2 * kMax || translation.ty < 2 * kMin ||
      translation.ty > 2 * kMax) {
    return;
  }
  const int tx = static_cast<int>(translation.tx);
  const int ty = static_cast<int>(translation.ty);
  const bool copy_rgb565 = paint.area.alpha_mask == nullptr && BytesPerPixel(src.format) == 2 &&
#if MCUI_RENDER_EFFECTS
                           paint.cmd.blend_mode <= BlendMode::kSrc &&
#endif
                           BytesPerPixel(paint.area.target.format) == 2 && !paint.cmd.dither &&
                           paint.cmd.payload.blit_surface.opacity == 255;
  paint.area.VisitRows(
      tx, ty, tx + src.width, ty + src.height, [&](uint8_t* pixels, int first, int last, int y) {
        const auto* row = static_cast<const uint8_t*>(src.data) +
                          static_cast<std::size_t>(y - ty) * src.stride_bytes;
        if (copy_rgb565) {
          const uint8_t* input = row + (first - tx) * 2;
          const int count = last - first;
          if (src.format == paint.area.target.format) {
            std::memmove(pixels, input, static_cast<std::size_t>(count) * 2);
          } else {
            for (int i = 0; i < count; ++i) {
              StorePixel(pixels + i * 2, SwapBytes(ReadPixel<uint16_t>(input + i * 2)));
            }
          }
          return;
        }
        for (int x = first; x < last; ++x) {
          paint.Put(pixels, x - first, x, y, ReadTexel(src, row, x - tx));
        }
      });
}

void ClipAffineSamples(const Matrix2D& inverse, int y, bool expanded, float max_x, float max_y,
                       int& first, int& last) {
  const auto project = [&](int x) { return inverse.TransformPoint({x + 0.5f, y + 0.5f}); };
  const PointF left = project(first);
  const PointF right = project(last - 1);
  if (!std::isfinite(left.x) || !std::isfinite(right.x) || !std::isfinite(left.y) ||
      !std::isfinite(right.y)) {
    return;
  }
  int sample_first = first;
  int sample_last = last;
  const auto clip_axis = [&](float PointF::* axis, bool increasing, float upper) {
    const auto below = [expanded](float value) {
      return expanded ? value <= -0.5f : value < 0.0f;
    };
    const auto before = [&](float value) { return increasing ? below(value) : value >= upper; };
    const auto after = [&](float value) { return increasing ? value >= upper : below(value); };
    if (before(right.*axis) || after(left.*axis)) {
      sample_last = sample_first;
      return;
    }
    const auto partition = [&](const auto& in_prefix) {
      int low = sample_first;
      int high = sample_last;
      while (low < high) {
        const int mid = low + (high - low) / 2;
        if (in_prefix(project(mid).*axis)) {
          low = mid + 1;
        } else {
          high = mid;
        }
      }
      return low;
    };
    if (before(left.*axis)) {
      sample_first = partition(before);
    }
    if (after(right.*axis)) {
      sample_last = partition([&](float value) { return !after(value); });
    }
  };
  clip_axis(&PointF::x, inverse.a > 0.0f, max_x);
  if (sample_first < sample_last) {
    clip_axis(&PointF::y, inverse.b > 0.0f, max_y);
  }
  first = sample_first;
  last = sample_last;
}

template <bool FlatArgb>
void DrawTransformedSurface(const SurfacePaint& paint, const Matrix2D& inverse) {
  const auto& cmd = paint.cmd;
  const auto& blit = cmd.payload.blit_surface;
  const SurfaceView& src = paint.src;
  const bool bilinear = FlatArgb || blit.sample_mode == SampleMode::kBilinear;
  const bool clamp = blit.edge_mode == EdgeMode::kClamp;
  const bool expanded = bilinear && !clamp;
  const float padding = expanded ? 0.5f : 0.0f;
  const float max_x = src.width + padding;
  const float max_y = src.height + padding;
#if MCUI_RENDER_EFFECTS
  const bool skip_outside = clamp || !BlendsZeroCoverage(cmd.blend_mode);
#else
  constexpr bool skip_outside = true;
#endif
  const bool clip_samples = skip_outside && inverse.a != 0.0f && inverse.b != 0.0f;
  paint.area.VisitRows([&](uint8_t* pixels, int first, int last, int y) {
    int sample_first = first;
    int sample_last = last;
    if (clip_samples && last - first >= 32) {
      ClipAffineSamples(inverse, y, expanded, max_x, max_y, sample_first, sample_last);
    }
    for (int x = sample_first; x < sample_last; ++x) {
      const PointF p = inverse.TransformPoint({x + 0.5f, y + 0.5f});
      const bool inside_lower_edge =
          expanded ? p.x > -padding && p.y > -padding : p.x >= 0.0f && p.y >= 0.0f;
      if (inside_lower_edge && p.x < max_x && p.y < max_y) {
        const PremulPixel sample =
            bilinear ? SampleBilinear<FlatArgb>(src, p, clamp)
                     : ReadTexel(src, static_cast<int>(p.x), static_cast<int>(p.y));
        paint.Put(pixels, x - first, x, y, sample);
      }
#if MCUI_RENDER_EFFECTS
      else if (!clamp && BlendsZeroCoverage(cmd.blend_mode)) {
        paint.Put(pixels, x - first, x, y, {});
      }
#endif
    }
  });
}

bool SkipsBlitSurface(const DrawCmd& cmd) {
  const auto& blit = cmd.payload.blit_surface;
  return (blit.opacity == 0 && cmd.blend_mode == BlendMode::kSrcOver) || !blit.src.Valid();
}

struct FixedSampleAxis {
  int anchor;
  int64_t anchor_fp;
  int64_t step;

  int64_t At(int coordinate) const { return anchor_fp + int64_t{coordinate - anchor} * step; }
};

bool MakeFixedSampleAxis(float step, float translation, int first, int last, int anchor,
                         FixedSampleAxis& axis) {
  constexpr float kMinStep = 0x1p-16f;
  constexpr double kLimit = 0x1p20;
  constexpr double kMaxError = 0x1p-9;
  constexpr double kFixedScale = 65536.0;
  if (!(step >= kMinStep && step <= kLimit)) {
    return false;
  }
  const auto project = [&](int coordinate) {
    return static_cast<double>(step) * (static_cast<double>(coordinate) + 0.5) + translation;
  };
  const double first_pos = project(first);
  const double last_pos = project(last);
  if (!(std::abs(first_pos) <= kLimit && std::abs(last_pos) <= kLimit)) {
    return false;
  }
  axis = {anchor, std::llround(project(anchor) * kFixedScale),
          std::llround(static_cast<double>(step) * kFixedScale)};
  const double first_error =
      std::abs(static_cast<double>(axis.At(first)) / kFixedScale - first_pos);
  const double last_error = std::abs(static_cast<double>(axis.At(last)) / kFixedScale - last_pos);
  return std::max(first_error, last_error) <= kMaxError;
}

struct BilinearTexels {
  int first;
  int second;
  uint32_t weight;
};

BilinearTexels ClampBilinearTexels(int64_t pos, int extent) {
  const int64_t texel = std::clamp<int64_t>(pos - 32768, 0, int64_t{extent - 1} << 16);
  const int first = static_cast<int>(texel >> 16);
  return {first, std::min(first + 1, extent - 1),
          static_cast<uint32_t>(((texel & 0xffff) + 128) >> 8)};
}

template <bool SrcSwapped>
uint16_t ReadRgb565Texel(const uint8_t* row, int x) {
  const uint16_t pixel = ReadPixel<uint16_t>(row + x * 2);
  return SrcSwapped ? SwapBytes(pixel) : pixel;
}

template <bool SrcSwapped, bool MixRows>
uint16_t SampleBilinearRgb565(const uint8_t* row0, const uint8_t* row1, int width,
                              int64_t u_pos_fp, uint32_t wy) {
  const auto [x0, x1, wx] = ClampBilinearTexels(u_pos_fp, width);
  const uint16_t c00 = ReadRgb565Texel<SrcSwapped>(row0, x0);
  const uint16_t c10 = ReadRgb565Texel<SrcSwapped>(row0, x1);
  const auto channel = [](uint16_t color, int shift, uint32_t mask) {
    return (static_cast<uint32_t>(color) >> shift) & mask;
  };
  const auto pack = [](const auto& mix) {
    return static_cast<uint16_t>((mix(11, 31) << 11) | (mix(5, 63) << 5) | mix(0, 31));
  };
  if constexpr (!MixRows) {
    if (c00 == c10) {
      return c00;
    }
    return pack([&](int shift, uint32_t mask) {
      return (channel(c00, shift, mask) * (256 - wx) + channel(c10, shift, mask) * wx + 128) >> 8;
    });
  } else {
    const uint16_t c01 = ReadRgb565Texel<SrcSwapped>(row1, x0);
    const uint16_t c11 = ReadRgb565Texel<SrcSwapped>(row1, x1);
    if (c00 == c10 && c00 == c01 && c00 == c11) {
      return c00;
    }
    const uint32_t w00 = (256 - wx) * (256 - wy);
    const uint32_t w10 = wx * (256 - wy);
    const uint32_t w01 = (256 - wx) * wy;
    const uint32_t w11 = wx * wy;
    return pack([&](int shift, uint32_t mask) {
      return (channel(c00, shift, mask) * w00 + channel(c10, shift, mask) * w10 +
              channel(c01, shift, mask) * w01 + channel(c11, shift, mask) * w11 + 32768) >> 16;
    });
  }
}

template <bool SrcSwapped, bool DstSwapped, bool Bilinear>
void DrawAxisAlignedRgb565Surface(const SurfacePaint& paint, FixedSampleAxis u,
                                  FixedSampleAxis v) {
  const SurfaceView& src = paint.src;
  const int64_t u_end = int64_t{src.width} << 16;
  const int64_t v_end = int64_t{src.height} << 16;
  const auto row = [&](int y) {
    return static_cast<const uint8_t*>(src.data) + static_cast<std::size_t>(y) * src.stride_bytes;
  };
  paint.area.VisitRows([&](uint8_t* pixels, int first, int last, int y) {
    const int64_t v_pos_fp = v.At(y);
    if (v_pos_fp < 0 || v_pos_fp >= v_end) {
      return;
    }
    const auto draw_row = [&](const auto& sample) {
      int64_t u_pos_fp = u.At(first);
      for (int x = first; x < last; ++x, u_pos_fp += u.step) {
        if (u_pos_fp < 0 || u_pos_fp >= u_end) {
          continue;
        }
        const uint16_t pixel = sample(u_pos_fp);
        constexpr bool kSwapOutput = Bilinear ? DstSwapped : SrcSwapped != DstSwapped;
        StorePixel(pixels + (x - first) * 2, kSwapOutput ? SwapBytes(pixel) : pixel);
      }
    };
    if constexpr (Bilinear) {
      const auto [y0, y1, wy] = ClampBilinearTexels(v_pos_fp, src.height);
      const auto* row0 = row(y0);
      if (y0 == y1 || wy == 0) {
        draw_row([&](int64_t pos) {
          return SampleBilinearRgb565<SrcSwapped, false>(row0, row0, src.width, pos, 0);
        });
      } else {
        const auto* row1 = row(y1);
        draw_row([&](int64_t pos) {
          return SampleBilinearRgb565<SrcSwapped, true>(row0, row1, src.width, pos, wy);
        });
      }
    } else {
      const auto* row0 = row(static_cast<int>(v_pos_fp >> 16));
      draw_row([&](int64_t pos) { return ReadPixel<uint16_t>(row0 + (pos >> 16) * 2); });
    }
  });
}

template <bool SrcSwapped, bool DstSwapped>
void DrawAxisAlignedRgb565Surface(const SurfacePaint& paint, FixedSampleAxis u,
                                  FixedSampleAxis v) {
  if (paint.cmd.payload.blit_surface.sample_mode == SampleMode::kBilinear) {
    DrawAxisAlignedRgb565Surface<SrcSwapped, DstSwapped, true>(paint, u, v);
  } else {
    DrawAxisAlignedRgb565Surface<SrcSwapped, DstSwapped, false>(paint, u, v);
  }
}

void DrawAxisAlignedRgb565Surface(const SurfacePaint& paint, FixedSampleAxis u,
                                  FixedSampleAxis v) {
  const auto draw = [&]<bool SrcSwapped>() {
    if (paint.area.Swapped()) {
      DrawAxisAlignedRgb565Surface<SrcSwapped, true>(paint, u, v);
    } else {
      DrawAxisAlignedRgb565Surface<SrcSwapped, false>(paint, u, v);
    }
  };
  if (paint.src.format == PixelFormat::kRgb565Swapped) {
    draw.operator()<true>();
  } else {
    draw.operator()<false>();
  }
}

void DrawBlitSurface(const RasterArea<false>& area, const DrawCmd& cmd) {
  if (SkipsBlitSurface(cmd)) {
    return;
  }
  const auto& blit = cmd.payload.blit_surface;
  const SurfaceView& src = blit.src;
  const SurfacePaint paint{src, area, cmd};
  if (detail::IsIntegerTranslation(blit.transform)) {
    DrawTranslatedSurface(paint, blit.transform);
    return;
  }
  Matrix2D inverse;
  if (!blit.transform.Invert(inverse)) {
    return;
  }
  const Matrix2D& transform = blit.transform;
  const Rect& bounds = cmd.bounds;
  FixedSampleAxis u;
  FixedSampleAxis v;
  if (BytesPerPixel(src.format) == 2 && BytesPerPixel(area.target.format) == 2 &&
      area.alpha_mask == nullptr && !area.dither && blit.opacity == 255 &&
      blit.edge_mode == EdgeMode::kClamp && cmd.blend_mode <= BlendMode::kSrc &&
      transform.b == 0.0f && transform.c == 0.0f && transform.a > 0.0f && transform.d > 0.0f &&
      src.width > 0 && src.height > 0 &&
      MakeFixedSampleAxis(inverse.a, inverse.tx, bounds.x, bounds.Right() - 1,
                          bounds.x + bounds.width / 2, u) &&
      MakeFixedSampleAxis(inverse.d, inverse.ty, bounds.y, bounds.Bottom() - 1,
                          bounds.y + bounds.height / 2, v)) {
    DrawAxisAlignedRgb565Surface(paint, u, v);
    return;
  }
  if (blit.sample_mode == SampleMode::kBilinear && src.format == PixelFormat::kArgb8888) {
    DrawTransformedSurface<true>(paint, inverse);
  } else {
    DrawTransformedSurface<false>(paint, inverse);
  }
}

bool TryDrawAccelerated(IBlitFillAccelerator& accelerator, const Surface& target,
                         const Point& origin, const ClipEdges& clip, const DrawCmd& cmd) {
  switch (cmd.type) {
    case CmdType::kFillRect:
      return accelerator.TryFillRect(target, origin, clip.ToRect(), cmd.color, cmd.blend_mode);
    case CmdType::kRoundRect:
      return TryDrawRoundRect(accelerator, target, origin, clip, cmd);
    case CmdType::kBlit: {
      bool equivalent_blend = cmd.color.a == 255 || BytesPerPixel(target.format) != 2;
#if MCUI_RENDER_EFFECTS
      equivalent_blend = equivalent_blend || cmd.blend_mode > BlendMode::kSrc;
#endif
      if (!equivalent_blend) {
        return false;
      }
      const auto& blit = cmd.payload.blit;
      const auto src =
          SurfaceView::FromRgb565(blit.pixels, blit.src_w, blit.src_h, blit.src_stride);
      const ByteRange src_bytes = src.ByteSpan();
      if (src_bytes.Empty()) {
        return true;
      }
      if (src_bytes.Overlaps(target.ByteSpan())) {
        return false;
      }
      return accelerator.TryBlitSurface(target, origin, clip.ToRect(),
                                        {.src = src,
                                         .transform = Matrix2D::Translate(blit.dst.x, blit.dst.y),
                                         .opacity = cmd.color.a,
                                         .blend_mode = cmd.blend_mode});
    }
    case CmdType::kBlitSurface: {
      const auto& blit = cmd.payload.blit_surface;
      return accelerator.TryBlitSurface(target, origin, clip.ToRect(),
                                        {blit.src, blit.transform, blit.opacity, cmd.blend_mode,
                                         blit.sample_mode, blit.edge_mode, cmd.color});
    }
    default:
      return false;
  }
}

#if MCUI_RENDER_VECTOR
constexpr float kFullTurnRad = 2.0f * std::numbers::pi_v<float>;

float Spread(float value, SpreadMode mode) {
  switch (mode) {
    case SpreadMode::kClamp:
      return std::clamp(value, 0.0f, 1.0f);
    case SpreadMode::kRepeat:
      return value - floorf(value);
    case SpreadMode::kReflect: {
      const float half = value * 0.5f;
      return 1 - std::abs(2 * (half - floorf(half)) - 1);
    }
  }
  return 0;
}

int TileIndex(float index, int size, TileMode mode) {
  if (index >= 0 && index < size) {
    return static_cast<int>(index);
  }
  if (mode == TileMode::kClamp) {
    return index < 0 ? 0 : size - 1;
  }
  const int period = mode == TileMode::kRepeat ? size : size * 2;
  constexpr float kIntLimit = 0x1p31f;
  const int remainder = index >= -kIntLimit && index < kIntLimit
                            ? static_cast<int>(index) % period
                            : static_cast<int>(fmodf(index, period));
  const int wrapped = remainder < 0 ? remainder + period : remainder;
  return wrapped < size ? wrapped : period - 1 - wrapped;
}

PremulPixel SamplePattern(const SurfacePattern& pattern, float x, float y) {
  const SurfaceView& src = pattern.surface;
  if (pattern.sample_mode == SampleMode::kNearest) {
    return ReadTexel(src, TileIndex(floorf(x), src.width, pattern.tile_x),
                     TileIndex(floorf(y), src.height, pattern.tile_y));
  }

  x -= 0.5f;
  y -= 0.5f;
  const float left = floorf(x);
  const float top = floorf(y);
  const int x0 = TileIndex(left, src.width, pattern.tile_x);
  const int x1 = TileIndex(left + 1, src.width, pattern.tile_x);
  const auto* base = static_cast<const uint8_t*>(src.data);
  const auto row = [&](float index) {
    return base + static_cast<std::size_t>(TileIndex(index, src.height, pattern.tile_y)) *
                      src.stride_bytes;
  };
  const auto* row0 = row(top);
  const auto* row1 = row(top + 1);
  return InterpolateTexels(ReadTexel(src, row0, x0), ReadTexel(src, row0, x1),
                           ReadTexel(src, row1, x0), ReadTexel(src, row1, x1), x - left, y - top);
}

struct VectorSpan {
  const RasterArea<false>& area;
  uint8_t* row;
  const float* coverage;
  int first;
  int last;
  int y;
  uint8_t opacity;
  bool keep_zero;
  bool replaces_covered;

  uint8_t CoverageAt(int x) const {
    return static_cast<uint8_t>(std::clamp(coverage[x - first], 0.0f, 1.0f) * 255 + 0.5f);
  }

  uint8_t AlphaAt(int x) const {
    if (coverage[x - first] <= 0 && !keep_zero) {
      return 0;
    }
    uint8_t alpha = CoverageAt(x);
    if (opacity != 255) {
      alpha = ScaleChannel(alpha, opacity);
    }
    if (alpha == 0 && (keep_zero || replaces_covered)) {
      PutColor(x, Color::FromHex(0, 0));
    }
    return alpha;
  }

  void PutColor(int x, Color color) const { area.PutColor(row, x - first, x, y, color); }

  void PutSample(int x, PremulPixel sample) const {
    area.PutPremul(area.Advance(row, x - first), x, y, sample);
  }

  template <typename Shade>
  void Paint(int begin, int end, const Shade& shade) const {
    for (int x = begin; x < end; ++x) {
      if (const uint8_t alpha = AlphaAt(x); alpha != 0) {
        shade(x, alpha);
      }
    }
  }
};

float AdvanceSample(float value, float step) { return value + step; }

PointF AdvanceSample(PointF value, PointF step) { return {value.x + step.x, value.y + step.y}; }

bool Finite(PointF point) { return std::isfinite(point.x) && std::isfinite(point.y); }

template <typename Project, typename Step, typename Valid, typename Shade, typename Fallback>
void PaintStepped(const VectorSpan& span, const Project& project, Step step, const Valid& valid,
                  const Shade& shade, const Fallback& fallback) {
  constexpr int kBlockWidth = 16;
  for (int first = span.first; first < span.last;) {
    // Absolute anchors give a pixel the same floating-point samples under any replay clip.
    const int anchor = first & ~(kBlockWidth - 1);
    const int boundary = anchor + kBlockWidth;
    const int last = std::min(span.last, boundary);
    auto value = project(anchor);
    if (valid(value, project(boundary - 1))) {
      for (int x = anchor; x < first; ++x) {
        value = AdvanceSample(value, step);
      }
      for (int x = first; x < last; ++x) {
        if (const uint8_t alpha = span.AlphaAt(x); alpha != 0) {
          shade(x, alpha, value);
        }
        value = AdvanceSample(value, step);
      }
    } else {
      span.Paint(first, last, fallback);
    }
    first = last;
  }
}

class VectorShader {
 public:
  explicit VectorShader(const DrawCmd& cmd) : data_(cmd.payload.vector_path) {}

  bool Prepare() {
    const auto& paint = data_.paint;
    switch (paint.type) {
      case PaintType::kSolid:
        return true;
      case PaintType::kLinearGradient: {
        if (paint.shader.linear == nullptr) {
          return false;
        }
        const auto& gradient = *paint.shader.linear;
        start_ = gradient.p0;
        const float dx = gradient.p1.x - start_.x;
        const float dy = gradient.p1.y - start_.y;
        if (dx != 0 || dy != 0) {
          const float scale = std::max(std::abs(dx), std::abs(dy));
          const bool large = !std::isfinite(scale);
          const float sx = large ? gradient.p1.x * 0.5f - start_.x * 0.5f : dx;
          const float sy = large ? gradient.p1.y * 0.5f - start_.y * 0.5f : dy;
          linear_scale_ = std::max(std::abs(sx), std::abs(sy));
          const float nx = sx / linear_scale_;
          const float ny = sy / linear_scale_;
          const float factor = (large ? 0.5f : 1.0f) / (nx * nx + ny * ny);
          dx_ = nx * factor;
          dy_ = ny * factor;
          inverse_scale_ = 1.0f / linear_scale_;
        }
        return InitGradient(gradient) && Invert(gradient.local_transform);
      }
      case PaintType::kRadialGradient: {
        if (paint.shader.radial == nullptr) {
          return false;
        }
        const auto& gradient = *paint.shader.radial;
        start_ = gradient.center;
        radial_radius_ = gradient.radius;
        inverse_radius_ = radial_radius_ > 0 ? 1.0f / radial_radius_ : 0;
        return InitGradient(gradient) && Invert(gradient.local_transform);
      }
      case PaintType::kPattern:
        return paint.shader.pattern != nullptr && paint.shader.pattern->surface.Valid() &&
               Invert(paint.shader.pattern->local_transform);
      case PaintType::kConicGradient: {
        if (paint.shader.conic == nullptr) {
          return false;
        }
        const auto& gradient = *paint.shader.conic;
        if (!std::isfinite(gradient.start_angle_rad) || !std::isfinite(gradient.sweep_angle_rad)) {
          return false;
        }
        start_ = gradient.center;
        conic_start_ = remainderf(gradient.start_angle_rad, kFullTurnRad);
        conic_sweep_ = gradient.sweep_angle_rad;
        return InitGradient(gradient) && Invert(gradient.local_transform);
      }
    }
    return false;
  }

  void PaintSpan(const VectorSpan& span) const {
    switch (data_.paint.type) {
      case PaintType::kSolid:
        PaintSolid(span);
        break;
      case PaintType::kLinearGradient:
        PaintLinear(span);
        break;
      case PaintType::kRadialGradient:
        PaintRadial(span);
        break;
      case PaintType::kConicGradient:
        span.Paint(span.first, span.last, [&](int x, uint8_t alpha) {
          span.PutColor(x, WithCoverage(ConicColor(SamplePoint(x, span.y)), alpha));
        });
        break;
      case PaintType::kPattern:
        PaintPattern(span);
        break;
    }
  }

 private:
  PointF SamplePoint(int x, int y) const {
    return inverse_.TransformPoint({x + 0.5f, y + 0.5f});
  }

  PointF RelativePoint(int x, int y) const {
    const PointF p = SamplePoint(x, y);
    return {p.x - start_.x, p.y - start_.y};
  }

  void PaintSolid(const VectorSpan& span) const {
    const Color color = data_.paint.color;
    const auto& area = span.area;
    if (span.opacity != 255 || color.a != 255 || area.blend != BlendMode::kSrcOver ||
        area.alpha_mask != nullptr || area.dither || BytesPerPixel(area.target.format) != 2) {
      span.Paint(span.first, span.last, [&](int x, uint8_t alpha) {
        span.PutColor(x, WithCoverage(color, alpha));
      });
      return;
    }

    const uint16_t packed = area.Swapped() ? color.ToRgb565Swapped() : color.ToRgb565();
    for (int x = span.first; x < span.last;) {
      const auto alpha = span.CoverageAt(x);
      if (alpha != 255) {
        if (alpha != 0) {
          span.PutColor(x, WithCoverage(color, alpha));
        }
        ++x;
        continue;
      }
      const int first = x++;
      while (x < span.last && span.CoverageAt(x) == 255) {
        ++x;
      }
      uint8_t* pixels = span.row + (first - span.first) * 2;
      for (int i = 0; i < x - first; ++i) {
        StorePixel(pixels + i * 2, packed);
      }
    }
  }

  void PaintLinear(const VectorSpan& span) const {
    if (linear_scale_ == 0) {
      PaintLastStop(span);
      return;
    }
    const auto project = [&](int x) {
      const PointF point = RelativePoint(x, span.y);
      const float projected = dx_ * point.x + dy_ * point.y;
      return std::isfinite(inverse_scale_) ? projected * inverse_scale_
                                           : projected / linear_scale_;
    };
    const auto shade = [&](int x, uint8_t alpha, float t) {
      span.PutColor(x, WithCoverage(InterpolateStops(Spread(t, spread_)), alpha));
    };
    const auto fallback = [&](int x, uint8_t alpha) { shade(x, alpha, project(x)); };
    const float step = (dx_ * inverse_.a + dy_ * inverse_.b) * inverse_scale_;
    if (!std::isfinite(inverse_scale_) || !(std::abs(step) <= 0x1p120f)) {
      span.Paint(span.first, span.last, fallback);
      return;
    }
    PaintStepped(
        span, project, step,
        [](float first, float last) {
          return std::abs(first) <= 0x1p126f && std::abs(last) <= 0x1p126f;
        },
        shade, fallback);
  }

  void PaintRadial(const VectorSpan& span) const {
    if (radial_radius_ <= 0) {
      PaintLastStop(span);
      return;
    }
    const auto project = [&](int x) { return RelativePoint(x, span.y); };
    const auto shade = [&](int x, uint8_t alpha, float t) {
      span.PutColor(x, WithCoverage(InterpolateStops(Spread(t, spread_)), alpha));
    };
    const auto fallback = [&](int x, uint8_t alpha) {
      const PointF p = project(x);
      const float squared = p.x * p.x + p.y * p.y;
      const float distance = squared > 0 && std::isfinite(squared) ? sqrtf(squared)
                                                                  : hypotf(p.x, p.y);
      shade(x, alpha, std::isfinite(inverse_radius_) ? distance * inverse_radius_
                                                    : distance / radial_radius_);
    };
    const PointF step{inverse_.a, inverse_.b};
    if (!std::isfinite(inverse_radius_) || !Finite(step)) {
      span.Paint(span.first, span.last, fallback);
      return;
    }
    const auto bounded = [](PointF p) {
      constexpr float kSafeSquare = 0x1p62f;
      return std::abs(p.x) <= kSafeSquare && std::abs(p.y) <= kSafeSquare;
    };
    PaintStepped(
        span, project, step, [&](PointF first, PointF last) {
          return bounded(first) && bounded(last) && bounded(step);
        },
        [&](int x, uint8_t alpha, PointF p) {
          const float squared = p.x * p.x + p.y * p.y;
          const float distance = squared == 0 ? hypotf(p.x, p.y) : sqrtf(squared);
          shade(x, alpha, distance * inverse_radius_);
        },
        fallback);
  }

  void PaintLastStop(const VectorSpan& span) const {
    const Color color = stops_[stop_count_ - 1].color;
    span.Paint(span.first, span.last, [&](int x, uint8_t alpha) {
      span.PutColor(x, WithCoverage(color, alpha));
    });
  }

  void PaintPattern(const VectorSpan& span) const {
    const SurfacePattern& pattern = *data_.paint.shader.pattern;
    const SurfaceView& source = pattern.surface;
    const auto project = [&](int x) { return SamplePoint(x, span.y); };
    const auto fallback = [&](int x, uint8_t alpha) {
      const PointF p = project(x);
      if (Finite(p)) {
        span.PutSample(x, SamplePattern(pattern, p.x, p.y).Scale(alpha));
      }
    };
    const PointF step{inverse_.a, inverse_.b};
    if (pattern.sample_mode != SampleMode::kNearest || pattern.tile_x != TileMode::kRepeat ||
        pattern.tile_y != TileMode::kRepeat ||
        !std::has_single_bit(static_cast<unsigned>(source.width)) ||
        !std::has_single_bit(static_cast<unsigned>(source.height)) || !Finite(step)) {
      span.Paint(span.first, span.last, fallback);
      return;
    }
    const auto integer_safe = [](PointF p) {
      // Beyond this bound, float steps can lose the fractional position of a texel.
      constexpr float kLimit = 0x1p16f;
      return std::abs(p.x) < kLimit && std::abs(p.y) < kLimit;
    };
    PaintStepped(
        span, project, step,
        [&](PointF first, PointF last) {
          return integer_safe(first) && integer_safe(last) && integer_safe(step);
        },
        [&](int x, uint8_t alpha, PointF p) {
          const int tx = static_cast<int>(floorf(p.x)) & (source.width - 1);
          const int ty = static_cast<int>(floorf(p.y)) & (source.height - 1);
          const auto* row = static_cast<const uint8_t*>(source.data) +
                            static_cast<std::size_t>(ty) * source.stride_bytes;
          span.PutSample(x, ReadTexel(source, row, tx).Scale(alpha));
        },
        fallback);
  }

  bool Invert(const Matrix2D& local) {
    return Matrix2D::Multiply(data_.transform, local).Invert(inverse_);
  }

  template <typename Gradient>
  bool InitGradient(const Gradient& gradient) {
    stop_count_ = gradient.stop_count;
    spread_ = gradient.spread;
    if (stop_count_ < 2 || stop_count_ > LinearGradient::kMaxStops) {
      return false;
    }
    for (std::size_t i = 0; i < stop_count_; ++i) {
      GradientStop stop = gradient.stops[i];
      if (!std::isfinite(stop.offset)) {
        return false;
      }
      stop.offset = std::clamp(stop.offset, 0.0f, 1.0f);
      std::size_t j = i;
      for (; j > 0 && stops_[j - 1].offset > stop.offset; --j) {
        stops_[j] = stops_[j - 1];
      }
      stops_[j] = stop;
    }
    for (std::size_t i = 1; i < stop_count_; ++i) {
      const float span = stops_[i].offset - stops_[i - 1].offset;
      inverse_stop_spans_[i] = span > 0 ? 1.0f / span : 0;
    }
    return true;
  }

  Color ConicColor(PointF point) const {
    if (conic_sweep_ == 0) {
      return stops_[stop_count_ - 1].color;
    }
    float dx = point.x - start_.x;
    float dy = point.y - start_.y;
    if (dx == 0 && dy == 0) {
      return stops_[0].color;
    }
    if ((!std::isfinite(dx) || !std::isfinite(dy)) && std::isfinite(point.x) &&
        std::isfinite(point.y)) {
      dx = point.x * 0.5f - start_.x * 0.5f;
      dy = point.y * 0.5f - start_.y * 0.5f;
    }
    constexpr float kPi = std::numbers::pi_v<float>;
    const float theta = dy == 0   ? (dx < 0 ? copysignf(kPi, dy) : dy)
                        : dx == 0 ? copysignf(kPi / 2, dy)
                                  : atan2f(dy, dx);
    float delta = conic_sweep_ > 0 ? theta - conic_start_ : conic_start_ - theta;
    if (delta < 0) {
      delta = delta == -kFullTurnRad
                  ? 0.0f
                  : std::min(delta + kFullTurnRad, std::nextafter(kFullTurnRad, 0.0f));
    } else if (delta >= kFullTurnRad) {
      delta = 0;
    }
    const float sweep = std::abs(conic_sweep_);
    float value = delta / sweep;
    if (std::isinf(value) && spread_ != SpreadMode::kClamp) {
      const float period = spread_ == SpreadMode::kRepeat ? sweep : 2 * sweep;
      value = fmodf(delta, period) / sweep;
    }
    return InterpolateStops(Spread(value, spread_));
  }

  Color InterpolateStops(float t) const {
    if (t < stops_[0].offset) {
      return stops_[0].color;
    }
    for (std::size_t i = 1; i < stop_count_; ++i) {
      if (t < stops_[i].offset) {
        const auto& lower = stops_[i - 1];
        const auto& upper = stops_[i];
        const float delta = t - lower.offset;
        const float inv_span = inverse_stop_spans_[i];
        const float fraction =
            std::isfinite(inv_span) ? delta * inv_span : delta / (upper.offset - lower.offset);
        const auto lerp = [fraction](uint8_t a, uint8_t b) {
          return static_cast<uint8_t>(a + (b - a) * fraction + 0.5f);
        };
        return {lerp(lower.color.r, upper.color.r), lerp(lower.color.g, upper.color.g),
                lerp(lower.color.b, upper.color.b), lerp(lower.color.a, upper.color.a)};
      }
    }
    return stops_[stop_count_ - 1].color;
  }

  const decltype(DrawCmd::payload.vector_path)& data_;
  Matrix2D inverse_{};
  GradientStop stops_[LinearGradient::kMaxStops]{};
  float inverse_stop_spans_[LinearGradient::kMaxStops]{};
  std::size_t stop_count_ = 0;
  SpreadMode spread_ = SpreadMode::kClamp;
  PointF start_{};
  float dx_ = 0;
  float dy_ = 0;
  float linear_scale_ = 0;
  float inverse_scale_ = 0;
  float radial_radius_ = 0;
  float inverse_radius_ = 0;
  float conic_start_ = 0;
  float conic_sweep_ = 0;
};

struct VectorPaintRows {
  const RasterArea<false>& area;
  const DrawCmd& cmd;
  const VectorShader& shader;

#if MCUI_RENDER_EFFECTS
  int next_y = area.clip.y;

  void ClearZeroCoverage(int left, int top, int right, int bottom) const {
    area.VisitRows(left, top, right, bottom, [&](uint8_t* row, int first, int last, int y) {
      for (int x = first; x < last; ++x) {
        area.PutColor(row, x - first, x, y, Color::FromHex(0, 0));
      }
    });
  }
#endif

  void PaintRow(int left, int right, int y, const float* coverage) {
#if MCUI_RENDER_EFFECTS
    const bool keep_zero = BlendsZeroCoverage(area.blend);
    if (keep_zero) {
      ClearZeroCoverage(area.clip.x, next_y, area.clip.Right(), y);
      ClearZeroCoverage(area.clip.x, y, left, y + 1);
      ClearZeroCoverage(right, y, area.clip.Right(), y + 1);
      next_y = y + 1;
    }
#else
    constexpr bool keep_zero = false;
#endif
    const auto& data = cmd.payload.vector_path;
    const bool replaces_covered = area.alpha_mask != nullptr && area.blend == BlendMode::kSrc;
    area.VisitRows(left, y, right, y + 1, [&](uint8_t* row, int first, int last, int screen_y) {
      shader.PaintSpan({area, row, coverage + (first - left), first, last, screen_y, data.opacity,
                        keep_zero, replaces_covered});
    });
  }
};
#endif

}

void SoftwareRasterizer::SetAccelerator(IBlitFillAccelerator* accelerator) {
  accelerator_ = accelerator;
}

IBlitFillAccelerator* SoftwareRasterizer::Accelerator() const { return accelerator_; }

void SoftwareRasterizer::FinishSurface(const Surface& target) {
  if (accelerator_ != nullptr) {
    accelerator_->FinishSurface(target);
  }
}

#if MCUI_RENDER_VECTOR
void SoftwareRasterizer::SetVectorScratch(VectorScratch scratch) {
  vector_scratch_ = scratch;
  last_vector_scratch_peak_bytes_ = 0;
}

std::size_t SoftwareRasterizer::VectorScratchCapacityBytes() const {
  return vector_scratch_.Valid() ? vector_scratch_.size_bytes : 0;
}

std::size_t SoftwareRasterizer::LastVectorScratchPeakBytes() const {
  return last_vector_scratch_peak_bytes_;
}
#endif

#if MCUI_RENDER_VECTOR || MCUI_RENDER_TTF
RenderStatus SoftwareRasterizer::PrepareFrame(const DisplayList& list, const Rect& viewport) {
#if MCUI_RENDER_VECTOR
  last_vector_scratch_peak_bytes_ = 0;
#endif
#if MCUI_RENDER_TTF
  last_ttf_scratch_peak_bytes_ = 0;
  last_ttf_dropped_glyphs_ = 0;
  last_ttf_diag_ = {};
#endif
#if MCUI_RENDER_VECTOR
  for (std::size_t i = 0; i < list.Count(); ++i) {
    const DrawCmd& cmd = list.Data()[i];
    if ((cmd.type != CmdType::kFillPath && cmd.type != CmdType::kStrokePath) ||
        viewport.Intersect(cmd.clip).Intersect(cmd.bounds).Empty()) {
      continue;
    }
    if (!vector_scratch_.Valid() || !MeasureVectorScratch(cmd, viewport)) {
      return RenderStatus::kScratchExhausted;
    }
  }
#endif
#if MCUI_RENDER_TTF
  bool cache_started = false;
  for (std::size_t i = 0; i < list.Count(); ++i) {
    const DrawCmd& cmd = list.Data()[i];
    if (cmd.type != CmdType::kTtfText ||
        viewport.Intersect(cmd.clip).Intersect(cmd.bounds).Empty()) {
      continue;
    }
    if (!cache_started) {
      if (ttf_cache_ == nullptr || !ttf_cache_->Valid() || !ttf_scratch_.Valid()) {
        RecordMissingTtfResources(cmd);
        return RenderStatus::kScratchExhausted;
      }
      ttf_cache_->BeginFrame();
      cache_started = true;
    }
    if (!PrepareTtfText(cmd)) {
      return RenderStatus::kScratchExhausted;
    }
  }
#endif
  return RenderStatus::kOk;
}
#endif

#if MCUI_RENDER_VECTOR
void SoftwareRasterizer::DrawVector(const Surface& target, Point origin, const Rect& clip,
                                    const DrawCmd& cmd, const IMaskSpanProvider* mask) {
  if (!target.Valid()) {
    return;
  }
  const auto& data = cmd.payload.vector_path;
  const Rect visible = clip.Intersect(cmd.clip)
                           .Intersect(cmd.bounds)
                           .Intersect({origin.x, origin.y, target.width, target.height});
  VectorShader shader(cmd);
  bool skip_transparent = true;
#if MCUI_RENDER_EFFECTS
  skip_transparent = !BlendsZeroCoverage(cmd.blend_mode);
#endif
  const bool replaces_covered = cmd.alpha_mask != nullptr && cmd.blend_mode == BlendMode::kSrc;
  if (visible.Empty() || (data.opacity == 0 && skip_transparent && !replaces_covered) ||
      !shader.Prepare()) {
    return;
  }
  const RasterArea<false> area{
      target, origin, visible, mask, cmd.blend_mode, cmd.dither, cmd.alpha_mask};
  VectorPaintRows paint{area, cmd, shader};
  RasterizeVector(
      cmd, visible, &paint, [](void* context, int left, int right, int y, const float* coverage) {
        static_cast<VectorPaintRows*>(context)->PaintRow(left, right, y, coverage);
      });
#if MCUI_RENDER_EFFECTS
  if (!skip_transparent) {
    paint.ClearZeroCoverage(visible.x, paint.next_y, visible.Right(), visible.Bottom());
  }
#endif
}
#endif

#if MCUI_RENDER_TTF
void SoftwareRasterizer::DrawTtfText(const Surface& target, Point origin, const Rect& clip,
                                     const DrawCmd& cmd, const IMaskSpanProvider* mask) {
  if (ttf_cache_ == nullptr || !ttf_cache_->Valid()) {
    return;
  }
  const auto& text = cmd.payload.ttf_text;
  if (text.font == nullptr || !text.font->Valid() ||
      (text.utf8 == nullptr && text.text_len != 0) || text.ellipsis_dots > 3) {
    return;
  }
  const Rect visible = clip.Intersect(cmd.clip);
#if MCUI_RENDER_EFFECTS
  const bool paint_zero_coverage = BlendsZeroCoverage(cmd.blend_mode);
#else
  constexpr bool paint_zero_coverage = false;
#endif
  detail::TtfGlyphRun run(*text.font, text.utf8, text.text_len, text.size_px_x4 * 0.25f,
                          text.origin, text.ellipsis_dots);
  const auto draw = [&](const auto& area) {
    int glyph_index, x, y;
    while (run.NextGlyph(glyph_index, x, y)) {
      const auto* slot =
          ttf_cache_->Find(text.font_id, text.font_version, glyph_index, text.size_px_x4);
      if (slot == nullptr || !slot->pinned || slot->width == 0 || slot->height == 0) {
        continue;
      }
      const int dst_x = x + slot->x_off;
      const int dst_y = y + slot->y_off;
      const auto* bitmap = ttf_cache_->SlotPixels(slot - ttf_cache_->slots_);
      area.VisitRows(dst_x, dst_y, dst_x + slot->width, dst_y + slot->height,
                     [&](auto* pixels, int first, int last, int y) {
                       const auto* row =
                           bitmap + (y - dst_y) * std::size_t{ttf_cache_->CellWidth()};
                       for (int x = first; x < last; ++x) {
                         const auto coverage = row[x - dst_x];
                         if (coverage != 0 || paint_zero_coverage) {
                           area.PutColor(pixels, x - first, x, y,
                                         WithCoverage(cmd.color, coverage));
                         }
                       }
                     });
    }
  };
  if (cmd.alpha_mask == nullptr && BytesPerPixel(target.format) == 2 &&
      cmd.blend_mode == BlendMode::kSrcOver && !cmd.dither) {
    draw(RasterArea<true>{target, origin, visible, mask});
  } else {
    draw(RasterArea<false>{target, origin, visible, mask, cmd.blend_mode, cmd.dither,
                           cmd.alpha_mask});
  }
}
#endif

void SoftwareRasterizer::FillRectRaw(const Surface& target, const Point& target_origin,
                                     const Rect& clip_screen, Color color,
                                     const IMaskSpanProvider* mask) {
  const bool rgb565 = BytesPerPixel(target.format) == 2;
  if (rgb565) {
    color.a = 255;
  }
  if (accelerator_ != nullptr) {
    if (!target.Valid()) {
      return;
    }
    const ClipEdges clip = ClipToTarget(clip_screen, target, target_origin);
    if (clip.Empty()) {
      return;
    }
    if (mask == nullptr && clip.FitsRect() &&
        accelerator_->TryFillRect(target, target_origin, clip.ToRect(), color, BlendMode::kSrc)) {
      return;
    }
    accelerator_->FinishSurface(target);
  }
  if (rgb565) {
    Fill(RasterArea<true>{target, target_origin, clip_screen, mask}, color);
  } else {
    Fill(RasterArea<false>{target, target_origin, clip_screen, mask, BlendMode::kSrc}, color);
  }
}

void SoftwareRasterizer::Draw(const Surface& target, const Point& target_origin,
                              const Rect& clip_screen, const DrawCmd& cmd,
                              const IMaskSpanProvider* mask) {
  const Rect bounds = cmd.alpha_mask == nullptr ? cmd.bounds : cmd.bounds.Intersect(cmd.clip);
  const Rect clip = clip_screen.Intersect(bounds);
  if (clip.Empty() || (cmd.alpha_mask != nullptr && !cmd.alpha_mask->Valid())) {
    return;
  }
  if (accelerator_ != nullptr) {
    if (!target.Valid()) {
      return;
    }
    const ClipEdges effective_clip = ClipToTarget(clip, target, target_origin);
    if (effective_clip.Empty() ||
        (cmd.type == CmdType::kFillRect && cmd.blend_mode == BlendMode::kSrcOver &&
         cmd.color.a == 0)) {
      return;
    }
    const bool skips_blit = (cmd.type == CmdType::kBlit && SkipsBlit(cmd)) ||
                            (cmd.type == CmdType::kBlitSurface && SkipsBlitSurface(cmd));
    if (skips_blit && (cmd.alpha_mask == nullptr || !ClearsZeroMask(cmd.blend_mode))) {
      return;
    }
    if (mask == nullptr && cmd.alpha_mask == nullptr && !cmd.dither && effective_clip.FitsRect() &&
        TryDrawAccelerated(*accelerator_, target, target_origin, effective_clip, cmd)) {
      return;
    }
    accelerator_->FinishSurface(target);
  }
  const RasterArea<false> area{
      target, target_origin, clip, mask, cmd.blend_mode, cmd.dither, cmd.alpha_mask};
  area.ClearZeroMask();
#if MCUI_RENDER_TTF
  if (cmd.type == CmdType::kTtfText) {
    DrawTtfText(target, target_origin, clip, cmd, mask);
    return;
  }
#endif
#if MCUI_RENDER_VECTOR
  if (cmd.type == CmdType::kFillPath || cmd.type == CmdType::kStrokePath) {
    DrawVector(target, target_origin, clip, cmd, mask);
    return;
  }
#endif
  const auto draw = [&]<bool Legacy>(const RasterArea<Legacy>& area) {
    switch (cmd.type) {
      case CmdType::kFillRect:
        Fill(area, cmd.color);
        break;
      case CmdType::kRoundRect:
        DrawRoundRect(area, cmd);
        break;
      case CmdType::kLine:
        DrawLine(area, cmd);
        break;
      case CmdType::kArc:
        DrawArc(area, cmd);
        break;
      case CmdType::kText: {
        const auto& text = cmd.payload.text;
        if (text.font == nullptr) {
          DrawText(area, cmd);
          break;
        }
        const BitmapFont& font = *text.font;
        const auto bpp = static_cast<uint8_t>(font.bpp);
        const char* bytes = text.is_external ? text.external.ptr : text.text;
        const std::size_t length = text.is_external
                                       ? text.external.len
                                       : std::min<std::size_t>(text.text_len, sizeof(text.text));
        const int baseline_y = text.origin.y + font.baseline;
        int pen_x = text.origin.x;
        for (std::size_t cursor = 0;
             cursor < length && pen_x + std::numeric_limits<int8_t>::min() < clip.Right();) {
          const auto placement =
              font.PlaceGlyph(DecodeUtf8Next(bytes, length, cursor), pen_x, baseline_y);
          if (placement.glyph == nullptr) {
            continue;
          }
          const Glyph& glyph = *placement.glyph;
          const uint8_t* bitmap = font.bitmap_data + glyph.bitmap_offset;
          area.VisitRows(placement.x, placement.y, placement.x + glyph.width,
                         placement.y + glyph.height, [&](auto* pixels, int first, int last, int y) {
                           const auto* row = bitmap + (y - placement.y) * placement.row_bytes;
                           for (int x = first; x < last; ++x) {
                             const int coverage = MaskCoverage(row, x - placement.x, bpp);
                             if (Legacy || coverage != 0) {
                               area.PutColor(pixels, x - first, x, y,
                                             WithCoverage(cmd.color, coverage));
                             }
                           }
                         });
        }
        break;
      }
      case CmdType::kBlit:
        DrawBlit(area, cmd);
        break;
      case CmdType::kAlphaMask:
        DrawAlphaMask(area, cmd);
        break;
      case CmdType::kBlitSurface:
        if constexpr (!Legacy) {
          DrawBlitSurface(area, cmd);
        }
        break;
#if MCUI_RENDER_TTF
      case CmdType::kTtfText:
        break;
#endif
#if MCUI_RENDER_VECTOR
      case CmdType::kFillPath:
      case CmdType::kStrokePath:
        break;
#endif
#if MCUI_RENDER_EFFECTS
      case CmdType::kCustomPass:
        break;
#endif
    }
  };
  if (cmd.alpha_mask == nullptr && BytesPerPixel(target.format) == 2 &&
      cmd.blend_mode == BlendMode::kSrcOver && !cmd.dither && cmd.type != CmdType::kBlitSurface) {
    draw(RasterArea<true>{target, target_origin, clip, mask});
  } else {
    draw(area);
  }
}

}
