#include "mooncake_ui/render/frame_arena.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <utility>

namespace mcui::render {

FrameArena::FrameArena(void* buffer, std::size_t capacity_bytes) {
  if (buffer != nullptr && capacity_bytes != 0) {
    buffer_ = static_cast<std::byte*>(buffer);
    request_.bytes = capacity_bytes;
  }
}

FrameArena::~FrameArena() { Release(); }

FrameArena::FrameArena(FrameArena&& other) noexcept { *this = std::move(other); }

FrameArena& FrameArena::operator=(FrameArena&& other) noexcept {
  if (this != &other) {
    Release();
    buffer_ = std::exchange(other.buffer_, nullptr);
    allocator_ = std::exchange(other.allocator_, nullptr);
    request_ = std::exchange(other.request_, {});
    used_ = std::exchange(other.used_, 0);
    peak_ = std::exchange(other.peak_, 0);
  }
  return *this;
}

RenderStatus FrameArena::Init(IAllocator& allocator, std::size_t capacity_bytes,
                              std::size_t alignment, MemoryDomain domain) {
  const AllocRequest request{capacity_bytes, alignment, domain};
  if (!request.Valid()) {
    return RenderStatus::kInvalidConfig;
  }
  void* buffer = allocator.Allocate(request);
  if (buffer == nullptr) {
    return RenderStatus::kScratchExhausted;
  }
  Release();
  buffer_ = static_cast<std::byte*>(buffer);
  allocator_ = &allocator;
  request_ = request;
  return RenderStatus::kOk;
}

void FrameArena::Release() {
  if (allocator_ != nullptr) {
    allocator_->Deallocate(buffer_, request_);
  }
  buffer_ = nullptr;
  allocator_ = nullptr;
  request_ = {};
  used_ = 0;
  peak_ = 0;
}

bool FrameArena::Valid() const { return buffer_ != nullptr; }
std::size_t FrameArena::CapacityBytes() const { return request_.bytes; }
std::size_t FrameArena::UsedBytes() const { return used_; }
std::size_t FrameArena::RemainingBytes() const { return CapacityBytes() - used_; }
std::size_t FrameArena::PeakBytes() const { return peak_; }
std::size_t FrameArena::Checkpoint() const { return used_; }

void FrameArena::Rollback(std::size_t checkpoint) {
  if (checkpoint <= used_) {
    used_ = checkpoint;
  }
}

void FrameArena::Reset() { used_ = 0; }

void* FrameArena::AllocRaw(std::size_t bytes, std::size_t alignment) {
  const std::size_t space = RemainingBytes();
  if (!AllocRequest{bytes, alignment}.Valid() || bytes > space) {
    return nullptr;
  }
  std::byte* cursor = buffer_ + used_;
  const std::size_t padding = (0 - reinterpret_cast<std::uintptr_t>(cursor)) & (alignment - 1);
  if (padding > space - bytes) {
    return nullptr;
  }
  used_ += padding + bytes;
  peak_ = std::max(peak_, used_);
  return cursor + padding;
}

void* FrameArena::CopyBytes(const void* src, std::size_t bytes, std::size_t alignment) {
  if (src == nullptr) {
    return nullptr;
  }
  void* copy = AllocRaw(bytes, alignment);
  return copy == nullptr ? nullptr : std::memmove(copy, src, bytes);
}

const char* FrameArena::CopyString(const char* str, std::size_t len) {
  std::size_t bytes = 0;
  if ((str == nullptr && len != 0) || !CheckedAddSize(len, 1, bytes)) {
    return nullptr;
  }
  auto* copy = static_cast<char*>(AllocRaw(bytes, alignof(char)));
  if (copy == nullptr) {
    return nullptr;
  }
  if (len != 0) {
    std::memmove(copy, str, len);
  }
  copy[len] = '\0';
  return copy;
}

}
