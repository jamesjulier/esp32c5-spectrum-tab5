# L2 Interaction & Reactive Core API (`mcui::core`)

> Namespace: `mcui::core` · Depends on `mcui::render` · Zero visual styling · Zero implicit heap allocation on hot paths.

**Contents**: [1. IDs & Scope Stack](#1-compile-time-ids--scope-stack) · [2. Observable & Binding](#2-zero-heap-reactive-binding-observablet--bindingt) · [3. Input & Gestures](#3-unified-input--gesture-recognition) · [4. Hit, Focus & LayerStack](#4-hit-registry-focus-manager--modal-layer-stack) · [5. Animators, Transitions & State Store](#5-physics-animators-snapshot-transitions--state-store) · [6. Headless Widget Behaviors](#6-headless-widget-behaviors)

---

## 1. Compile-Time IDs & Scope Stack

**Header**: `#include "mooncake_ui/core/id.h"`

```cpp
using WidgetId = uint32_t;
constexpr WidgetId kInvalidWidgetId = 0;

constexpr WidgetId HashId(const char* name);
constexpr WidgetId CombineId(WidgetId parent, uint32_t child);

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
};
```

---

## 2. Zero-Heap Reactive Binding (`Observable<T>` & `Binding<T>`)

**Header**: `#include "mooncake_ui/core/observable.h"`

```cpp
using NotifyCallback = void (*)(void* user_data);

class ObserverNode {
 public:
  ObserverNode() = default;
  ObserverNode(NotifyCallback callback, void* user_data);
  ~ObserverNode();  // Automatically detaches from its Observable

  void SetCallback(NotifyCallback callback, void* user_data);
  void Detach();
  bool Attached() const;
};

template <typename T>
class Observable : public ObservableBase {
 public:
  explicit Observable(T initial = {});
  const T& Get() const;
  bool Set(const T& value);  // Notifies observers only when value changes
  void Subscribe(ObserverNode& node);
  void Unsubscribe(ObserverNode& node);
  std::size_t ObserverCount() const;
};

template <typename T>
class Binding {
 public:
  using Getter = T (*)(const void* ctx);
  using Setter = void (*)(void* ctx, const T& value);

  static Binding FromObservable(Observable<T>& obs);
  static Binding FromPointer(T* ptr);
  static Binding FromCallbacks(void* ctx, Getter getter, Setter setter = nullptr);

  bool Valid() const;
  bool ReadOnly() const;
  T Get() const;
  bool Set(const T& value) const;
};
```

> **Contract**: `Observable<T>` uses an intrusive doubly linked list and is safe under nested notifications and self-destruction/unsubscription inside callbacks.

---

## 3. Unified Input & Gesture Recognition

**Headers**:
* `#include "mooncake_ui/core/input.h"`
* `#include "mooncake_ui/core/gesture.h"`

```cpp
enum class InputEventType : uint8_t {
  kPointerDown = 0, kPointerMove = 1, kPointerUp = 2,
  kKeyDown = 3, kKeyUp = 4,
  kEncoderDelta = 5, kEncoderClick = 6,
};

enum class KeyCode : uint16_t {
  kNone = 0, kUp = 1, kDown = 2, kLeft = 3, kRight = 4,
  kSelect = 5, kBack = 6, kMenu = 7,
  kUser0 = 100, kUser1 = 101, kUser2 = 102, kUser3 = 103,
};

struct InputEvent {
  InputEventType type = InputEventType::kPointerDown;
  uint32_t timestamp_ms = 0;
  render::Point pos{};
  KeyCode key = KeyCode::kNone;
  int16_t encoder_delta = 0;
};

enum class GestureType : uint8_t {
  kNone = 0, kTap = 1, kLongPressProgress = 2, kLongPress = 3,
  kDragStart = 4, kDragMove = 5, kDragEnd = 6, kSwipe = 7, kEdgeSwipe = 8,
};

enum class SwipeDirection : uint8_t { kNone = 0, kLeft = 1, kRight = 2, kUp = 3, kDown = 4 };

struct GestureConfig {
  int16_t drag_threshold_px = 8;
  uint32_t long_press_ms = 600;
  int16_t swipe_min_distance_px = 36;
  uint32_t swipe_max_duration_ms = 350;
  int16_t edge_margin_px = 20;
};

struct GestureEvent {
  GestureType type = GestureType::kNone;
  render::Point start_pos{};
  render::Point pos{};
  render::Point delta{};
  SwipeDirection direction = SwipeDirection::kNone;
  float progress = 0.0f;
  uint32_t elapsed_ms = 0;
};

class GestureRecognizer {
 public:
  explicit GestureRecognizer(render::Size viewport, GestureConfig config = {});
  void Reset();
  std::size_t ProcessPointer(const InputEvent& event, GestureEvent* out_events, std::size_t max_out);
  std::size_t Tick(uint32_t now_ms, GestureEvent* out_events, std::size_t max_out);
  bool IsPointerDown() const;
  bool IsDragging() const;
};
```

> **Contracts (Output Capacity & Timestamps)**:
> * `ProcessPointer` can emit up to **2 events** in a single call (`kDragStart` + `kDragMove`, or `kDragEnd` + `kSwipe`/`kEdgeSwipe`); pass at least 2 output slots.
> * When `Tick` reaches `long_press_ms`: with **2+ slots** it emits `kLongPressProgress` followed by `kLongPress`; with **1 slot** it prioritizes `kLongPress` (`progress == 1.0f`) so completion is never lost.
> * Handles 32-bit `timestamp_ms` wrap-around and backward clock jumps safely.

---

## 4. Hit Registry, Focus Manager & Modal Layer Stack

**Headers**:
* `#include "mooncake_ui/core/hit_test.h"`
* `#include "mooncake_ui/core/focus.h"`
* `#include "mooncake_ui/core/layer_stack.h"`

```cpp
struct HitEntry {
  WidgetId id = kInvalidWidgetId;
  render::Rect bounds{};
  uint8_t z_layer = 0;
  bool focusable = false;
  bool enabled = true;
};

class HitRegistry {
 public:
  HitRegistry(HitEntry* storage, std::size_t capacity);
  void Clear();
  bool Register(const HitEntry& entry);
  std::size_t Count() const;
  const HitEntry* Data() const;
  const HitEntry* FindById(WidgetId id) const;
  WidgetId HitTest(render::Point p, uint8_t min_z_layer = 0) const;
};

class FocusManager {
 public:
  WidgetId Focused() const;
  bool SetFocus(WidgetId id, const HitRegistry& registry, uint8_t min_z_layer = 0);
  void ClearFocus();
  WidgetId Sync(const HitRegistry& registry, uint8_t min_z_layer = 0);
  WidgetId MoveNext(const HitRegistry& registry, uint8_t min_z_layer = 0);
  WidgetId MovePrev(const HitRegistry& registry, uint8_t min_z_layer = 0);
  WidgetId HandleNavigation(const InputEvent& event, const HitRegistry& registry,
                            uint8_t min_z_layer = 0);
};

struct LayerEntry {
  WidgetId id = kInvalidWidgetId;
  uint8_t z_layer = 0;
  bool modal = false;
  bool dismiss_on_outside = false;
  render::Rect content_bounds{};
  // Focus-restoration fields are managed internally by LayerStack::Push
};

class LayerStack {
 public:
  LayerStack(LayerEntry* storage, std::size_t capacity);
  void Clear();
  bool Push(const LayerEntry& entry, FocusManager* focus = nullptr, const HitRegistry* registry = nullptr);
  bool Pop(FocusManager* focus = nullptr, const HitRegistry* registry = nullptr);
  bool Remove(WidgetId id, FocusManager* focus = nullptr, const HitRegistry* registry = nullptr);

  std::size_t Count() const;
  bool Empty() const;
  const LayerEntry* Top() const;
  const LayerEntry* TopModal() const;
  const LayerEntry* FindById(WidgetId id) const;

  bool HasModal() const;
  uint8_t MinInteractiveZLayer() const;  // Pass to HitTest / FocusManager / PageContext::min_z_layer
  bool AcceptsLayer(uint8_t z_layer) const;
  bool ShouldDismissTopModal(const GestureEvent& gesture) const;
};
```

> **Contracts**: `LayerStack::Push` requires strictly increasing `z_layer`. `Pop`/`Remove` restores lower-layer focus along the `saved_focus_layer_id` chain. `ShouldDismissTopModal` verifies that both press and release of `kTap` occurred outside `content_bounds`.

---

## 5. Physics Animators, Snapshot Transitions & State Store

**Headers**:
* `#include "mooncake_ui/core/animator.h"`
* `#include "mooncake_ui/core/transition.h"`
* `#include "mooncake_ui/core/state_store.h"`

```cpp
struct SpringConfig { float stiffness = 180.0f, damping = 22.0f, rest_epsilon = 0.01f; };
struct SpringState {
  float value = 0.0f, velocity = 0.0f, target = 0.0f;
  bool active = false;
  void SetTarget(float new_target);
  void SnapTo(float new_value);
  bool Step(uint32_t dt_ms, const SpringConfig& config = {});
};

struct ScrollConfig {
  float deceleration = 6.0f, min_velocity = 5.0f, max_overscroll = 40.0f;
  SpringConfig bounce_spring{};
};
struct ScrollState {
  float offset = 0.0f, velocity = 0.0f, min_offset = 0.0f, max_offset = 0.0f;
  bool dragging = false, active = false;
  void SetRange(float min_val, float max_val);
  void BeginDrag();
  void DragBy(float delta, const ScrollConfig& config = {});
  void EndDrag(float release_velocity_px_per_sec);
  bool Step(uint32_t dt_ms, const ScrollConfig& config = {});
};

enum class TransitionKind : uint8_t {
  kNone = 0, kFade = 1, kSlideLeft = 2, kSlideRight = 3,
  kSlideUp = 4, kSlideDown = 5, kScaleFade = 6,
};
struct TransitionConfig {
  TransitionKind kind = TransitionKind::kSlideLeft;
  SpringConfig spring{};
  float scale_from = 0.92f;
  render::SampleMode sample = render::SampleMode::kBilinear;
  bool dither = false;
};
class SnapshotTransition {
 public:
  void Start(const TransitionConfig& config = {});
  bool Step(uint32_t dt_ms);
  void Cancel();
  void Finish();
  bool Active() const;
  float Progress() const;
  bool Compose(render::Canvas& canvas, uint32_t id_base, const render::Rect& viewport,
               const render::SurfaceView& from_snapshot, const render::SurfaceView& to_snapshot,
               uint32_t from_version = 0, uint32_t to_version = 0) const;
};

class UiStateStore {
 public:
  UiStateStore(WidgetStateSlot* storage, std::size_t capacity);
  void Clear();
  void BeginFrame(uint32_t frame_index);
  void PruneStale(uint32_t max_idle_frames = 1);
  WidgetStateSlot* GetOrCreate(WidgetId id);
  WidgetStateSlot* Find(WidgetId id);
  bool StepAll(uint32_t dt_ms, const SpringConfig& spring_cfg = {}, const ScrollConfig& scroll_cfg = {});
  bool HasActiveAnimations() const;  // Gate MCU sleep when idle
  std::size_t Count() const;
};
```

---

## 6. Headless Widget Behaviors

**Header**: `#include "mooncake_ui/core/behaviors.h"`

```cpp
struct ClickableConfig {
  WidgetId id = kInvalidWidgetId;
  render::Rect bounds{};
  bool enabled = true;
  uint32_t hold_confirm_ms = 0;  // >0 requires hold duration to fire confirmed
};
struct ClickableResult {
  bool pressed = false, focused = false, clicked = false, confirmed = false;
  float hold_progress = 0.0f;
};
ClickableResult UpdateClickable(const ClickableConfig& config, WidgetStateSlot* slot,
                                const InputEvent* input, const GestureEvent* gesture,
                                uint32_t dt_ms, bool is_focused);

struct ToggleableResult {
  bool checked = false, pressed = false, focused = false, changed = false;
  float visual_position = 0.0f;
};
ToggleableResult UpdateToggleable(const ClickableConfig& config, WidgetStateSlot* slot,
                                  const Binding<bool>& value, const InputEvent* input,
                                  const GestureEvent* gesture, uint32_t dt_ms, bool is_focused);

enum class Axis : uint8_t { kHorizontal = 0, kVertical = 1 };

struct RangeConfig {
  WidgetId id = kInvalidWidgetId;
  render::Rect bounds{};                    // Full logical track rect (normalization denominator)
  float min_value = 0.0f;
  float max_value = 100.0f;
  float step = 0.0f;
  Axis axis = Axis::kHorizontal;
  bool enabled = true;
  const render::Rect* hit_bounds = nullptr; // Optional visible hit rect; when non-null, strictly gates drag start
};
struct RangeResult {
  float value = 0.0f, normalized = 0.0f;
  bool dragging = false, focused = false, changed = false;
  bool committed = false, cancelled = false;
};
RangeResult UpdateRange(const RangeConfig& config, WidgetStateSlot* slot,
                        const Binding<float>& value, const InputEvent* input,
                        const GestureEvent* gesture, bool is_focused);
```

> **Contract**: If `RangeConfig::hit_bounds != nullptr` and points to an empty rect (e.g. clipped out of a `ScrollView`), `UpdateRange` never falls back to `bounds` and rejects pointer starts. Once dragging starts inside `*hit_bounds`, value normalization always uses the full logical `bounds`. `committed` and `cancelled` are mutually exclusive single-frame edge flags fired only when an active pointer drag transitions `dragging: true -> false` (`committed` on normal `kPointerUp`/`kDragEnd` release; `cancelled` on disable, invalid range, outside `kPointerDown`, or L3 modal/`ScrollView` preemption). `cancelled` never rolls back `value`.
