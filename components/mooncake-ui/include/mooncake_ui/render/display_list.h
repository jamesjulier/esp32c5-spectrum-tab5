#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>

#include "mooncake_ui/render/draw_cmd.h"

namespace mcui::render {

enum class PushStatus : uint8_t {
  kOk,
  kFull,
  kDuplicateId,
};

class DisplayList {
 public:
  static constexpr std::size_t RecommendedIndexCapacity(std::size_t cmd_capacity) {
    if (cmd_capacity == 0) {
      return 0;
    }
    constexpr std::size_t kMax = std::numeric_limits<std::size_t>::max();
    const std::size_t target = cmd_capacity > kMax / 2 ? kMax : cmd_capacity * 2;
    std::size_t slots = 4;
    while (slots < target && slots <= kMax / 2) {
      slots <<= 1;
    }
    return slots;
  }

  DisplayList() = default;
  DisplayList(DrawCmd* storage, std::size_t capacity);
  DisplayList(DrawCmd* storage, std::size_t capacity, int32_t* index_slots,
              std::size_t index_slot_capacity);
  DisplayList(const DisplayList& other) noexcept;
  DisplayList& operator=(const DisplayList& other) noexcept;
  DisplayList(DisplayList&& other) noexcept;
  DisplayList& operator=(DisplayList&& other) noexcept;

  void Clear();
  bool Push(const DrawCmd& cmd);
  PushStatus TryPush(const DrawCmd& cmd);
  std::size_t Count() const;
  std::size_t Capacity() const;
  const DrawCmd* Data() const;
  DrawCmd* MutableData();
  const DrawCmd* FindById(uint32_t id) const;
  int32_t FindIndexById(uint32_t id) const;
  bool HasIndex() const;
  void Swap(DisplayList& other) noexcept;

 private:
  friend class Canvas;
  friend class Compositor;

  void Append(const DrawCmd* commands, std::size_t count);
  bool CopyFrom(const DisplayList& source);
  std::size_t FindIndexSlot(uint32_t id) const;
  void IndexCommands(std::size_t first);

  DrawCmd* storage_ = nullptr;
  std::size_t capacity_ = 0;
  std::size_t count_ = 0;
  int32_t* index_slots_ = nullptr;
  std::size_t index_slot_capacity_ = 0;
};

template <std::size_t N>
class StaticDisplayList {
 public:
  static constexpr std::size_t kIndexCapacity = DisplayList::RecommendedIndexCapacity(N);

  StaticDisplayList() : list_(storage_, N, index_slots_, kIndexCapacity) {}
  StaticDisplayList(const StaticDisplayList&) = delete;
  StaticDisplayList& operator=(const StaticDisplayList&) = delete;

  DisplayList& List() { return list_; }
  const DisplayList& List() const { return list_; }
  operator DisplayList&() { return list_; }
  operator const DisplayList&() const { return list_; }

 private:
  DrawCmd storage_[N > 0 ? N : 1]{};
  int32_t index_slots_[kIndexCapacity > 0 ? kIndexCapacity : 1]{};
  DisplayList list_;
};

}
