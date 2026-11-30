#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>

#include "mooncake_ui/render/types.h"

namespace mcui::render {

struct ByteRange {
  std::uintptr_t begin = 0;
  std::uintptr_t end = 0;

  constexpr bool Empty() const { return begin >= end; }
  constexpr bool Overlaps(const ByteRange& other) const {
    return !Empty() && !other.Empty() && begin < other.end && other.begin < end;
  }
};

struct Surface;

struct SurfaceView {
  const void* data = nullptr;
  int16_t width = 0;
  int16_t height = 0;
  int32_t stride_bytes = 0;
  PixelFormat format = PixelFormat::kRgb565;

  static SurfaceView FromSurface(const Surface& surface);

  static SurfaceView FromRgb565(const uint16_t* pixels, int16_t width, int16_t height,
                                int16_t stride_px, PixelFormat format = PixelFormat::kRgb565) {
    if (format != PixelFormat::kRgb565 && format != PixelFormat::kRgb565Swapped) {
      return {};
    }
    return {pixels, width, height, int32_t{stride_px} * 2, format};
  }

  static SurfaceView FromArgb8888(const uint32_t* pixels, int16_t width, int16_t height,
                                  int16_t stride_px) {
    return {pixels, width, height, int32_t{stride_px} * 4, PixelFormat::kArgb8888};
  }

  static SurfaceView FromAlpha8(const uint8_t* pixels, int16_t width, int16_t height,
                                int16_t stride_px) {
    return {pixels, width, height, stride_px, PixelFormat::kAlpha8};
  }

  ByteRange ByteSpan() const {
    const uint8_t bpp = BytesPerPixel(format);
    if (data == nullptr || width <= 0 || height <= 0 || bpp == 0 ||
        stride_bytes < int32_t{width} * bpp || stride_bytes % bpp != 0) {
      return {};
    }
    const auto base = reinterpret_cast<std::uintptr_t>(data);
    const uint64_t size =
        static_cast<uint64_t>(height - 1) * stride_bytes + static_cast<uint64_t>(width) * bpp;
    if (base % bpp != 0 || size > std::numeric_limits<std::uintptr_t>::max() - base) {
      return {};
    }
    return {base, base + static_cast<std::uintptr_t>(size)};
  }

  bool Valid() const { return !ByteSpan().Empty(); }

  const uint8_t* RowBytes(int16_t y) const {
    return y >= 0 && y < height && Valid()
               ? static_cast<const uint8_t*>(data) + static_cast<std::size_t>(y) * stride_bytes
               : nullptr;
  }
};

struct AlphaMaskDesc {
  SurfaceView mask{};
  Point origin{};
  uint32_t version = 0;

  constexpr bool Valid() const {
    return mask.format == PixelFormat::kAlpha8 && mask.Valid();
  }
};

struct Surface {
  uint16_t* pixels = nullptr;
  int16_t width = 0;
  int16_t height = 0;
  int16_t stride_px = 0;
  PixelFormat format = PixelFormat::kRgb565;
  void* data = nullptr;
  int32_t stride_bytes = 0;

  static Surface FromBytes(void* data, int16_t width, int16_t height, int32_t stride_bytes,
                           PixelFormat format) {
    const bool rgb565 = BytesPerPixel(format) == 2;
    const int32_t stride = stride_bytes / 2;
    const auto stride_px = rgb565 && stride_bytes > 0 && stride_bytes % 2 == 0 &&
                                   stride <= std::numeric_limits<int16_t>::max()
                               ? static_cast<int16_t>(stride)
                               : int16_t{0};
    return {rgb565 ? static_cast<uint16_t*>(data) : nullptr,
            width,
            height,
            stride_px,
            format,
            data,
            stride_bytes};
  }

  static Surface FromArgb8888(uint32_t* pixels, int16_t width, int16_t height, int16_t stride_px) {
    return FromBytes(pixels, width, height, int32_t{stride_px} * 4, PixelFormat::kArgb8888);
  }

  static Surface FromAlpha8(uint8_t* pixels, int16_t width, int16_t height, int16_t stride_px) {
    return FromBytes(pixels, width, height, stride_px, PixelFormat::kAlpha8);
  }

  uint8_t* BytesData() const {
    return static_cast<uint8_t*>(data != nullptr ? data : static_cast<void*>(pixels));
  }

  constexpr int32_t EffectiveStrideBytes() const {
    return stride_bytes > 0 ? stride_bytes : int32_t{stride_px} * BytesPerPixel(format);
  }

  ByteRange ByteSpan() const { return SurfaceView::FromSurface(*this).ByteSpan(); }
  bool Valid() const { return !ByteSpan().Empty(); }

  uint8_t* RowBytes(int16_t y) const {
    return const_cast<uint8_t*>(SurfaceView::FromSurface(*this).RowBytes(y));
  }

  uint16_t* RowPtr(int16_t y) const {
    return BytesPerPixel(format) == 2 ? reinterpret_cast<uint16_t*>(RowBytes(y)) : nullptr;
  }

  uint32_t* RowArgb8888(int16_t y) const {
    return format == PixelFormat::kArgb8888 ? reinterpret_cast<uint32_t*>(RowBytes(y)) : nullptr;
  }

  uint8_t* RowAlpha8(int16_t y) const {
    return format == PixelFormat::kAlpha8 ? RowBytes(y) : nullptr;
  }

  Surface SubSurface(const Rect& rect) const {
    if (!Valid() || !Rect{0, 0, width, height}.Contains(rect)) {
      return {};
    }
    return FromBytes(RowBytes(rect.y) + rect.x * BytesPerPixel(format), rect.width, rect.height,
                     EffectiveStrideBytes(), format);
  }
};

inline SurfaceView SurfaceView::FromSurface(const Surface& surface) {
  return {surface.BytesData(), surface.width, surface.height, surface.EffectiveStrideBytes(),
          surface.format};
}
}
