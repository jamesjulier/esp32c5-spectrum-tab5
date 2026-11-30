#pragma once

#include <cstdint>

#include "mooncake_ui/render/types.h"

namespace mcui::core {

enum class InputEventType : uint8_t {
  kPointerDown = 0,
  kPointerMove = 1,
  kPointerUp = 2,
  kKeyDown = 3,
  kKeyUp = 4,
  kEncoderDelta = 5,
  kEncoderClick = 6,
};

enum class KeyCode : uint16_t {
  kNone = 0,
  kUp = 1,
  kDown = 2,
  kLeft = 3,
  kRight = 4,
  kSelect = 5,
  kBack = 6,
  kMenu = 7,
  kUser0 = 100,
  kUser1 = 101,
  kUser2 = 102,
  kUser3 = 103,
};

struct InputEvent {
  InputEventType type = InputEventType::kPointerDown;
  uint32_t timestamp_ms = 0;
  render::Point pos{};
  KeyCode key = KeyCode::kNone;
  int16_t encoder_delta = 0;
};

}
