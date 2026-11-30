#pragma once

#include <cstdint>

#include "mooncake_ui/core/hit_test.h"
#include "mooncake_ui/core/id.h"
#include "mooncake_ui/core/input.h"

namespace mcui::core {

class FocusManager {
 public:
  WidgetId Focused() const;
  bool SetFocus(WidgetId id, const HitRegistry& registry, uint8_t min_z_layer = 0);
  void ClearFocus();
  WidgetId Sync(const HitRegistry& registry, uint8_t min_z_layer = 0);
  WidgetId MoveNext(const HitRegistry& registry, uint8_t min_z_layer = 0);
  WidgetId MovePrev(const HitRegistry& registry, uint8_t min_z_layer = 0);
  WidgetId HandleNavigation(const InputEvent& event, const HitRegistry& registry,
                            uint8_t min_z_layer = 0);

 private:
  WidgetId MoveBy(int steps, const HitRegistry& registry, uint8_t min_z_layer);

  WidgetId focused_ = kInvalidWidgetId;
};

}
