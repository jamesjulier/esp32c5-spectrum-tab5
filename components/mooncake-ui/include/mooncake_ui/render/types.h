#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>

namespace mcui::render {

enum class PixelFormat : uint8_t {
  kRgb565 = 0,
  kRgb565Swapped = 1,
  kArgb8888 = 2,
  kAlpha8 = 3,
};

constexpr uint8_t BytesPerPixel(PixelFormat format) {
  switch (format) {
    case PixelFormat::kRgb565:
    case PixelFormat::kRgb565Swapped:
      return 2;
    case PixelFormat::kArgb8888:
      return 4;
    case PixelFormat::kAlpha8:
      return 1;
  }
  return 0;
}

enum class BlendMode : uint8_t {
  kSrcOver = 0,
  kSrc = 1,
#if MCUI_RENDER_EFFECTS
  kAdd = 2,
  kMultiply = 3,
  kScreen = 4,
  kDstIn = 5,
  kSrcIn = 6,
#endif
};

enum class SampleMode : uint8_t {
  kNearest = 0,
  kBilinear = 1,
};

enum class EdgeMode : uint8_t {
  kTransparent = 0,
  kClamp = 1,
};

struct NineSliceInsets {
  int16_t left = 0;
  int16_t top = 0;
  int16_t right = 0;
  int16_t bottom = 0;
};

enum class QualityHint : uint8_t {
  kSmooth = 0,
  kFast = 1,
};

enum class RenderStatus : uint8_t {
  kOk = 0,
  kIdle = 1,
  kInvalidConfig = 2,
  kScratchExhausted = 3,
};

struct Point {
  int16_t x = 0;
  int16_t y = 0;
};

struct Size {
  int16_t width = 0;
  int16_t height = 0;
};

struct Rect {
  int16_t x = 0;
  int16_t y = 0;
  int16_t width = 0;
  int16_t height = 0;

  constexpr bool Empty() const { return width <= 0 || height <= 0; }
  constexpr int16_t Right() const { return Narrow(static_cast<int>(x) + width); }
  constexpr int16_t Bottom() const { return Narrow(static_cast<int>(y) + height); }
  constexpr int32_t Area() const { return Empty() ? 0 : static_cast<int32_t>(width) * height; }

  constexpr bool Intersects(const Rect& other) const {
    return !Empty() && !other.Empty() && x < other.EndX() && other.x < EndX() && y < other.EndY() &&
           other.y < EndY();
  }

  constexpr bool TouchesOrIntersects(const Rect& other) const {
    return !Empty() && !other.Empty() && x <= other.EndX() && other.x <= EndX() &&
           y <= other.EndY() && other.y <= EndY();
  }

  constexpr bool Contains(const Rect& other) const {
    return !Empty() && !other.Empty() && x <= other.x && y <= other.y && EndX() >= other.EndX() &&
           EndY() >= other.EndY();
  }

  constexpr Rect Intersect(const Rect& other) const {
    if (!Intersects(other)) {
      return {};
    }
    return FromEdges(std::max(x, other.x), std::max(y, other.y), std::min(EndX(), other.EndX()),
                     std::min(EndY(), other.EndY()));
  }

  constexpr Rect Union(const Rect& other) const {
    if (Empty()) {
      return other.Empty() ? Rect{} : other;
    }
    if (other.Empty()) {
      return *this;
    }
    return FromEdges(std::min(x, other.x), std::min(y, other.y), std::max(EndX(), other.EndX()),
                     std::max(EndY(), other.EndY()));
  }

  constexpr Rect AlignTo(uint8_t align_x, uint8_t align_y, const Rect& bounds) const {
    if (Empty() || bounds.Empty()) {
      return {};
    }
    const int step_x = align_x == 0 ? 1 : align_x;
    const int step_y = align_y == 0 ? 1 : align_y;
    return FromEdges(std::max<int>(FloorTo(x, step_x), bounds.x),
                     std::max<int>(FloorTo(y, step_y), bounds.y),
                     std::min(CeilTo(EndX(), step_x), bounds.EndX()),
                     std::min(CeilTo(EndY(), step_y), bounds.EndY()));
  }

 private:
  constexpr int EndX() const { return static_cast<int>(x) + width; }
  constexpr int EndY() const { return static_cast<int>(y) + height; }

  static constexpr int16_t Narrow(int value) {
    return static_cast<int16_t>(std::clamp<int>(value, std::numeric_limits<int16_t>::min(),
                                                std::numeric_limits<int16_t>::max()));
  }

  static constexpr Rect FromEdges(int left, int top, int right, int bottom) {
    return left >= right || top >= bottom
               ? Rect{}
               : Rect{Narrow(left), Narrow(top), Narrow(right - left), Narrow(bottom - top)};
  }

  static constexpr int FloorTo(int value, int step) {
    const int remainder = value % step;
    return value - remainder - (remainder < 0 ? step : 0);
  }

  static constexpr int CeilTo(int value, int step) { return -FloorTo(-value, step); }
};

struct Color {
  uint8_t r = 0;
  uint8_t g = 0;
  uint8_t b = 0;
  uint8_t a = 255;

  constexpr uint16_t ToRgb565() const {
    return static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
  }

  constexpr uint16_t ToRgb565Swapped() const {
    const uint16_t value = ToRgb565();
    return static_cast<uint16_t>((value << 8) | (value >> 8));
  }

  constexpr uint32_t ToPremulArgb8888() const {
    const uint32_t pr = (r * a + 127) / 255;
    const uint32_t pg = (g * a + 127) / 255;
    const uint32_t pb = (b * a + 127) / 255;
    return (static_cast<uint32_t>(a) << 24) | (pr << 16) | (pg << 8) | pb;
  }

  static constexpr Color FromPremulArgb8888(uint32_t premul) {
    const uint32_t alpha = premul >> 24;
    if (alpha == 0) {
      return {0, 0, 0, 0};
    }
    const auto decode = [alpha](uint32_t component) {
      return static_cast<uint8_t>(
          std::min<uint32_t>(255, ((component & 255u) * 255u + alpha / 2) / alpha));
    };
    return {decode(premul >> 16), decode(premul >> 8), decode(premul), static_cast<uint8_t>(alpha)};
  }

  static constexpr Color FromRgb(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return {r, g, b, a};
  }

  static constexpr Color FromHex(uint32_t rgb, uint8_t a = 255) {
    return {static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8),
            static_cast<uint8_t>(rgb), a};
  }

  static constexpr Color Lerp(Color from, Color to, float t) {
    const float clamped = !(t > 0.0f) ? 0.0f : (t >= 1.0f ? 1.0f : t);
    const auto mix = [clamped](uint8_t a, uint8_t b) {
      const float value = static_cast<float>(a) + (static_cast<float>(b) - a) * clamped;
      return static_cast<uint8_t>(value + 0.5f);
    };
    return {mix(from.r, to.r), mix(from.g, to.g), mix(from.b, to.b), mix(from.a, to.a)};
  }
};

struct Span {
  int16_t x_min = 0;
  int16_t x_max = 0;

  constexpr bool Empty() const { return x_min >= x_max; }
};

class IMaskSpanProvider {
 public:
  virtual ~IMaskSpanProvider() = default;
  virtual Span RowSpan(int16_t y) const = 0;
};

struct DisplayCaps {
  int16_t width = 0;
  int16_t height = 0;
  uint8_t align_x = 1;
  uint8_t align_y = 1;
  PixelFormat format = PixelFormat::kRgb565;
  const IMaskSpanProvider* mask = nullptr;
};

}
