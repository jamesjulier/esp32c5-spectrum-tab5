#pragma once

#include <cstddef>

namespace mcui::core {

using NotifyCallback = void (*)(void* user_data);

class ObservableBase;

class ObserverNode {
 public:
  ObserverNode() = default;
  ObserverNode(NotifyCallback callback, void* user_data);
  ~ObserverNode();

  ObserverNode(const ObserverNode&) = delete;
  ObserverNode& operator=(const ObserverNode&) = delete;
  ObserverNode(ObserverNode&&) = delete;
  ObserverNode& operator=(ObserverNode&&) = delete;

  void SetCallback(NotifyCallback callback, void* user_data);
  void Detach();
  bool Attached() const;

 private:
  friend class ObservableBase;

  NotifyCallback callback_ = nullptr;
  void* user_data_ = nullptr;
  ObservableBase* owner_ = nullptr;
  ObserverNode* prev_ = nullptr;
  ObserverNode* next_ = nullptr;
};

class ObservableBase {
 public:
  ObservableBase() = default;
  ~ObservableBase();

  ObservableBase(const ObservableBase&) = delete;
  ObservableBase& operator=(const ObservableBase&) = delete;

  void Subscribe(ObserverNode& node);
  void Unsubscribe(ObserverNode& node);
  std::size_t ObserverCount() const;

 protected:
  void NotifyAll();

 private:
  struct NotificationCursor {
    ObservableBase* owner;
    ObserverNode* next;
    NotificationCursor* previous;
  };

  ObserverNode* head_ = nullptr;
  NotificationCursor* cursor_ = nullptr;
  std::size_t count_ = 0;
};

template <typename T>
class Observable : public ObservableBase {
 public:
  explicit Observable(T initial = {}) : value_(initial) {}

  const T& Get() const { return value_; }

  bool Set(const T& value) {
    if (value == value_) {
      return false;
    }
    value_ = value;
    NotifyAll();
    return true;
  }

 private:
  T value_;
};

template <typename T>
class Binding {
 public:
  using Getter = T (*)(const void* ctx);
  using Setter = void (*)(void* ctx, const T& value);

  Binding() = default;

  static Binding FromObservable(Observable<T>& obs) {
    return FromCallbacks(
        &obs, [](const void* ctx) -> T { return static_cast<const Observable<T>*>(ctx)->Get(); },
        [](void* ctx, const T& value) { static_cast<Observable<T>*>(ctx)->Set(value); });
  }

  static Binding FromPointer(T* ptr) {
    if (ptr == nullptr) {
      return {};
    }
    return FromCallbacks(
        ptr, [](const void* ctx) -> T { return *static_cast<const T*>(ctx); },
        [](void* ctx, const T& value) { *static_cast<T*>(ctx) = value; });
  }

  static Binding FromCallbacks(void* ctx, Getter getter, Setter setter = nullptr) {
    return Binding(ctx, getter, setter);
  }

  bool Valid() const { return getter_ != nullptr; }
  bool ReadOnly() const { return setter_ == nullptr; }
  T Get() const { return Valid() ? getter_(ctx_) : T{}; }

  bool Set(const T& value) const {
    if (!Valid() || ReadOnly()) {
      return false;
    }
    setter_(ctx_, value);
    return true;
  }

 private:
  Binding(void* ctx, Getter getter, Setter setter) : ctx_(ctx), getter_(getter), setter_(setter) {}

  void* ctx_ = nullptr;
  Getter getter_ = nullptr;
  Setter setter_ = nullptr;
};

}
