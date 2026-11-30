#pragma once

#include <cstddef>
#include <cstdint>

namespace mcui::core {

using WidgetId = uint32_t;
constexpr WidgetId kInvalidWidgetId = 0;

constexpr WidgetId HashId(const char* name) {
  if (name == nullptr || *name == '\0') {
    return kInvalidWidgetId;
  }
  WidgetId hash = 2166136261u;
  for (; *name != '\0'; ++name) {
    hash = (hash ^ static_cast<uint8_t>(*name)) * 16777619u;
  }
  return hash == kInvalidWidgetId ? 1 : hash;
}

constexpr WidgetId CombineId(WidgetId parent, uint32_t child) {
  WidgetId hash = 2166136261u;
  const uint32_t words[]{parent, child};
  for (uint32_t word : words) {
    for (int shift = 0; shift < 32; shift += 8) {
      hash = (hash ^ static_cast<uint8_t>(word >> shift)) * 16777619u;
    }
  }
  return hash == kInvalidWidgetId ? 1 : hash;
}

class IdStack {
 public:
  static constexpr std::size_t kMaxDepth = 16;

  bool Push(const char* name);
  bool Push(uint32_t index);
  bool Pop();
  void Clear();
  WidgetId Current() const;
  WidgetId Resolve(const char* name) const;
  WidgetId Resolve(uint32_t index) const;
  std::size_t Depth() const;

 private:
  bool PushResolved(WidgetId id);

  WidgetId stack_[kMaxDepth]{};
  std::size_t depth_ = 0;
};

}
