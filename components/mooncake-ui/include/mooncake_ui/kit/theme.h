#pragma once

#include <cstdint>

#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/render/font.h"
#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"
#if MCUI_RENDER_TTF
#include "mooncake_ui/render/ttf.h"
#endif

namespace mcui::kit {

enum class MotionMode : uint8_t {
  kInherit = 0,
  kDisabled = 1,
  kEnabled = 2,
};

enum class TextRole : uint8_t {
  kTitle = 0,
  kBody = 1,
  kCaption = 2,
};

struct NineSliceSurface {
  render::SurfaceView surface{};
  render::Rect src_rect{};
  render::NineSliceInsets insets{};
  render::SampleMode sample = render::SampleMode::kBilinear;
  render::BlendMode blend = render::BlendMode::kSrcOver;
  uint8_t opacity = 255;
  uint32_t content_version = 0;
  bool dither = false;
};

struct Theme {
  render::Color bg = render::Color::FromHex(0x101010);
  render::Color surface = render::Color::FromHex(0x181818);
  render::Color surface_pressed = render::Color::FromHex(0x282828);
  render::Color accent = render::Color::FromHex(0xe8e8e8);
  render::Color accent_muted = render::Color::FromHex(0x303030);
  render::Color border = render::Color::FromHex(0x282828);
  render::Color focus_ring = render::Color::FromHex(0x787878);
  render::Color text_primary = render::Color::FromHex(0xe8e8e8);
  render::Color text_secondary = render::Color::FromHex(0x888888);
  render::Color disabled = render::Color::FromHex(0x505050);

  const render::BitmapFont* title_font = nullptr;
  const render::BitmapFont* body_font = nullptr;
  uint8_t title_scale = 2;
  uint8_t body_scale = 1;
  uint8_t caption_scale = 1;

  int16_t radius = 8;
  int16_t padding = 10;
  int16_t gap = 8;
  int16_t button_height = 34;
  int16_t slider_height = 28;
  int16_t switch_width = 42;
  int16_t switch_height = 24;
  int16_t progress_height = 6;
  int16_t divider_thickness = 1;

  render::Color on_accent = render::Color::FromHex(0x101010);
  const render::BitmapFont* caption_font = nullptr;
  bool animate_widgets = false;
  core::SpringConfig motion_spring{};
  const NineSliceSurface* card_background = nullptr;
#if MCUI_RENDER_TTF
  const render::TtfFont* title_ttf = nullptr;
  const render::TtfFont* body_ttf = nullptr;
  const render::TtfFont* caption_ttf = nullptr;
  float title_ttf_size = 20.0f;
  float body_ttf_size = 14.0f;
  float caption_ttf_size = 12.0f;
#endif
};

Theme DefaultDarkTheme();
Theme DefaultLightTheme();
}
