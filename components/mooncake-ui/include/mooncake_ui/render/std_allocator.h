#pragma once

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "mooncake_ui/render/allocator.h"

namespace mcui::render {

class StdHeapAllocator final : public IAllocator {
 public:
  void* Allocate(const AllocRequest& request) override {
    if (!request.Valid() || (request.domain != MemoryDomain::kDefault &&
                             request.domain != MemoryDomain::kPsramPreferred)) {
      return nullptr;
    }
    std::size_t allocation_bytes = 0;
    if (!CheckedAddSize(request.bytes, request.alignment - 1, allocation_bytes) ||
        !CheckedAddSize(allocation_bytes, sizeof(void*), allocation_bytes)) {
      return nullptr;
    }
    void* base = std::malloc(allocation_bytes);
    if (base == nullptr) {
      return nullptr;
    }
    void* aligned = static_cast<std::byte*>(base) + sizeof(base);
    std::size_t space = allocation_bytes - sizeof(base);
    if (std::align(request.alignment, request.bytes, aligned, space) == nullptr) {
      std::free(base);
      return nullptr;
    }
    std::memcpy(static_cast<std::byte*>(aligned) - sizeof(base), &base, sizeof(base));
    return aligned;
  }

  void Deallocate(void* ptr, const AllocRequest&) override {
    if (ptr != nullptr) {
      void* base;
      std::memcpy(&base, static_cast<std::byte*>(ptr) - sizeof(base), sizeof(base));
      std::free(base);
    }
  }
};

}
