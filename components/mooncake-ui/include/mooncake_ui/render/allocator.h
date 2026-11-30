#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>

namespace mcui::render {

enum class MemoryDomain : uint8_t {
  kDefault = 0,
  kPsramPreferred = 1,
  kPsramRequired = 2,
  kDmaSram = 3,
};

struct AllocRequest {
  std::size_t bytes = 0;
  std::size_t alignment = alignof(std::max_align_t);
  MemoryDomain domain = MemoryDomain::kDefault;

  constexpr bool Valid() const {
    return bytes > 0 && alignment > 0 && (alignment & (alignment - 1)) == 0;
  }
};

constexpr bool CheckedAddSize(std::size_t a, std::size_t b, std::size_t& out) {
  if (a > std::numeric_limits<std::size_t>::max() - b) {
    return false;
  }
  out = a + b;
  return true;
}

constexpr bool CheckedMulSize(std::size_t a, std::size_t b, std::size_t& out) {
  if (a != 0 && b > std::numeric_limits<std::size_t>::max() / a) {
    return false;
  }
  out = a * b;
  return true;
}

class IAllocator {
 public:
  virtual ~IAllocator() = default;
  virtual void* Allocate(const AllocRequest& request) = 0;
  virtual void Deallocate(void* ptr, const AllocRequest& request) = 0;
};

}
