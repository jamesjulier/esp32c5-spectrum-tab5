#include "mooncake_ui/core/focus.h"

#include <cstddef>

namespace mcui::core {
namespace {

bool IsFocusable(const HitEntry& entry, uint8_t min_z_layer) {
  return entry.enabled && entry.focusable && entry.z_layer >= min_z_layer;
}

}

WidgetId FocusManager::Focused() const { return focused_; }

bool FocusManager::SetFocus(WidgetId id, const HitRegistry& registry, uint8_t min_z_layer) {
  const HitEntry* entry = registry.FindById(id);
  if (entry == nullptr || !IsFocusable(*entry, min_z_layer)) {
    return false;
  }
  focused_ = id;
  return true;
}

void FocusManager::ClearFocus() { focused_ = kInvalidWidgetId; }

WidgetId FocusManager::Sync(const HitRegistry& registry, uint8_t min_z_layer) {
  if (!SetFocus(focused_, registry, min_z_layer)) {
    ClearFocus();
  }
  return focused_;
}

WidgetId FocusManager::MoveNext(const HitRegistry& registry, uint8_t min_z_layer) {
  return MoveBy(1, registry, min_z_layer);
}

WidgetId FocusManager::MovePrev(const HitRegistry& registry, uint8_t min_z_layer) {
  return MoveBy(-1, registry, min_z_layer);
}

WidgetId FocusManager::HandleNavigation(const InputEvent& event, const HitRegistry& registry,
                                        uint8_t min_z_layer) {
  if (event.type == InputEventType::kKeyDown) {
    switch (event.key) {
      case KeyCode::kRight:
      case KeyCode::kDown:
        return MoveNext(registry, min_z_layer);
      case KeyCode::kLeft:
      case KeyCode::kUp:
        return MovePrev(registry, min_z_layer);
      default:
        break;
    }
  }
  if (event.type == InputEventType::kEncoderDelta && event.encoder_delta != 0) {
    return MoveBy(event.encoder_delta, registry, min_z_layer);
  }
  return Sync(registry, min_z_layer);
}

WidgetId FocusManager::MoveBy(int steps, const HitRegistry& registry, uint8_t min_z_layer) {
  const HitEntry* entries = registry.Data();
  const std::size_t count = registry.Count();
  std::size_t focusable_count = 0;
  std::size_t current = count;
  for (std::size_t i = 0; i < count; ++i) {
    if (IsFocusable(entries[i], min_z_layer)) {
      if (entries[i].id == focused_) {
        current = focusable_count;
      }
      ++focusable_count;
    }
  }
  ClearFocus();
  if (focusable_count == 0) {
    return focused_;
  }

  std::size_t target = 0;
  if (steps > 0) {
    const std::size_t advance = static_cast<std::size_t>(steps) % focusable_count;
    target = current == count ? (static_cast<std::size_t>(steps) - 1) % focusable_count
                              : (current + advance) % focusable_count;
  } else {
    const std::size_t retreat = static_cast<std::size_t>(-steps) % focusable_count;
    const std::size_t from = current == count ? 0 : current;
    target = (from + focusable_count - retreat) % focusable_count;
  }

  for (std::size_t i = 0; i < count; ++i) {
    if (IsFocusable(entries[i], min_z_layer) && target-- == 0) {
      focused_ = entries[i].id;
      break;
    }
  }
  return focused_;
}

}
