#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/core/input.h"
#include "mooncake_ui/render/types.h"

namespace mcui::core {

enum class GestureType : uint8_t {
  kNone = 0,
  kTap = 1,
  kLongPressProgress = 2,
  kLongPress = 3,
  kDragStart = 4,
  kDragMove = 5,
  kDragEnd = 6,
  kSwipe = 7,
  kEdgeSwipe = 8,
};

enum class SwipeDirection : uint8_t {
  kNone = 0,
  kLeft = 1,
  kRight = 2,
  kUp = 3,
  kDown = 4,
};

struct GestureConfig {
  int16_t drag_threshold_px = 8;
  uint32_t long_press_ms = 600;
  int16_t swipe_min_distance_px = 36;
  uint32_t swipe_max_duration_ms = 350;
  int16_t edge_margin_px = 20;
};

struct GestureEvent {
  GestureType type = GestureType::kNone;
  render::Point start_pos{};
  render::Point pos{};
  render::Point delta{};
  SwipeDirection direction = SwipeDirection::kNone;
  float progress = 0.0f;
  uint32_t elapsed_ms = 0;
};

class GestureRecognizer {
 public:
  explicit GestureRecognizer(render::Size viewport, GestureConfig config = {});

  void Reset();
  std::size_t ProcessPointer(const InputEvent& event, GestureEvent* out_events,
                             std::size_t max_out);
  std::size_t Tick(uint32_t now_ms, GestureEvent* out_events, std::size_t max_out);
  bool IsPointerDown() const;
  bool IsDragging() const;

 private:
  uint32_t Elapsed(uint32_t now_ms) const;
  bool StartsAtEdge(SwipeDirection direction) const;

  render::Size viewport_;
  GestureConfig config_;
  render::Point start_pos_{};
  render::Point last_pos_{};
  uint32_t down_time_ms_ = 0;
  bool pointer_down_ = false;
  bool dragging_ = false;
  bool long_press_fired_ = false;
};

}
