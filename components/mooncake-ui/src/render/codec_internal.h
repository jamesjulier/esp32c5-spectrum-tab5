#pragma once

#include <cstring>
#include <limits>

#include "mooncake_ui/render/codecs.h"
#include "pixel_encoding.h"

namespace mcui::render::detail {

constexpr bool IsCodecFormat(PixelFormat format) {
  return format == PixelFormat::kArgb8888 || format == PixelFormat::kRgb565 ||
         format == PixelFormat::kRgb565Swapped;
}

inline ByteRange BufferRange(const void* data, std::size_t size) {
  const auto base = reinterpret_cast<std::uintptr_t>(data);
  if (data == nullptr || size > std::numeric_limits<std::uintptr_t>::max() - base) {
    return {};
  }
  return {base, base + size};
}

inline bool MatchesTarget(const Surface& target, const ImageInfo& info, ByteRange source) {
  const auto bytes = target.ByteSpan();
  return !bytes.Empty() && IsCodecFormat(target.format) && target.width == info.width &&
         target.height == info.height && !bytes.Overlaps(source);
}

inline void EncodePixel(uint8_t* dest, PixelFormat format, Color color, int x, int y, bool dither) {
  if (format == PixelFormat::kArgb8888) {
    const uint32_t pixel = color.ToPremulArgb8888();
    std::memcpy(dest, &pixel, sizeof(pixel));
  } else {
    const uint16_t pixel = Quantize(color, format, x, y, dither);
    std::memcpy(dest, &pixel, sizeof(pixel));
  }
}

constexpr uint32_t ReadBig32(const uint8_t* bytes) {
  return (uint32_t{bytes[0]} << 24) | (uint32_t{bytes[1]} << 16) | (uint32_t{bytes[2]} << 8) |
         bytes[3];
}

}
