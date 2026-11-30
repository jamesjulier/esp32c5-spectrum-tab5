#pragma once

#if MCUI_RENDER_EFFECTS

#include "pixel_encoding.h"

namespace mcui::render::detail {

template <bool OpaqueDestination = false>
inline Color BlendEffects(Color src, Color dst, BlendMode blend) {
  const auto mix = [&](const auto& channel, uint8_t alpha) -> Color {
    return {channel(src.r, dst.r), channel(src.g, dst.g), channel(src.b, dst.b), alpha};
  };
  const auto union_alpha = [&] {
    if constexpr (OpaqueDestination) {
      return uint8_t{255};
    }
    return static_cast<uint8_t>(src.a + dst.a - ScaleChannel(src.a, dst.a));
  };
  switch (blend) {
    case BlendMode::kAdd:
      return mix([](int s, int d) { return static_cast<uint8_t>(std::min(255, s + d)); },
                 OpaqueDestination ? 255 : std::min(255, src.a + dst.a));
    case BlendMode::kMultiply:
      return mix(
          [&](int s, int d) {
            int numerator = d * (s + 255 - src.a);
            if constexpr (!OpaqueDestination) {
              numerator += s * (255 - dst.a);
            }
            return Div255Round(std::min(numerator, 65025));
          },
          union_alpha());
    case BlendMode::kScreen:
      return mix([](int s, int d) { return static_cast<uint8_t>(s + d - ScaleChannel(s, d)); },
                 union_alpha());
    case BlendMode::kDstIn:
      return mix([&](int, int d) { return ScaleChannel(d, src.a); },
                 OpaqueDestination ? src.a : ScaleChannel(dst.a, src.a));
    case BlendMode::kSrcIn:
      if constexpr (OpaqueDestination) {
        return src;
      }
      return mix([&](int s, int) { return ScaleChannel(s, dst.a); }, ScaleChannel(src.a, dst.a));
    case BlendMode::kSrc:
    case BlendMode::kSrcOver:
      return src;
  }
  return {0, 0, 0, 0};
}

}

#endif
