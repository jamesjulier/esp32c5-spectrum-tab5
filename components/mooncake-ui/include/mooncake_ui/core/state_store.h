#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/core/id.h"

namespace mcui::core {

enum class PressSource : uint8_t {
  kNone = 0,
  kPointer = 1,
  kKey = 2,
};

struct WidgetStateSlot {
  WidgetId id = kInvalidWidgetId;
  uint32_t last_frame = 0;
  SpringState spring{};
  ScrollState scroll{};
  bool pressed = false;
  bool hold_confirmed = false;
  uint32_t hold_elapsed_ms = 0;
  PressSource press_source = PressSource::kNone;
  bool spring_initialized = false;
};

class UiStateStore {
 public:
  UiStateStore() = default;
  UiStateStore(WidgetStateSlot* storage, std::size_t capacity);

  void Clear();
  void BeginFrame(uint32_t frame_index);
  void PruneStale(uint32_t max_idle_frames = 1);
  WidgetStateSlot* GetOrCreate(WidgetId id);
  WidgetStateSlot* Find(WidgetId id);
  const WidgetStateSlot* Find(WidgetId id) const;
  bool StepAll(uint32_t dt_ms, const SpringConfig& spring_cfg = {},
               const ScrollConfig& scroll_cfg = {});
  bool HasActiveAnimations() const;
  std::size_t Count() const;

 private:
  WidgetStateSlot* storage_ = nullptr;
  std::size_t capacity_ = 0;
  std::size_t count_ = 0;
  uint32_t current_frame_ = 0;
};

}
