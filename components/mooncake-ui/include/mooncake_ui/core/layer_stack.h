#pragma once

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/core/focus.h"
#include "mooncake_ui/core/gesture.h"
#include "mooncake_ui/core/hit_test.h"
#include "mooncake_ui/core/id.h"
#include "mooncake_ui/render/types.h"

namespace mcui::core {

struct LayerEntry {
  WidgetId id = kInvalidWidgetId;
  uint8_t z_layer = 0;
  bool modal = false;
  bool dismiss_on_outside = false;
  render::Rect content_bounds{};
  WidgetId saved_focus = kInvalidWidgetId;
  uint8_t saved_focus_z = 0;
  WidgetId saved_focus_layer_id = kInvalidWidgetId;
  bool saved_focus_from_empty = false;
};

class LayerStack {
 public:
  LayerStack() = default;
  LayerStack(LayerEntry* storage, std::size_t capacity);

  void Clear();
  bool Push(const LayerEntry& entry, FocusManager* focus = nullptr,
            const HitRegistry* registry = nullptr);
  bool Pop(FocusManager* focus = nullptr, const HitRegistry* registry = nullptr);
  bool Remove(WidgetId id, FocusManager* focus = nullptr, const HitRegistry* registry = nullptr);

  std::size_t Count() const;
  std::size_t Capacity() const;
  bool Empty() const;
  const LayerEntry* Data() const;
  const LayerEntry* Top() const;
  const LayerEntry* TopModal() const;
  const LayerEntry* FindById(WidgetId id) const;

  bool HasModal() const;
  uint8_t MinInteractiveZLayer() const;
  bool AcceptsLayer(uint8_t z_layer) const;
  bool ShouldDismissTopModal(const GestureEvent& gesture) const;

 private:
  LayerEntry* storage_ = nullptr;
  std::size_t capacity_ = 0;
  std::size_t count_ = 0;
};

}
