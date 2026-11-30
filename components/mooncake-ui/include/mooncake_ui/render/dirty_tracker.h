#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/display_list.h"
#include "mooncake_ui/render/types.h"

namespace mcui::render {

struct DirtyConfig {
  uint8_t max_rects = 8;
  uint8_t full_frame_threshold_percent = 65;
  uint32_t merge_overhead_px = 1024;
};

struct DirtyResult {
  static constexpr std::size_t kMaxCapacity = 16;
  Rect rects[kMaxCapacity]{};
  std::size_t count = 0;
  Rect union_rect{};
  bool full_frame = false;
};

class DirtyTracker {
 public:
  explicit DirtyTracker(DirtyConfig config = {});

  void Invalidate(const Rect& rect);
  void InvalidateAll();
  DirtyResult Compute(const DisplayList& prev, const DisplayList& curr, const DisplayCaps& caps);

 private:
  DirtyConfig config_;
  std::array<Rect, DirtyResult::kMaxCapacity + 1> manual_{};
  std::size_t manual_count_ = 0;
  bool invalidate_all_ = false;
};

}
