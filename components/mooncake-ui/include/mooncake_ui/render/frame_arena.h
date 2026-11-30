#pragma once

#include <cstddef>
#include <new>
#include <type_traits>

#include "mooncake_ui/render/allocator.h"
#include "mooncake_ui/render/types.h"

namespace mcui::render {

class FrameArena {
 public:
  FrameArena() = default;
  FrameArena(void* buffer, std::size_t capacity_bytes);
  ~FrameArena();

  FrameArena(const FrameArena&) = delete;
  FrameArena& operator=(const FrameArena&) = delete;
  FrameArena(FrameArena&& other) noexcept;
  FrameArena& operator=(FrameArena&& other) noexcept;

  RenderStatus Init(IAllocator& allocator, std::size_t capacity_bytes,
                    std::size_t alignment = alignof(std::max_align_t),
                    MemoryDomain domain = MemoryDomain::kDefault);
  void Release();

  bool Valid() const;
  std::size_t CapacityBytes() const;
  std::size_t UsedBytes() const;
  std::size_t RemainingBytes() const;
  std::size_t PeakBytes() const;

  std::size_t Checkpoint() const;
  void Rollback(std::size_t checkpoint);
  void Reset();

  void* AllocRaw(std::size_t bytes, std::size_t alignment = alignof(std::max_align_t));

  template <typename T>
  T* Alloc(std::size_t count = 1) {
    static_assert(std::is_trivially_destructible_v<T>);
    std::size_t bytes = 0;
    if (count == 0 || !CheckedMulSize(count, sizeof(T), bytes)) {
      return nullptr;
    }
    void* raw = AllocRaw(bytes, alignof(T));
    return raw == nullptr ? nullptr : ::new (raw) T[count]();
  }

  void* CopyBytes(const void* src, std::size_t bytes,
                  std::size_t alignment = alignof(std::max_align_t));
  const char* CopyString(const char* str, std::size_t len);

 private:
  std::byte* buffer_ = nullptr;
  IAllocator* allocator_ = nullptr;
  AllocRequest request_{};
  std::size_t used_ = 0;
  std::size_t peak_ = 0;
};

}
