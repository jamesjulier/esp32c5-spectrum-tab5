#include "mooncake_ui/kit/roller.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <new>

#include "kit_internal.h"
#include "mooncake_ui/kit/state_store.h"

namespace mcui::kit {
namespace {

using render::Rect;

constexpr KitStateOps kRollerOps{
    .type_tag = core::HashId("mcui::kit::RollerState"),
    .size = sizeof(RollerState),
    .alignment = alignof(RollerState),
    .construct = [](void* mem) { new (mem) RollerState{}; },
    .destroy = [](void* mem) { static_cast<RollerState*>(mem)->~RollerState(); },
    .is_active = [](const void* mem) { return static_cast<const RollerState*>(mem)->IsActive(); },
};

int Rows(const RollerProps& props) { return props.visible_rows <= 1 ? 1 : props.visible_rows | 1; }

int OptionCount(const RollerProps& props) {
  return static_cast<int>(std::min<std::size_t>(props.option_count, RollerState::kMaxOptions));
}

int16_t ItemHeight(const RollerProps& props, const Theme& theme) {
  if (props.item_height > 0) {
    return props.item_height;
  }
  const int natural_height = internal::TextHeight(TextRole::kBody, theme) + 12;
  return static_cast<int16_t>(std::clamp(natural_height, 28, 32767));
}

int WrapIndex(int64_t row, int count) { return static_cast<int>((row % count + count) % count); }

int SelectedIndex(int64_t row, int count, bool loop) {
  return loop ? WrapIndex(row, count) : static_cast<int>(std::clamp<int64_t>(row, 0, count - 1));
}

int64_t NearestRow(int index, double visual_row, int count, bool loop) {
  if (!loop) {
    return index;
  }
  return index + static_cast<int64_t>(std::floor((visual_row - index) / count + 0.5)) * count;
}

double CenterY(const Rect& rect) { return rect.y + rect.height * 0.5; }

int64_t RebaseRow(RollerState& state, int64_t row, int count, int16_t item_height) {
  if (row > count || row < -count) {
    const int64_t shift = (row >= 0 ? row / count : (row - count + 1) / count) * count;
    const double pixels = static_cast<double>(shift) * item_height;
    state.visual_offset -= pixels;
    state.drag_start_offset -= pixels;
    row -= shift;
  }
  return row;
}

void LockTarget(RollerState& state, int64_t row, int count, int16_t item_height, bool loop) {
  if (loop && (row < std::numeric_limits<int>::min() || row > std::numeric_limits<int>::max())) {
    row = RebaseRow(state, row, count, item_height);
  }
  state.target_row = static_cast<int>(row);
  state.active = state.snapping = state.has_target = true;
}

void CommitTarget(RollerState& state, RollerResult& result, const RollerProps& props, int64_t row,
                  int count, int16_t item_height, bool animate) {
  const int next = SelectedIndex(row, count, props.loop);
  if (next != result.selected) {
    if (props.selected.Set(next)) {
      result.selected = state.last_selected = next;
      result.changed = true;
    } else {
      row = NearestRow(result.selected, state.visual_offset / item_height, count, props.loop);
    }
  }
  if (animate) {
    LockTarget(state, row, count, item_height, props.loop);
  } else {
    state.SnapTo(result.selected, item_height);
  }
}

void DragTo(RollerState& state, int16_t y, int count, int16_t item_height, bool loop) {
  const double raw = state.drag_start_offset - (y - state.drag_start_y);
  const double end = static_cast<double>(count - 1) * item_height;
  if (loop) {
    const double period = end + item_height;
    state.visual_offset = std::fmod(raw, period);
    if (state.visual_offset < 0.0) {
      state.visual_offset += period;
    }
  } else {
    const double bounded = std::clamp(raw, 0.0, end);
    state.visual_offset =
        bounded + std::clamp((raw - bounded) * 0.35f, -static_cast<double>(item_height),
                             static_cast<double>(item_height));
  }
}

void UpdateGesture(RollerState& state, RollerResult& result, const RollerProps& props,
                   const core::GestureEvent& gesture, const Rect& rect, const Rect& hit_rect,
                   int count, int16_t item_height, bool animate) {
  switch (gesture.type) {
    case core::GestureType::kDragStart:
      if (!hit_rect.Contains({gesture.start_pos.x, gesture.start_pos.y, 1, 1}) ||
          std::abs(gesture.delta.y) < std::abs(gesture.delta.x)) {
        break;
      }
      state.dragging = state.active = true;
      state.snapping = state.has_target = false;
      state.velocity = 0.0f;
      state.drag_start_offset = state.visual_offset;
      state.drag_start_y = gesture.start_pos.y;
      DragTo(state, gesture.pos.y, count, item_height, props.loop);
      break;
    case core::GestureType::kDragMove:
      if (state.dragging) {
        DragTo(state, gesture.pos.y, count, item_height, props.loop);
      }
      break;
    case core::GestureType::kDragEnd:
      if (state.dragging) {
        state.dragging = false;
        if (animate) {
          state.velocity =
              gesture.elapsed_ms == 0
                  ? 0.0f
                  : std::clamp((gesture.start_pos.y - gesture.pos.y) * 1000.0f / gesture.elapsed_ms,
                               -2400.0f, 2400.0f);
        } else {
          const auto row = std::llround(state.visual_offset / item_height);
          const auto target = props.loop ? row : SelectedIndex(row, count, false);
          CommitTarget(state, result, props, target, count, item_height, false);
        }
      }
      break;
    case core::GestureType::kTap:
      if (!state.dragging && hit_rect.Contains({gesture.pos.x, gesture.pos.y, 1, 1})) {
        auto row = std::llround(state.visual_offset / item_height +
                                (gesture.pos.y - CenterY(rect)) / item_height);
        if (!props.loop) {
          row = SelectedIndex(row, count, false);
        }
        if ((state.active && !state.has_target) ||
            SelectedIndex(row, count, props.loop) != result.selected) {
          state.velocity = 0.0f;
          CommitTarget(state, result, props, row, count, item_height, animate);
        }
      }
      break;
    default:
      break;
  }
}

int StepFor(const core::InputEvent* event) {
  if (event == nullptr) {
    return 0;
  }
  if (event->type == core::InputEventType::kEncoderDelta) {
    return event->encoder_delta;
  }
  if (event->type == core::InputEventType::kKeyDown) {
    return (event->key == core::KeyCode::kDown) - (event->key == core::KeyCode::kUp);
  }
  return 0;
}

void UpdateStep(RollerState& state, RollerResult& result, const RollerProps& props, int step,
                int count, int16_t item_height, bool animate) {
  const int64_t base =
      state.has_target
          ? state.target_row
          : NearestRow(result.selected, state.visual_offset / item_height, count, props.loop);
  const int64_t raw_row = base + step;
  const auto row = props.loop ? RebaseRow(state, raw_row, count, item_height)
                              : SelectedIndex(raw_row, count, false);
  const int next = SelectedIndex(row, count, props.loop);
  state.velocity = 0.0f;
  if ((state.active && !state.has_target) || next != result.selected) {
    CommitTarget(state, result, props, row, count, item_height, animate);
  } else {
    state.target_row = static_cast<int>(row);
  }
}

void Advance(RollerState& state, RollerResult& result, const RollerProps& props, int count,
             int16_t item_height, uint32_t dt_ms) {
  if (dt_ms == 0 || !state.active || state.dragging) {
    return;
  }
  if (!state.has_target) {
    const double seconds = std::min(dt_ms, uint32_t{50}) * 0.001;
    state.velocity *= std::exp(-6.0f * static_cast<float>(seconds));
    state.visual_offset += state.velocity * seconds;
    const double end = static_cast<double>(count - 1) * item_height;
    const bool outside = !props.loop && (state.visual_offset < 0.0 || state.visual_offset > end);
    if (!outside && std::abs(state.velocity) > 40.0f) {
      return;
    }
    if (outside) {
      state.velocity *= 0.35f;
    }
    const auto row = std::llround(state.visual_offset / item_height);
    const auto target = props.loop ? row : SelectedIndex(row, count, false);
    CommitTarget(state, result, props, target, count, item_height, true);
  }

  const double target_px = static_cast<double>(state.target_row) * item_height;
  const double previous = state.visual_offset;
  core::SpringState spring{.value = static_cast<float>(previous - target_px),
                           .velocity = state.velocity,
                           .active = true};
  spring.Step(dt_ms, props.snap_spring);
  state.visual_offset = target_px + spring.value;
  state.velocity = spring.velocity;
  const double distance = std::abs(state.visual_offset - target_px);
  if ((distance < 0.25f && std::abs(state.velocity) < 2.0f) ||
      (state.visual_offset == previous && distance < 1.0f)) {
    state.SnapTo(SelectedIndex(state.target_row, count, props.loop), item_height);
  }
}

void DrawRoller(render::Canvas& canvas, core::WidgetId id, const Rect& rect,
                const RollerProps& props, const RollerResult& state, const Theme& theme,
                void* data) {
  const auto radius = static_cast<int16_t>(std::clamp<int>(theme.radius + 2, 0, 32767));
  internal::CountDropped(
      data, canvas.RoundRect(SubDrawId(id, 0), rect, radius, theme.surface, 1, theme.border));

  const int item_height = ItemHeight(props, theme);
  const int slot_height = std::max(1, item_height - 4);
  const double center = CenterY(rect);
  const Rect slot = {
      static_cast<int16_t>(rect.x + std::min(4, rect.width / 2)),
      static_cast<int16_t>(std::clamp<int>(std::lround(center - slot_height * 0.5), -32768, 32767)),
      static_cast<int16_t>(std::max(0, rect.width - 8)), static_cast<int16_t>(slot_height)};
  if (slot.Intersects(rect)) {
    const int border = internal::IsDarkTheme(theme) ? 0 : 1;
    internal::CountDropped(data, canvas.RoundRect(SubDrawId(id, 1), slot, theme.radius,
                                                  theme.surface_pressed, border, theme.border));
  }

  const int count = OptionCount(props);
  const auto base = static_cast<int64_t>(std::floor(state.visual_index));
  const int extent = Rows(props) / 2 + 1;
  const int text_height = internal::TextHeight(TextRole::kBody, theme);
  const int margin = std::min<int>(4, rect.width / 2);
  for (int relative = -extent; relative <= extent; ++relative) {
    const auto row = base + relative;
    if (!props.loop && (row < 0 || row >= count)) {
      continue;
    }
    const double delta = row - state.visual_index;
    const int y = std::lround(center + delta * item_height - text_height * 0.5);
    if (y < -32768 || y > 32767 || y >= int{rect.y} + rect.height || y + text_height <= rect.y) {
      continue;
    }
    const auto distance = static_cast<float>(std::abs(delta));
    auto color = !props.enabled     ? theme.disabled
                 : distance <= 1.0f ? internal::InterpolateColor(theme.text_primary,
                                                                 theme.text_secondary, distance)
                                    : theme.text_secondary;
    if (distance > 1.0f) {
      color =
          internal::ScaleAlpha(color, std::clamp(1.0f - (distance - 1.0f) * 0.45f, 0.35f, 1.0f));
    }
    const Rect text_box{static_cast<int16_t>(rect.x + margin), static_cast<int16_t>(y),
                        static_cast<int16_t>(rect.width - 2 * margin),
                        static_cast<int16_t>(text_height)};
    const Rect clip{text_box.x, rect.y, text_box.width, rect.height};
    const uint32_t slot_id = static_cast<uint32_t>(3 + relative + extent);
    internal::CountDropped(
        data, internal::DrawClippedText(canvas, SubDrawId(id, slot_id), text_box, clip,
                                        props.options[WrapIndex(row, count)], TextRole::kBody,
                                        color, theme, props.align));
  }
  if (state.focused) {
    internal::CountDropped(data,
                           internal::PaintFocus(canvas, SubDrawId(id, 2), rect, radius, theme));
  }
}

}

RollerState* KitStateStore::GetOrCreateRoller(core::WidgetId id) {
  return GetOrCreate<RollerState>(id, kRollerOps);
}

RollerState* KitStateStore::FindRoller(core::WidgetId id) {
  return Find<RollerState>(id, kRollerOps.type_tag);
}

const RollerState* KitStateStore::FindRoller(core::WidgetId id) const {
  return Find<RollerState>(id, kRollerOps.type_tag);
}

void RollerState::SnapTo(int index, int16_t item_height) {
  visual_offset = drag_start_offset = static_cast<double>(index) * item_height;
  velocity = 0.0f;
  drag_start_y = 0;
  last_item_height = item_height;
  last_selected = target_row = index;
  initialized = true;
  dragging = snapping = has_target = active = false;
}

RollerResult PageBuilder::Roller(const RollerProps& props) {
  if (props.option_count == 0 || props.options == nullptr) {
    return {};
  }
  const int count = OptionCount(props);
  const int16_t item_height = ItemHeight(props, theme_);
  const int height =
      props.height > 0 ? props.height : std::clamp(Rows(props) * item_height, 34, 32767);
  const auto layout = AllocateRect(props.width, height);
  const auto rect = layout.ToRect();
  const auto id = ResolveId(props.id);
  const auto route = PrepareInteraction(id, layout, props.enabled, false);
  if (measuring_) {
    return {};
  }
  RollerResult result{.selected = SelectedIndex(props.selected.Get(), count, props.loop),
                      .focused = route.focused};
  result.visual_index = result.selected;

  auto* state = props.state;
  if (state == nullptr && context_.kit_state != nullptr && id != core::kInvalidWidgetId) {
    state = context_.kit_state->GetOrCreateRoller(id);
    diagnostics_.dropped_slots += state == nullptr;
  }
  if (state != nullptr) {
    const bool animate = ResolveMotion(props.motion);
    if (!state->initialized || state->last_item_height != item_height ||
        state->last_option_count != count || state->last_loop != props.loop) {
      state->SnapTo(result.selected, item_height);
      state->last_option_count = count;
      state->last_loop = props.loop;
    }
    if (context_.z_layer < context_.min_z_layer || !props.enabled) {
      state->SnapTo(result.selected, item_height);
    } else {
      if (state->last_selected != result.selected) {
        state->dragging = false;
        state->velocity = 0.0f;
        state->last_selected = result.selected;
        if (animate) {
          LockTarget(
              *state,
              NearestRow(result.selected, state->visual_offset / item_height, count, props.loop),
              count, item_height, props.loop);
        } else {
          state->SnapTo(result.selected, item_height);
        }
      }
      if (state->dragging &&
          (route.hit_rect.Empty() || (scroll_ != nullptr && scroll_->consumes_pointer))) {
        state->SnapTo(result.selected, item_height);
      }
      if (route.gesture != nullptr && !route.hit_rect.Empty()) {
        UpdateGesture(*state, result, props, *route.gesture, rect, route.hit_rect, count,
                      item_height, animate);
      }
      if (route.focused && !state->dragging) {
        const int step = StepFor(route.input);
        if (step != 0) {
          UpdateStep(*state, result, props, step, count, item_height, animate);
        }
      }
      Advance(*state, result, props, count, item_height, context_.dt_ms);
    }
    result.dragging = state->dragging;
    result.visual_index = state->visual_offset / item_height;
  }

  if (IsVisible(rect)) {
    const auto custom = styles_.draw_roller;
    internal::Draw(context_, rect, custom ? custom : DrawRoller, id, rect, props, result, theme_,
                   custom ? styles_.user_data : &diagnostics_);
  }
  return result;
}

}
