#include "mooncake_ui/core/state_store.h"

namespace mcui::core {

UiStateStore::UiStateStore(WidgetStateSlot* storage, std::size_t capacity)
    : storage_(storage), capacity_(storage == nullptr ? 0 : capacity) {
  Clear();
}

void UiStateStore::Clear() {
  for (std::size_t i = 0; i < capacity_; ++i) {
    storage_[i] = {};
  }
  count_ = 0;
}

void UiStateStore::BeginFrame(uint32_t frame_index) { current_frame_ = frame_index; }

void UiStateStore::PruneStale(uint32_t max_idle_frames) {
  for (std::size_t i = 0; i < capacity_; ++i) {
    auto& slot = storage_[i];
    if (slot.id != kInvalidWidgetId && current_frame_ - slot.last_frame > max_idle_frames) {
      slot = {};
      --count_;
    }
  }
}

WidgetStateSlot* UiStateStore::GetOrCreate(WidgetId id) {
  if (id == kInvalidWidgetId) {
    return nullptr;
  }

  WidgetStateSlot* unused = nullptr;
  for (std::size_t i = 0; i < capacity_; ++i) {
    auto& slot = storage_[i];
    if (slot.id == id) {
      slot.last_frame = current_frame_;
      return &slot;
    }
    if (unused == nullptr && slot.id == kInvalidWidgetId) {
      unused = &slot;
    }
  }
  if (unused != nullptr) {
    *unused = {.id = id, .last_frame = current_frame_};
    ++count_;
  }
  return unused;
}

WidgetStateSlot* UiStateStore::Find(WidgetId id) {
  return const_cast<WidgetStateSlot*>(static_cast<const UiStateStore&>(*this).Find(id));
}

const WidgetStateSlot* UiStateStore::Find(WidgetId id) const {
  if (id != kInvalidWidgetId) {
    for (std::size_t i = 0; i < capacity_; ++i) {
      if (storage_[i].id == id) {
        return &storage_[i];
      }
    }
  }
  return nullptr;
}

bool UiStateStore::StepAll(uint32_t dt_ms, const SpringConfig& spring_cfg,
                           const ScrollConfig& scroll_cfg) {
  bool changed = false;
  for (std::size_t i = 0; i < capacity_; ++i) {
    auto& slot = storage_[i];
    if (slot.id != kInvalidWidgetId) {
      changed |= slot.spring.Step(dt_ms, spring_cfg);
      changed |= slot.scroll.Step(dt_ms, scroll_cfg);
    }
  }
  return changed;
}

bool UiStateStore::HasActiveAnimations() const {
  for (std::size_t i = 0; i < capacity_; ++i) {
    const auto& slot = storage_[i];
    if (slot.id != kInvalidWidgetId && (slot.spring.active || slot.scroll.active)) {
      return true;
    }
  }
  return false;
}

std::size_t UiStateStore::Count() const { return count_; }

}
