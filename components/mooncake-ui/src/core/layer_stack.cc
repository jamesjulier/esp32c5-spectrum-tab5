#include "mooncake_ui/core/layer_stack.h"

namespace mcui::core {
namespace {

const LayerEntry* FindLayerByZ(const LayerStack& layers, uint8_t z_layer) {
  const LayerEntry* entries = layers.Data();
  for (std::size_t i = 0; i < layers.Count(); ++i) {
    if (entries[i].z_layer == z_layer) {
      return &entries[i];
    }
  }
  return nullptr;
}

void RestoreFocus(const LayerStack& layers, const LayerEntry& removed, FocusManager& focus,
                  const HitRegistry* registry) {
  if (registry != nullptr) {
    const HitEntry* current = registry->FindById(focus.Focused());
    if (current != nullptr && current->enabled && current->focusable &&
        current->z_layer > removed.z_layer && FindLayerByZ(layers, current->z_layer) != nullptr) {
      return;
    }

    if (removed.saved_focus != kInvalidWidgetId) {
      const LayerEntry* owner = layers.FindById(removed.saved_focus_layer_id);
      const HitEntry* target = registry->FindById(removed.saved_focus);
      const bool valid_owner = removed.saved_focus_layer_id == kInvalidWidgetId ||
                               (owner != nullptr && target != nullptr &&
                                target->z_layer == owner->z_layer);
      if (valid_owner &&
          focus.SetFocus(removed.saved_focus, *registry, layers.MinInteractiveZLayer())) {
        return;
      }
    }
  }
  focus.ClearFocus();
}

bool ContainsPoint(const render::Rect& bounds, render::Point point) {
  return !bounds.Empty() && bounds.x <= point.x && point.x < bounds.Right() &&
         bounds.y <= point.y && point.y < bounds.Bottom();
}

}

LayerStack::LayerStack(LayerEntry* storage, std::size_t capacity)
    : storage_(capacity == 0 ? nullptr : storage), capacity_(storage == nullptr ? 0 : capacity) {}

void LayerStack::Clear() { count_ = 0; }

bool LayerStack::Push(const LayerEntry& entry, FocusManager* focus, const HitRegistry* registry) {
  const LayerEntry* top = Top();
  if (count_ == capacity_ || entry.id == kInvalidWidgetId || FindById(entry.id) != nullptr ||
      (top != nullptr && entry.z_layer <= top->z_layer)) {
    return false;
  }

  LayerEntry layer = entry;
  layer.saved_focus = kInvalidWidgetId;
  layer.saved_focus_z = 0;
  layer.saved_focus_layer_id = kInvalidWidgetId;
  layer.saved_focus_from_empty = false;
  if (layer.modal && focus != nullptr) {
    const WidgetId previous = focus->Focused();
    focus->ClearFocus();
    if (registry != nullptr) {
      if (previous == kInvalidWidgetId) {
        layer.saved_focus_from_empty = true;
      } else if (const HitEntry* hit = registry->FindById(previous); hit != nullptr) {
        layer.saved_focus = previous;
        layer.saved_focus_z = hit->z_layer;
        if (const LayerEntry* owner = FindLayerByZ(*this, hit->z_layer); owner != nullptr) {
          layer.saved_focus_layer_id = owner->id;
        }
      }
    }
  }
  storage_[count_++] = layer;
  return true;
}

bool LayerStack::Pop(FocusManager* focus, const HitRegistry* registry) {
  const LayerEntry* top = Top();
  return top != nullptr && Remove(top->id, focus, registry);
}

bool LayerStack::Remove(WidgetId id, FocusManager* focus, const HitRegistry* registry) {
  const LayerEntry* found = FindById(id);
  if (found == nullptr) {
    return false;
  }

  const LayerEntry removed = *found;
  const bool was_top_modal = removed.modal && found == TopModal();
  const auto index = static_cast<std::size_t>(found - storage_);
  if (removed.modal && !was_top_modal) {
    for (std::size_t i = index + 1; i < count_; ++i) {
      LayerEntry& upper = storage_[i];
      if (upper.modal) {
        const bool inherits_focus = upper.saved_focus == kInvalidWidgetId
                                        ? upper.saved_focus_from_empty
                                        : upper.saved_focus_layer_id == removed.id;
        if (inherits_focus) {
          upper.saved_focus = removed.saved_focus;
          upper.saved_focus_z = removed.saved_focus_z;
          upper.saved_focus_layer_id = removed.saved_focus_layer_id;
          upper.saved_focus_from_empty = removed.saved_focus_from_empty;
        }
        break;
      }
    }
  }

  for (std::size_t i = index + 1; i < count_; ++i) {
    storage_[i - 1] = storage_[i];
  }
  --count_;
  if (was_top_modal && focus != nullptr) {
    RestoreFocus(*this, removed, *focus, registry);
  }
  return true;
}

std::size_t LayerStack::Count() const { return count_; }

std::size_t LayerStack::Capacity() const { return capacity_; }

bool LayerStack::Empty() const { return count_ == 0; }

const LayerEntry* LayerStack::Data() const { return storage_; }

const LayerEntry* LayerStack::Top() const { return Empty() ? nullptr : &storage_[count_ - 1]; }

const LayerEntry* LayerStack::TopModal() const {
  for (std::size_t i = count_; i != 0; --i) {
    if (storage_[i - 1].modal) {
      return &storage_[i - 1];
    }
  }
  return nullptr;
}

const LayerEntry* LayerStack::FindById(WidgetId id) const {
  for (std::size_t i = 0; i < count_; ++i) {
    if (storage_[i].id == id) {
      return &storage_[i];
    }
  }
  return nullptr;
}

bool LayerStack::HasModal() const { return TopModal() != nullptr; }

uint8_t LayerStack::MinInteractiveZLayer() const {
  const LayerEntry* modal = TopModal();
  return modal == nullptr ? 0 : modal->z_layer;
}

bool LayerStack::AcceptsLayer(uint8_t z_layer) const { return z_layer >= MinInteractiveZLayer(); }

bool LayerStack::ShouldDismissTopModal(const GestureEvent& gesture) const {
  const LayerEntry* modal = TopModal();
  if (modal == nullptr || !modal->dismiss_on_outside || modal->content_bounds.Empty() ||
      gesture.type != GestureType::kTap) {
    return false;
  }
  for (const LayerEntry* layer = modal; layer != storage_ + count_; ++layer) {
    if (ContainsPoint(layer->content_bounds, gesture.start_pos) ||
        ContainsPoint(layer->content_bounds, gesture.pos)) {
      return false;
    }
  }
  return true;
}

}
