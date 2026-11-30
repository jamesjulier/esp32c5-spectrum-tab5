#include "mooncake_ui/core/behaviors.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mcui::core {
namespace {

bool ContainsPoint(const render::Rect& bounds, render::Point pos) {
  return bounds.x <= pos.x && pos.x < bounds.Right() && bounds.y <= pos.y &&
         pos.y < bounds.Bottom();
}

void SetPressSource(WidgetStateSlot* slot, PressSource source) {
  const bool pressed = source != PressSource::kNone;
  if (slot != nullptr && (!pressed || !slot->pressed || slot->press_source != source)) {
    slot->pressed = pressed;
    slot->press_source = source;
    slot->hold_confirmed = false;
    slot->hold_elapsed_ms = 0;
  }
}

template <typename T>
bool WriteAndRead(const Binding<T>& binding, T next, T& value) {
  if (!binding.Set(next)) {
    return false;
  }
  const T previous = value;
  value = binding.Get();
  return value != previous;
}

int RangeSteps(const InputEvent& input, Axis axis) {
  if (input.type == InputEventType::kEncoderDelta) {
    return input.encoder_delta;
  }
  if (input.type != InputEventType::kKeyDown) {
    return 0;
  }
  const bool horizontal = axis == Axis::kHorizontal;
  if (input.key == (horizontal ? KeyCode::kRight : KeyCode::kDown)) {
    return 1;
  }
  if (input.key == (horizontal ? KeyCode::kLeft : KeyCode::kUp)) {
    return -1;
  }
  return 0;
}

bool UpdateRangePointer(const RangeConfig& config, const InputEvent* input,
                        const GestureEvent* gesture, render::Point& pos, bool& dragging) {
  const render::Rect& hit = config.hit_bounds != nullptr ? *config.hit_bounds : config.bounds;
  if (gesture != nullptr) {
    if (gesture->type == GestureType::kDragStart && ContainsPoint(hit, gesture->start_pos)) {
      dragging = true;
      pos = gesture->pos;
      return true;
    }
    if (gesture->type == GestureType::kDragMove && dragging) {
      pos = gesture->pos;
      return true;
    }
  }
  if (input == nullptr) {
    return false;
  }
  if (input->type == InputEventType::kPointerDown) {
    dragging = ContainsPoint(hit, input->pos);
  }
  if (dragging &&
      (input->type == InputEventType::kPointerDown ||
       input->type == InputEventType::kPointerMove) &&
      ContainsPoint(config.bounds, input->pos)) {
    pos = input->pos;
    return true;
  }
  return false;
}

}

ClickableResult UpdateClickable(const ClickableConfig& config, WidgetStateSlot* slot,
                                const InputEvent* input, const GestureEvent* gesture,
                                uint32_t dt_ms, bool is_focused) {
  if (!config.enabled) {
    SetPressSource(slot, PressSource::kNone);
    return {};
  }

  const bool hold = config.hold_confirm_ms != 0;
  ClickableResult result{.focused = is_focused};
  const bool select_released =
      input != nullptr && input->type == InputEventType::kKeyUp && input->key == KeyCode::kSelect;
  if (slot != nullptr && slot->press_source == PressSource::kKey &&
      (!is_focused || select_released)) {
    SetPressSource(slot, PressSource::kNone);
  }
  if (input != nullptr) {
    const bool select = is_focused && input->key == KeyCode::kSelect;
    switch (input->type) {
      case InputEventType::kPointerDown:
        if (ContainsPoint(config.bounds, input->pos)) {
          SetPressSource(slot, PressSource::kPointer);
        } else if (slot != nullptr && slot->press_source == PressSource::kPointer) {
          SetPressSource(slot, PressSource::kNone);
        }
        break;
      case InputEventType::kPointerUp:
        if (slot != nullptr && slot->press_source == PressSource::kPointer) {
          result.clicked = !hold && slot->pressed && ContainsPoint(config.bounds, input->pos);
          SetPressSource(slot, PressSource::kNone);
        }
        break;
      case InputEventType::kKeyDown:
        if (select) {
          if (hold) {
            SetPressSource(slot, PressSource::kKey);
          } else {
            result.clicked = true;
          }
        }
        break;
      case InputEventType::kEncoderClick:
        result.clicked = !hold && is_focused;
        break;
      default:
        break;
    }
  }
  if (!hold && gesture != nullptr && gesture->type == GestureType::kTap &&
      ContainsPoint(config.bounds, gesture->pos)) {
    result.clicked = true;
  }

  result.pressed = slot != nullptr && slot->pressed;
  if (hold && result.pressed) {
    slot->hold_elapsed_ms +=
        std::min(dt_ms, std::numeric_limits<uint32_t>::max() - slot->hold_elapsed_ms);
    const bool complete = slot->hold_elapsed_ms >= config.hold_confirm_ms;
    result.hold_progress =
        complete ? 1.0f : static_cast<float>(slot->hold_elapsed_ms) / config.hold_confirm_ms;
    result.confirmed = complete && !slot->hold_confirmed;
    slot->hold_confirmed |= complete;
  }
  return result;
}

ToggleableResult UpdateToggleable(const ClickableConfig& config, WidgetStateSlot* slot,
                                  const Binding<bool>& value, const InputEvent* input,
                                  const GestureEvent* gesture, uint32_t dt_ms, bool is_focused) {
  const auto click = UpdateClickable(config, slot, input, gesture, dt_ms, is_focused);
  ToggleableResult result{
      .checked = value.Get(), .pressed = click.pressed, .focused = click.focused};
  if (click.clicked || click.confirmed) {
    result.changed = WriteAndRead(value, !result.checked, result.checked);
  }
  result.visual_position = result.checked ? 1.0f : 0.0f;
  return result;
}

RangeResult UpdateRange(const RangeConfig& config, WidgetStateSlot* slot,
                        const Binding<float>& value, const InputEvent* input,
                        const GestureEvent* gesture, bool is_focused) {
  const bool was_dragging = slot != nullptr && slot->pressed;
  RangeResult result{.value = value.Get(), .focused = is_focused};
  const double span = static_cast<double>(config.max_value) - config.min_value;
  if (!std::isfinite(span) || span <= 0 || !config.enabled) {
    SetPressSource(slot, PressSource::kNone);
    result.cancelled = was_dragging;
  } else {
    const bool released = (input != nullptr && input->type == InputEventType::kPointerUp) ||
                          (gesture != nullptr && gesture->type == GestureType::kDragEnd);
    result.dragging = was_dragging && !released;
    render::Point pos;
    const bool pointer =
        !released && UpdateRangePointer(config, input, gesture, pos, result.dragging);
    result.committed = was_dragging && released;
    result.cancelled = was_dragging && !released && !result.dragging;
    SetPressSource(slot, result.dragging ? PressSource::kPointer : PressSource::kNone);

    const int steps = is_focused && input != nullptr ? RangeSteps(*input, config.axis) : 0;
    const double step = std::isfinite(config.step) && config.step > 0 ? config.step : 0.0;
    if (pointer || steps != 0) {
      double next = std::isfinite(result.value) ? result.value : config.min_value;
      if (pointer) {
        const bool horizontal = config.axis == Axis::kHorizontal;
        const int extent = horizontal ? config.bounds.width : config.bounds.height;
        const int along = horizontal ? pos.x - config.bounds.x : pos.y - config.bounds.y;
        next = config.min_value + span * along / std::max(1, extent - 1);
      } else {
        next += steps * (step > 0 ? step : span / 20.0);
      }
      if (step > 0) {
        next = config.min_value + std::round((next - config.min_value) / step) * step;
      }
      const float bounded = static_cast<float>(std::clamp(
          next, static_cast<double>(config.min_value), static_cast<double>(config.max_value)));
      result.changed = WriteAndRead(value, bounded, result.value);
    }
  }
  if (std::isfinite(span) && span > 0 && std::isfinite(result.value)) {
    const double normalized = (static_cast<double>(result.value) - config.min_value) / span;
    result.normalized = static_cast<float>(std::clamp(normalized, 0.0, 1.0));
  }
  return result;
}

}
