#include "mooncake_ui/kit/theme.h"

namespace mcui::kit {

Theme DefaultDarkTheme() { return {}; }

Theme DefaultLightTheme() {
  using render::Color;
  return {
      .bg = Color::FromHex(0xf0f0f0),
      .surface = Color::FromHex(0xf8f8f8),
      .surface_pressed = Color::FromHex(0xe8e8e8),
      .accent = Color::FromHex(0x202020),
      .accent_muted = Color::FromHex(0xe0e0e0),
      .border = Color::FromHex(0xe0e0e0),
      .focus_ring = Color::FromHex(0x888888),
      .text_primary = Color::FromHex(0x181818),
      .text_secondary = Color::FromHex(0x686868),
      .disabled = Color::FromHex(0xb0b0b0),
      .on_accent = Color::FromHex(0xf8f8f8),
  };
}
}
