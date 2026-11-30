#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/core/id.h"
#include "mooncake_ui/kit/theme.h"
#include "mooncake_ui/render/text_layout.h"
#include "mooncake_ui/render/types.h"

namespace mcui::kit {

enum class NumberFlowDirection : uint8_t {
  kAuto = 0,
  kUp = 1,
  kDown = 2,
};

struct NumberFlowDigitSlot {
  core::SpringState roll{};
  core::SpringState opacity{};
  uint32_t delay_remaining_ms = 0;
  float pending_target = 0.0f;
  int8_t roll_dir = 0;
  bool has_pending = false;
  bool present = false;
  bool exiting = false;

  bool IsActive() const {
    return present &&
           (has_pending || delay_remaining_ms > 0 || roll.active || opacity.active || exiting);
  }
};

struct NumberFlowState {
  static constexpr std::size_t kMaxIntDigits = 20;
  static constexpr std::size_t kMaxFracDigits = 6;

  NumberFlowDigitSlot int_slots[kMaxIntDigits]{};
  NumberFlowDigitSlot frac_slots[kMaxFracDigits]{};
  core::SpringState content_width{};
  double last_value = 0.0;
  uint8_t active_int_digits = 0;
  uint8_t active_frac_digits = 0;
  bool last_negative = false;
  bool last_valid = false;
  bool initialized = false;
  bool width_initialized = false;
  bool active = false;

  void SnapTo(double value, uint8_t precision = 0, uint8_t min_integer_digits = 1);
  bool IsActive() const {
    if (content_width.active) {
      return true;
    }
    for (std::size_t i = 0; i < kMaxIntDigits; ++i) {
      if (int_slots[i].IsActive()) {
        return true;
      }
    }
    for (std::size_t i = 0; i < kMaxFracDigits; ++i) {
      if (frac_slots[i].IsActive()) {
        return true;
      }
    }
    return false;
  }
};

struct NumberFlowProps {
  core::WidgetId id = core::kInvalidWidgetId;
  double value = 0.0;
  uint8_t precision = 0;
  uint8_t min_integer_digits = 1;
  bool show_plus_sign = false;
  bool thousands_separator = false;
  const char* prefix = nullptr;
  const char* suffix = nullptr;
  TextRole role = TextRole::kTitle;
  render::Color color_override{};
  bool use_color_override = false;
  render::TextAlign align = render::TextAlign::kLeft;
  NumberFlowDirection direction = NumberFlowDirection::kAuto;
  uint16_t stagger_ms = 25;
  core::SpringConfig spring{.stiffness = 220.0f, .damping = 24.0f, .rest_epsilon = 0.005f};
  NumberFlowState* state = nullptr;
  int16_t width = 0;
  int16_t height = 0;
  MotionMode motion = MotionMode::kInherit;
  bool roll_crossfade = true;
};

struct NumberFlowResult {
  render::Rect rect{};
  bool animating = false;
};

}
