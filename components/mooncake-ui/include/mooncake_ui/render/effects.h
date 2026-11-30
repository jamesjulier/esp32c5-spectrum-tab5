#pragma once

#if MCUI_RENDER_EFFECTS

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

namespace mcui::render {

struct EffectsScratch {
  void* data = nullptr;
  std::size_t size_bytes = 0;

  constexpr bool Valid() const { return data != nullptr && size_bytes > 0; }
};

struct ColorMatrix {
  float m[20] = {
      1, 0, 0, 0, 0,
      0, 1, 0, 0, 0,
      0, 0, 1, 0, 0,
      0, 0, 0, 1, 0,
  };

  static constexpr ColorMatrix Identity() { return {}; }
  static ColorMatrix BrightnessContrast(float brightness, float contrast);
  static ColorMatrix Saturation(float saturation);
};

struct PixelPassContext {
  SurfaceView input{};
  Rect input_rect{};
  Surface output{};
  Rect output_rect{};
  EffectsScratch scratch{};
  const void* user_data = nullptr;
  bool validate_only = false;
};

using PixelPassFn = RenderStatus (*)(const PixelPassContext& ctx);

struct StackBlurPassParams {
  uint16_t radius = 0;
  Color tint = Color::FromHex(0x000000, 0);
  uint8_t noise_amplitude = 0;
  uint32_t noise_seed = 0;
};

struct DropShadowParams {
  int16_t offset_x = 0;
  int16_t offset_y = 0;
  uint16_t blur_radius = 0;
  Color shadow_color = Color::FromHex(0x000000, 128);
  bool include_source = true;
};

std::size_t DropShadowScratchBytes(int16_t width, int16_t height, uint16_t blur_radius);
RenderStatus FilterDropShadow(const SurfaceView& src, const Surface& dst,
                              const DropShadowParams& params, EffectsScratch scratch);

std::size_t StackBlurScratchBytes(int16_t width, int16_t height, uint16_t radius,
                                  PixelFormat format);
RenderStatus FilterStackBlur(const Surface& surface, uint16_t radius, EffectsScratch scratch);
RenderStatus FilterColorMatrix(const Surface& surface, const ColorMatrix& matrix);
RenderStatus FilterNoiseOverlay(const Surface& surface, Point screen_origin, uint8_t amplitude,
                                uint32_t seed = 0);
RenderStatus EffectsPassStackBlur(const PixelPassContext& ctx);

}

#endif
