#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/core/id.h"
#include "mooncake_ui/render/types.h"

namespace mcui::core {

struct HitEntry {
  WidgetId id = kInvalidWidgetId;
  render::Rect bounds{};
  uint8_t z_layer = 0;
  bool focusable = false;
  bool enabled = true;
};

class HitRegistry {
 public:
  HitRegistry() = default;
  HitRegistry(HitEntry* storage, std::size_t capacity);

  void Clear();
  bool Register(const HitEntry& entry);
  std::size_t Count() const;
  const HitEntry* Data() const;
  const HitEntry* FindById(WidgetId id) const;
  WidgetId HitTest(render::Point p, uint8_t min_z_layer = 0) const;

 private:
  HitEntry* storage_ = nullptr;
  std::size_t capacity_ = 0;
  std::size_t count_ = 0;
};

}
