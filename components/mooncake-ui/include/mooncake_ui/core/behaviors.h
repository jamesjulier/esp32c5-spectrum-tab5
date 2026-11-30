#pragma once

#include <cstdint>

#include "mooncake_ui/core/gesture.h"
#include "mooncake_ui/core/id.h"
#include "mooncake_ui/core/input.h"
#include "mooncake_ui/core/observable.h"
#include "mooncake_ui/core/state_store.h"
#include "mooncake_ui/render/types.h"

namespace mcui::core {

struct ClickableConfig {
  WidgetId id = kInvalidWidgetId;
  render::Rect bounds{};
  bool enabled = true;
  uint32_t hold_confirm_ms = 0;
};

struct ClickableResult {
  bool pressed = false;
  bool focused = false;
  float hold_progress = 0.0f;
  bool clicked = false;
  bool confirmed = false;
};

ClickableResult UpdateClickable(const ClickableConfig& config, WidgetStateSlot* slot,
                                const InputEvent* input, const GestureEvent* gesture,
                                uint32_t dt_ms, bool is_focused);

struct ToggleableResult {
  bool checked = false;
  bool pressed = false;
  bool focused = false;
  bool changed = false;
  float visual_position = 0.0f;
};

ToggleableResult UpdateToggleable(const ClickableConfig& config, WidgetStateSlot* slot,
                                  const Binding<bool>& value, const InputEvent* input,
                                  const GestureEvent* gesture, uint32_t dt_ms, bool is_focused);

enum class Axis : uint8_t {
  kHorizontal = 0,
  kVertical = 1,
};

struct RangeConfig {
  WidgetId id = kInvalidWidgetId;
  render::Rect bounds{};
  float min_value = 0.0f;
  float max_value = 100.0f;
  float step = 0.0f;
  Axis axis = Axis::kHorizontal;
  bool enabled = true;
  const render::Rect* hit_bounds = nullptr;
};

struct RangeResult {
  float value = 0.0f;
  float normalized = 0.0f;
  bool dragging = false;
  bool focused = false;
  bool changed = false;
  bool committed = false;
  bool cancelled = false;
};

RangeResult UpdateRange(const RangeConfig& config, WidgetStateSlot* slot,
                        const Binding<float>& value, const InputEvent* input,
                        const GestureEvent* gesture, bool is_focused);

}
