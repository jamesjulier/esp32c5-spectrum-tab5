#include "mooncake_ui/core/id.h"

namespace mcui::core {

bool IdStack::Push(const char* name) { return PushResolved(Resolve(name)); }

bool IdStack::Push(uint32_t index) { return PushResolved(Resolve(index)); }

bool IdStack::PushResolved(WidgetId id) {
  if (depth_ == kMaxDepth || id == kInvalidWidgetId) {
    return false;
  }
  stack_[depth_++] = id;
  return true;
}

bool IdStack::Pop() {
  if (depth_ == 0) {
    return false;
  }
  --depth_;
  return true;
}

void IdStack::Clear() { depth_ = 0; }

WidgetId IdStack::Current() const { return depth_ == 0 ? kInvalidWidgetId : stack_[depth_ - 1]; }

WidgetId IdStack::Resolve(const char* name) const {
  const WidgetId child = HashId(name);
  return depth_ == 0 || child == kInvalidWidgetId ? child : CombineId(Current(), child);
}

WidgetId IdStack::Resolve(uint32_t index) const { return CombineId(Current(), index); }

std::size_t IdStack::Depth() const { return depth_; }

}
