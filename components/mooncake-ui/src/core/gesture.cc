#include "mooncake_ui/core/gesture.h"

#include <algorithm>
#include <cstdlib>
#include <limits>

namespace mcui::core {
namespace {

render::Point Delta(int dx, int dy) {
  constexpr int kMin = std::numeric_limits<int16_t>::min();
  constexpr int kMax = std::numeric_limits<int16_t>::max();
  return {static_cast<int16_t>(std::clamp(dx, kMin, kMax)),
          static_cast<int16_t>(std::clamp(dy, kMin, kMax))};
}

SwipeDirection Direction(int dx, int dy) {
  if (std::abs(dx) >= std::abs(dy)) {
    return dx < 0 ? SwipeDirection::kLeft : SwipeDirection::kRight;
  }
  return dy < 0 ? SwipeDirection::kUp : SwipeDirection::kDown;
}

}

GestureRecognizer::GestureRecognizer(render::Size viewport, GestureConfig config)
    : viewport_(viewport), config_(config) {}

void GestureRecognizer::Reset() {
  pointer_down_ = false;
  dragging_ = false;
  long_press_fired_ = false;
}

uint32_t GestureRecognizer::Elapsed(uint32_t now_ms) const {
  const auto diff = static_cast<int32_t>(now_ms - down_time_ms_);
  return diff < 0 ? 0u : static_cast<uint32_t>(diff);
}

bool GestureRecognizer::StartsAtEdge(SwipeDirection direction) const {
  switch (direction) {
    case SwipeDirection::kDown:
      return start_pos_.y < config_.edge_margin_px;
    case SwipeDirection::kUp:
      return start_pos_.y >= viewport_.height - config_.edge_margin_px;
    case SwipeDirection::kRight:
      return start_pos_.x < config_.edge_margin_px;
    case SwipeDirection::kLeft:
      return start_pos_.x >= viewport_.width - config_.edge_margin_px;
    case SwipeDirection::kNone:
      return false;
  }
  return false;
}

std::size_t GestureRecognizer::ProcessPointer(const InputEvent& event, GestureEvent* out_events,
                                              std::size_t max_out) {
  if (event.type == InputEventType::kPointerDown) {
    Reset();
    pointer_down_ = true;
    start_pos_ = last_pos_ = event.pos;
    down_time_ms_ = event.timestamp_ms;
    return 0;
  }
  if (!pointer_down_ ||
      (event.type != InputEventType::kPointerMove && event.type != InputEventType::kPointerUp)) {
    return 0;
  }

  std::size_t count = 0;
  const uint32_t elapsed = Elapsed(event.timestamp_ms);
  const auto emit = [&](GestureType type, render::Point delta = {},
                        SwipeDirection direction = SwipeDirection::kNone) {
    if (out_events != nullptr && count < max_out) {
      out_events[count++] = {type, start_pos_, event.pos, delta, direction, 0.0f, elapsed};
    }
  };
  const int dx = event.pos.x - start_pos_.x;
  const int dy = event.pos.y - start_pos_.y;
  const int distance = std::max(std::abs(dx), std::abs(dy));
  const render::Point movement = Delta(event.pos.x - last_pos_.x, event.pos.y - last_pos_.y);

  if (event.type == InputEventType::kPointerMove) {
    if (!dragging_ && !long_press_fired_ && distance >= config_.drag_threshold_px) {
      dragging_ = true;
      emit(GestureType::kDragStart, Delta(dx, dy));
    }
    if (dragging_) {
      emit(GestureType::kDragMove, movement);
    }
    last_pos_ = event.pos;
    return count;
  }

  if (dragging_) {
    emit(GestureType::kDragEnd, movement);
    if (distance >= config_.swipe_min_distance_px && elapsed <= config_.swipe_max_duration_ms) {
      const SwipeDirection direction = Direction(dx, dy);
      emit(StartsAtEdge(direction) ? GestureType::kEdgeSwipe : GestureType::kSwipe, Delta(dx, dy),
           direction);
    }
  } else if (!long_press_fired_) {
    emit(GestureType::kTap);
  }
  Reset();
  return count;
}

std::size_t GestureRecognizer::Tick(uint32_t now_ms, GestureEvent* out_events,
                                    std::size_t max_out) {
  if (!pointer_down_ || dragging_ || long_press_fired_ || config_.long_press_ms == 0) {
    return 0;
  }
  const uint32_t elapsed = Elapsed(now_ms);
  const float progress = std::min(1.0f, static_cast<float>(elapsed) / config_.long_press_ms);
  long_press_fired_ = elapsed >= config_.long_press_ms;

  if (out_events == nullptr || max_out == 0) {
    return 0;
  }
  const GestureType first_type = long_press_fired_ && max_out == 1
                                     ? GestureType::kLongPress
                                     : GestureType::kLongPressProgress;
  out_events[0] = {.type = first_type,
                   .start_pos = start_pos_,
                   .pos = last_pos_,
                   .progress = progress,
                   .elapsed_ms = elapsed};
  if (long_press_fired_ && max_out > 1) {
    out_events[1] = out_events[0];
    out_events[1].type = GestureType::kLongPress;
    return 2;
  }
  return 1;
}

bool GestureRecognizer::IsPointerDown() const { return pointer_down_; }

bool GestureRecognizer::IsDragging() const { return dragging_; }

}
