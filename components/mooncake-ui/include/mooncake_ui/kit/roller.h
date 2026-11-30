#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/core/id.h"
#include "mooncake_ui/core/observable.h"
#include "mooncake_ui/kit/theme.h"
#include "mooncake_ui/render/text_layout.h"
#include "mooncake_ui/render/types.h"

namespace mcui::kit {

struct RollerState {
  static constexpr int kMaxOptions = 100000;

  double visual_offset = 0.0;
  float velocity = 0.0f;
  double drag_start_offset = 0.0;
  int16_t drag_start_y = 0;
  int16_t last_item_height = 0;
  int last_option_count = 0;
  int last_selected = 0;
  int target_row = 0;
  bool last_loop = false;
  bool initialized = false;
  bool dragging = false;
  bool snapping = false;
  bool has_target = false;
  bool active = false;

  void SnapTo(int index, int16_t item_height);
  bool IsActive() const { return active || dragging || snapping; }
};

struct RollerProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* const* options = nullptr;
  std::size_t option_count = 0;
  core::Binding<int> selected{};
  RollerState* state = nullptr;
  int16_t visible_rows = 3;
  int16_t item_height = 0;
  bool loop = false;
  bool enabled = true;
  render::TextAlign align = render::TextAlign::kCenter;
  int16_t width = 0;
  int16_t height = 0;
  MotionMode motion = MotionMode::kInherit;
  core::SpringConfig snap_spring{.stiffness = 220.0f, .damping = 24.0f, .rest_epsilon = 0.01f};
};

struct RollerResult {
  int selected = 0;
  bool changed = false;
  bool dragging = false;
  bool focused = false;
  double visual_index = 0.0;
};

}
