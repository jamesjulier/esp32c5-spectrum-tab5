#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "mooncake_ui/core/id.h"
#include "mooncake_ui/render/allocator.h"

namespace mcui::kit {

struct NumberFlowState;
struct RollerState;

struct KitStateOps {
  uint32_t type_tag = 0;
  std::size_t size = 0;
  std::size_t alignment = 1;
  void (*construct)(void* mem) = nullptr;
  void (*destroy)(void* mem) = nullptr;
  bool (*is_active)(const void* mem) = nullptr;
};

class KitStateStore {
 public:
  explicit KitStateStore(render::IAllocator* allocator = nullptr);
  ~KitStateStore();
  KitStateStore(const KitStateStore&) = delete;
  KitStateStore& operator=(const KitStateStore&) = delete;
  KitStateStore(KitStateStore&& other) noexcept;
  KitStateStore& operator=(KitStateStore&& other) noexcept;

  void Clear();
  void BeginFrame(uint32_t frame_index);
  void PruneStale(uint32_t max_idle_frames = 1);

  void* GetOrCreateRaw(core::WidgetId id, const KitStateOps& ops);
  void* FindRaw(core::WidgetId id, uint32_t type_tag);
  const void* FindRaw(core::WidgetId id, uint32_t type_tag) const;

  template <typename T>
  T* GetOrCreate(core::WidgetId id, const KitStateOps& ops) {
    return static_cast<T*>(GetOrCreateRaw(id, ops));
  }

  template <typename T>
  T* Find(core::WidgetId id, uint32_t type_tag) {
    return static_cast<T*>(FindRaw(id, type_tag));
  }

  template <typename T>
  const T* Find(core::WidgetId id, uint32_t type_tag) const {
    return static_cast<const T*>(FindRaw(id, type_tag));
  }

  RollerState* GetOrCreateRoller(core::WidgetId id);
  RollerState* FindRoller(core::WidgetId id);
  const RollerState* FindRoller(core::WidgetId id) const;

  NumberFlowState* GetOrCreateNumberFlow(core::WidgetId id);
  NumberFlowState* FindNumberFlow(core::WidgetId id);
  const NumberFlowState* FindNumberFlow(core::WidgetId id) const;

  bool HasActiveAnimations() const;
  std::size_t Count() const;

 private:
  struct Entry {
    core::WidgetId id = core::kInvalidWidgetId;
    uint32_t last_frame = 0;
    KitStateOps ops{};
    void* state = nullptr;
  };

  void* AllocBytes(std::size_t bytes, std::size_t alignment);
  void FreeBytes(void* ptr, std::size_t bytes, std::size_t alignment);
  void DestroyState(const Entry& entry);
  static const Entry* LowerBound(std::span<const Entry> entries, core::WidgetId id);
  const Entry* FindEntry(core::WidgetId id) const;
  bool EnsureCapacity(std::size_t required);

  render::IAllocator* allocator_ = nullptr;
  Entry* entries_ = nullptr;
  std::size_t count_ = 0;
  std::size_t capacity_ = 0;
  uint32_t current_frame_ = 0;
  std::span<const Entry> pending_prune_{};
  mutable bool in_callback_ = false;
};

}
