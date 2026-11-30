#pragma once

#include <cstddef>
#include <cstdint>

namespace mcui::render {

class DrawIdGen {
 public:
  static constexpr std::size_t kMaxScopeDepth = 8;

  void Reset() { depth_ = 0; }

  bool PushScope(uint32_t scope_key) {
    if (depth_ == kMaxScopeDepth) {
      return false;
    }
    const uint32_t hash = HashKey(scopes_[depth_], scope_key);
    scopes_[++depth_] = hash;
    return true;
  }

  bool PushScope(const char* scope_name) { return PushScope(HashName(scope_name)); }

  bool PopScope() {
    if (depth_ == 0) {
      return false;
    }
    --depth_;
    return true;
  }

  std::size_t Depth() const { return depth_; }

  uint32_t Id(uint32_t item_key, uint32_t part_key = 0) const {
    const uint32_t hash = HashKey(HashKey(scopes_[depth_], item_key), part_key);
    return hash != 0 ? hash : 1;
  }

  uint32_t Id(const char* item_name, uint32_t part_key = 0) const {
    return Id(HashName(item_name), part_key);
  }

 private:
  static constexpr uint32_t kOffsetBasis = 2166136261u;
  static constexpr uint32_t kPrime = 16777619u;

  static uint32_t HashKey(uint32_t hash, uint32_t key) {
    for (int byte = 0; byte < 4; ++byte) {
      hash = (hash ^ (key & 0xffu)) * kPrime;
      key >>= 8;
    }
    return hash;
  }

  static uint32_t HashName(const char* name) {
    uint32_t hash = kOffsetBasis;
    if (name != nullptr) {
      for (; *name != '\0'; ++name) {
        hash = (hash ^ static_cast<uint8_t>(*name)) * kPrime;
      }
    }
    return hash;
  }

  uint32_t scopes_[kMaxScopeDepth + 1]{kOffsetBasis};
  std::size_t depth_ = 0;
};

class DrawIdScopeGuard {
 public:
  DrawIdScopeGuard(DrawIdGen& gen, uint32_t scope_key)
      : gen_(gen), active_(gen.PushScope(scope_key)) {}
  DrawIdScopeGuard(DrawIdGen& gen, const char* scope_name)
      : gen_(gen), active_(gen.PushScope(scope_name)) {}
  ~DrawIdScopeGuard() {
    if (active_) {
      gen_.PopScope();
    }
  }

  DrawIdScopeGuard(const DrawIdScopeGuard&) = delete;
  DrawIdScopeGuard& operator=(const DrawIdScopeGuard&) = delete;
  bool Active() const { return active_; }

 private:
  DrawIdGen& gen_;
  bool active_;
};

}
