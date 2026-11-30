#include "mooncake_ui/kit/state_store.h"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <limits>
#include <new>
#include <utility>

namespace mcui::kit {
namespace {

class CallbackScope {
 public:
  explicit CallbackScope(bool& in_callback) : in_callback_(in_callback) { in_callback_ = true; }
  ~CallbackScope() { in_callback_ = false; }

  CallbackScope(const CallbackScope&) = delete;
  CallbackScope& operator=(const CallbackScope&) = delete;

 private:
  bool& in_callback_;
};

}

KitStateStore::KitStateStore(render::IAllocator* allocator) : allocator_(allocator) {
  static_assert(alignof(Entry) <= alignof(std::max_align_t));
}

KitStateStore::~KitStateStore() { Clear(); }

KitStateStore::KitStateStore(KitStateStore&& other) noexcept { *this = std::move(other); }

KitStateStore& KitStateStore::operator=(KitStateStore&& other) noexcept {
  if (this != &other && !in_callback_ && !other.in_callback_) {
    Clear();
    allocator_ = std::exchange(other.allocator_, nullptr);
    entries_ = std::exchange(other.entries_, nullptr);
    count_ = std::exchange(other.count_, 0);
    capacity_ = std::exchange(other.capacity_, 0);
    current_frame_ = std::exchange(other.current_frame_, 0);
  }
  return *this;
}

void KitStateStore::Clear() {
  if (in_callback_) {
    return;
  }
  const CallbackScope scope{in_callback_};
  auto* entries = std::exchange(entries_, nullptr);
  const auto count = std::exchange(count_, 0);
  const auto capacity = std::exchange(capacity_, 0);
  for (std::size_t i = 0; i < count; ++i) {
    DestroyState(entries[i]);
  }
  FreeBytes(entries, capacity * sizeof(Entry), alignof(Entry));
}

void KitStateStore::BeginFrame(uint32_t frame_index) {
  if (!in_callback_) {
    current_frame_ = frame_index;
  }
}

void KitStateStore::PruneStale(uint32_t max_idle_frames) {
  if (in_callback_ || max_idle_frames == std::numeric_limits<uint32_t>::max()) {
    return;
  }
  const CallbackScope scope{in_callback_};
  const auto original_count = std::exchange(count_, 0);
  for (std::size_t read = 0; read < original_count; ++read) {
    const auto entry = entries_[read];
    if (static_cast<uint32_t>(current_frame_ - entry.last_frame) > max_idle_frames) {
      pending_prune_ = {entries_ + read + 1, original_count - read - 1};
      DestroyState(entry);
      pending_prune_ = {};
    } else {
      entries_[count_++] = entry;
    }
  }
}

bool KitStateStore::HasActiveAnimations() const {
  if (in_callback_) {
    return false;
  }
  const CallbackScope scope{in_callback_};
  for (std::size_t i = 0; i < count_; ++i) {
    const auto& entry = entries_[i];
    if (entry.ops.is_active != nullptr && entry.ops.is_active(entry.state)) {
      return true;
    }
  }
  return false;
}

std::size_t KitStateStore::Count() const { return count_ + pending_prune_.size(); }

void* KitStateStore::AllocBytes(std::size_t bytes, std::size_t alignment) {
  return allocator_ == nullptr
             ? std::malloc(bytes)
             : allocator_->Allocate({bytes, alignment, render::MemoryDomain::kDefault});
}

void KitStateStore::FreeBytes(void* ptr, std::size_t bytes, std::size_t alignment) {
  if (ptr == nullptr) {
    return;
  }
  if (allocator_ == nullptr) {
    std::free(ptr);
  } else {
    allocator_->Deallocate(ptr, {bytes, alignment, render::MemoryDomain::kDefault});
  }
}

void KitStateStore::DestroyState(const Entry& entry) {
  entry.ops.destroy(entry.state);
  FreeBytes(entry.state, entry.ops.size, entry.ops.alignment);
}

void* KitStateStore::GetOrCreateRaw(core::WidgetId id, const KitStateOps& ops) {
  if (in_callback_ || id == core::kInvalidWidgetId || ops.type_tag == 0 || ops.size == 0 ||
      !std::has_single_bit(ops.alignment) ||
      (allocator_ == nullptr && ops.alignment > alignof(std::max_align_t)) ||
      ops.construct == nullptr || ops.destroy == nullptr) {
    return nullptr;
  }
  const auto* position = LowerBound({entries_, count_}, id);
  const std::size_t index = position == nullptr ? 0 : position - entries_;
  const bool replacing = index < count_ && position->id == id;
  if (replacing && position->ops.type_tag == ops.type_tag) {
    entries_[index].last_frame = current_frame_;
    return position->state;
  }
  const CallbackScope scope{in_callback_};
  const Entry next{id, current_frame_, ops, AllocBytes(ops.size, ops.alignment)};
  if (next.state == nullptr) {
    return nullptr;
  }
  next.ops.construct(next.state);
  if (replacing) {
    const auto previous = std::exchange(entries_[index], next);
    DestroyState(previous);
  } else {
    std::size_t required;
    if (!render::CheckedAddSize(count_, 1, required) || !EnsureCapacity(required)) {
      DestroyState(next);
      return nullptr;
    }
    new (&entries_[count_]) Entry{};
    std::move_backward(entries_ + index, entries_ + count_, entries_ + count_ + 1);
    ++count_;
    entries_[index] = next;
  }
  return next.state;
}

void* KitStateStore::FindRaw(core::WidgetId id, uint32_t type_tag) {
  return const_cast<void*>(std::as_const(*this).FindRaw(id, type_tag));
}

const void* KitStateStore::FindRaw(core::WidgetId id, uint32_t type_tag) const {
  if (id == core::kInvalidWidgetId || type_tag == 0) {
    return nullptr;
  }
  const auto* entry = FindEntry(id);
  return entry != nullptr && entry->ops.type_tag == type_tag ? entry->state : nullptr;
}

const KitStateStore::Entry* KitStateStore::LowerBound(std::span<const Entry> entries,
                                                      core::WidgetId id) {
  if (entries.empty()) {
    return entries.data();
  }
  return std::lower_bound(entries.data(), entries.data() + entries.size(), id,
                          [](const Entry& entry, core::WidgetId key) { return entry.id < key; });
}

const KitStateStore::Entry* KitStateStore::FindEntry(core::WidgetId id) const {
  if (count_ != 0) {
    const auto* entry = LowerBound({entries_, count_}, id);
    if (entry != entries_ + count_ && entry->id == id) {
      return entry;
    }
  }
  if (!pending_prune_.empty()) {
    const auto* entry = LowerBound(pending_prune_, id);
    if (entry != pending_prune_.data() + pending_prune_.size() && entry->id == id) {
      return entry;
    }
  }
  return nullptr;
}

bool KitStateStore::EnsureCapacity(std::size_t required) {
  if (required <= capacity_) {
    return true;
  }
  std::size_t capacity = 4;
  std::size_t bytes;
  if (capacity_ != 0 && !render::CheckedAddSize(capacity_, capacity_, capacity)) {
    return false;
  }
  if (capacity < required || !render::CheckedMulSize(capacity, sizeof(Entry), bytes)) {
    return false;
  }
  auto* entries = static_cast<Entry*>(AllocBytes(bytes, alignof(Entry)));
  if (entries == nullptr) {
    return false;
  }
  for (std::size_t i = 0; i < count_; ++i) {
    new (&entries[i]) Entry(entries_[i]);
  }
  FreeBytes(entries_, capacity_ * sizeof(Entry), alignof(Entry));
  entries_ = entries;
  capacity_ = capacity;
  return true;
}

}
