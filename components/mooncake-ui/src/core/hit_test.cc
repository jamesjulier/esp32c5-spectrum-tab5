#include "mooncake_ui/core/hit_test.h"

namespace mcui::core {

HitRegistry::HitRegistry(HitEntry* storage, std::size_t capacity)
    : storage_(storage), capacity_(storage == nullptr ? 0 : capacity) {}

void HitRegistry::Clear() { count_ = 0; }

bool HitRegistry::Register(const HitEntry& entry) {
  if (count_ == capacity_ || entry.id == kInvalidWidgetId ||
      (entry.bounds.Empty() && !entry.focusable) ||
      FindById(entry.id) != nullptr) {
    return false;
  }
  storage_[count_++] = entry;
  return true;
}

std::size_t HitRegistry::Count() const { return count_; }

const HitEntry* HitRegistry::Data() const { return storage_; }

const HitEntry* HitRegistry::FindById(WidgetId id) const {
  for (std::size_t i = 0; i < count_; ++i) {
    if (storage_[i].id == id) {
      return &storage_[i];
    }
  }
  return nullptr;
}

WidgetId HitRegistry::HitTest(render::Point p, uint8_t min_z_layer) const {
  const HitEntry* hit = nullptr;
  for (std::size_t i = 0; i < count_; ++i) {
    const HitEntry& entry = storage_[i];
    const render::Rect& bounds = entry.bounds;
    if (entry.enabled && !bounds.Empty() && entry.z_layer >= min_z_layer &&
        (hit == nullptr || entry.z_layer >= hit->z_layer) &&
        bounds.x <= p.x && p.x < bounds.Right() && bounds.y <= p.y && p.y < bounds.Bottom()) {
      hit = &entry;
    }
  }
  return hit == nullptr ? kInvalidWidgetId : hit->id;
}

}
