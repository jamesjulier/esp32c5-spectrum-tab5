# L3 Declarative UI Kit API (`mcui::kit`)

> Namespace: `mcui::kit` · Depends on `mcui::core` and `mcui::render` · Default skin tokens and geometry are documented in [`docs/L3_DEFAULT_THEME.md`](../L3_DEFAULT_THEME.md).

---

## 1. Theme & Nine-Slice Skin

**Header**: `#include "mooncake_ui/kit/theme.h"`

```cpp
enum class MotionMode : uint8_t { kInherit = 0, kDisabled = 1, kEnabled = 2 };
enum class TextRole   : uint8_t { kTitle = 0, kBody = 1, kCaption = 2 };

struct NineSliceSurface {
  render::SurfaceView surface{};
  render::Rect src_rect{};
  render::NineSliceInsets insets{};
  render::SampleMode sample = render::SampleMode::kBilinear;
  render::BlendMode blend = render::BlendMode::kSrcOver;
  uint8_t opacity = 255;
  uint32_t content_version = 0;
  bool dither = false;
};

struct Theme {
  // Color tokens (RGB565-neutral grays by default)
  render::Color bg, surface, surface_pressed, accent, accent_muted;
  render::Color border, focus_ring, text_primary, text_secondary, disabled, on_accent;

  // Bitmap fonts & 5x7 fallback scales
  const render::BitmapFont* title_font = nullptr;
  const render::BitmapFont* body_font = nullptr;
  const render::BitmapFont* caption_font = nullptr;
  uint8_t title_scale = 2, body_scale = 1, caption_scale = 1;

  // Layout & default control dimensions
  int16_t radius = 8, padding = 10, gap = 8;
  int16_t button_height = 34, slider_height = 28;
  int16_t switch_width = 42, switch_height = 24;
  int16_t progress_height = 6, divider_thickness = 1;

  // Motion & optional nine-slice card background
  bool animate_widgets = false;
  core::SpringConfig motion_spring{};
  const NineSliceSurface* card_background = nullptr;

#if MCUI_RENDER_TTF
  const render::TtfFont* title_ttf = nullptr;
  const render::TtfFont* body_ttf = nullptr;
  const render::TtfFont* caption_ttf = nullptr;
  float title_ttf_size = 20.0f, body_ttf_size = 14.0f, caption_ttf_size = 12.0f;
#endif
};

Theme DefaultDarkTheme();
Theme DefaultLightTheme();
```

---

## 2. `PageContext`, `PageBuilder` & Layout Containers

**Header**: `#include "mooncake_ui/kit/builder.h"`

```cpp
struct PageContext {
  render::Canvas* canvas = nullptr;
  render::Rect viewport{};
  core::UiStateStore* state_store = nullptr;
  const core::HitRegistry* prev_hits = nullptr;
  core::HitRegistry* next_hits = nullptr;
  const core::FocusManager* focus = nullptr;
  const core::InputEvent* input = nullptr;
  const core::GestureEvent* gesture = nullptr;
  uint32_t dt_ms = 0;
  uint8_t z_layer = 0;
  const Theme* theme = nullptr;
  const StyleHooks* styles = nullptr;
  uint8_t min_z_layer = 0;            // Bind from L2 LayerStack::MinInteractiveZLayer()
  KitStateStore* kit_state = nullptr; // Managed state store for Roller / NumberFlow
  render::FrameArena* frame_arena = nullptr;
  core::WidgetId* seen_id_buffer = nullptr; // Optional caller-owned table for duplicate ID diagnostics
  std::size_t seen_id_capacity = 0;         // Slot count (any positive integer; 0 disables tracking)
};

struct PageDiagnostics {
  uint32_t dropped_cmds = 0;
  uint32_t dropped_hits = 0;
  uint32_t dropped_slots = 0;
  uint32_t duplicate_ids = 0;
  core::WidgetId last_duplicate_id = core::kInvalidWidgetId;
};
```

> **Diagnostics**: Duplicate `WidgetId` tracking is opt-in (zero stack overhead when `seen_id_buffer == nullptr` or `seen_id_capacity == 0`). When a caller supplies a buffer, `PageBuilder` clears it on construction (allowing sequential builders to reuse the same buffer) and tracks resolved IDs per frame (excluding `immediate_focus_reveal` measurement pre-passes). Any container/widget ID collision increments `duplicate_ids` and records `last_duplicate_id`.

### Containers & Scoped Overrides
```cpp
class PageBuilder {
 public:
  static constexpr std::size_t kMaxLayoutDepth = 16;

  explicit PageBuilder(const PageContext& context);
  ~PageBuilder();
  const PageDiagnostics& Diagnostics() const;
  const Theme& CurrentTheme() const;
  const StyleHooks& CurrentStyles() const;

  // RAII scoped theme, style, alpha-mask, and motion overrides
  void WithTheme(const Theme& theme, Fn&& body);
  void WithTheme(PatchFn&& patch, BodyFn&& body);  // patch takes Theme&
  void WithStyles(const StyleHooks& styles, Fn&& body);
  void WithAlphaMask(const render::AlphaMaskDesc* mask, Fn&& body);
  void WithAccent(render::Color accent, Fn&& body);
  void WithAccent(render::Color accent, render::Color on_accent, Fn&& body);
  void WithRadius(int16_t radius, Fn&& body);
  void WithMotion(bool enabled, Fn&& body);

  // Scoped ID stack
  bool PushId(const char* name);
  bool PushId(uint32_t index);
  bool PopId();

  // Background, spacing, and layout containers
  void ClearBackground();
  void Spacer(int16_t size);
  void VStack(const StackProps& props, Fn&& body);
  void HStack(const StackProps& props, Fn&& body);
  void ZStack(const StackProps& props, Fn&& body);
  void Card(const CardProps& props, Fn&& body);            // Supports nine-slice skin & content_mask
  void ScrollView(const ScrollViewProps& props, Fn&& body); // Viewport clip, culling, inertial scroll, auto-scroll to focus

  // Escape hatches back to L1/L2 (automatically scoped with ClipGuard & z_layer)
  render::Rect CustomCanvas(const CustomCanvasProps& props, Fn&& draw_fn);       // fn(Canvas&, Rect, WidgetId)
  render::Rect CustomInteractive(const CustomInteractiveProps& props, Fn&& fn);  // fn(Canvas*, const CustomInteraction&)
};
```

`PageContext::frame_arena` temporarily binds the supplied arena to the canvas during the `PageBuilder` lifetime. The destructor restores the previous binding. A null `frame_arena` inherits the current canvas binding. `PageBuilder` is neither copyable nor movable. Keep the arena storage valid through the frame's final replay, including after the builder is destroyed.

`ScrollViewProps::immediate_focus_reveal` defaults to `false`. Enable it to draw a newly focused child in view on the same frame as keyboard or encoder navigation. When the scroll has a state slot, focus is valid, and the scroll is neither dragging nor blocked by a modal layer, the builder runs the body once to measure layout and once for drawing and interaction. Keep the body declarative and put application effects in the interactive pass. The measurement pass skips the `CustomCanvas` draw callback and the `CustomInteractive` callback. Each callback keeps its normal visibility and dispatch behavior in the interactive pass.

External focus preserves the usual timing for gesture processing and range updates. A nested scroll measures its own subtree during the interactive pass if it has enabled `immediate_focus_reveal` and meets the same conditions.

During measurement, interactive widgets report default interaction results. Binding getters run during the interactive pass.

---

## 3. Built-In Widgets (14 Total)

**Header**: `#include "mooncake_ui/kit/style.h"` (includes `roller.h` and `number_flow.h`)

| Widget Method | Return Type | Key Props & Notes |
| :--- | :--- | :--- |
| `Label(LabelProps)` | `render::Rect` | `text`, `role`, `align`, `wrap`, `max_lines`, `ellipsis`; auto-heights across bitmap/TTF/fallback fonts, no 24-byte limit |
| `Image(ImageProps)` | `render::Rect` | `surface`, `src_rect`, `fit` (`kContain`/`kCover`/`kFill`/`kCenter`), `opacity`, `content_version` |
| `Backdrop(BackdropProps)` | `render::Rect` | `fallback_tint`; single-pass `EffectsPassStackBlur` when `MCUI_RENDER_EFFECTS` is enabled and `blur != nullptr`, otherwise falls back to `FillRect` |
| `Divider(DividerProps)` | `render::Rect` | Automatically horizontal or vertical based on parent stack |
| `ProgressBar(ProgressBarProps)` | `render::Rect` | `value` (0–1), optional spring `motion` |
| `ProgressArc(ProgressArcProps)` | `render::Rect` | `value` (0–1), `size`, `thickness`, optional spring `motion` |
| `Icon(IconProps)` | `render::Rect` | `AlphaMaskAsset* asset`, optional `color_override` |
| `Button(ButtonProps)` | `core::ClickableResult` | `label`, `variant` (`kSecondary`/`kPrimary`), `hold_confirm_ms` |
| `SegmentedControl(SegmentedControlProps)` | `SegmentedControlResult` | `options`, `option_count`, `Binding<int> selected`, `motion` |
| `ListItem(ListItemProps)` | `core::ClickableResult` | `title`, `subtitle`, `trailing_text`, `icon`, `show_chevron` |
| `Switch(SwitchProps)` | `core::ToggleableResult` | `Binding<bool> value`, `motion` |
| `Slider(SliderProps)` | `core::RangeResult` | `Binding<float> value`, `min_value`/`max_value`/`step`/`axis`; preserves full logical track range even when partially clipped by `ScrollView` |
| `Roller(RollerProps)` | `RollerResult` | Separate translation unit (dead-stripped if unused); inertial drag, snapping, bounded or `loop`, tap/key/encoder stepping |
| `NumberFlow(NumberFlowProps)` | `NumberFlowResult` | Separate translation unit (dead-stripped if unused); per-digit rolling slots, `precision`, `thousands_separator`, `prefix`/`suffix`, `stagger_ms`, `roll_crossfade` |

`NumberFlowProps::roll_crossfade` defaults to `true`. Set it to `false` to keep both glyphs at the digit slot's opacity, scaled by the configured color alpha, while they roll. Slots still fade in when added and fade out when removed.

---

## 4. L3 Managed State Store (`KitStateStore`)

**Headers**:
* `#include "mooncake_ui/kit/state_store.h"`
* `#include "mooncake_ui/kit/roller.h"`
* `#include "mooncake_ui/kit/number_flow.h"`

```cpp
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
  explicit KitStateStore(render::IAllocator* allocator = nullptr);  // nullptr uses default heap
  void Clear();
  void BeginFrame(uint32_t frame_index);
  void PruneStale(uint32_t max_idle_frames = 1);

  void* GetOrCreateRaw(core::WidgetId id, const KitStateOps& ops);
  void* FindRaw(core::WidgetId id, uint32_t type_tag);
  const void* FindRaw(core::WidgetId id, uint32_t type_tag) const;

  template <typename T>
  T* GetOrCreate(core::WidgetId id, const KitStateOps& ops);
  template <typename T>
  T* Find(core::WidgetId id, uint32_t type_tag);
  template <typename T>
  const T* Find(core::WidgetId id, uint32_t type_tag) const;

  RollerState* GetOrCreateRoller(core::WidgetId id);
  RollerState* FindRoller(core::WidgetId id);
  const RollerState* FindRoller(core::WidgetId id) const;
  NumberFlowState* GetOrCreateNumberFlow(core::WidgetId id);
  NumberFlowState* FindNumberFlow(core::WidgetId id);
  const NumberFlowState* FindNumberFlow(core::WidgetId id) const;
  bool HasActiveAnimations() const;
  std::size_t Count() const;
};
```

> **Contracts**:
> * If `RollerProps::state` / `NumberFlowProps::state` is `nullptr`, state is resolved automatically from `PageContext::kit_state`; if both are `nullptr`, the widget degrades cleanly to static rendering.
> * `Roller` and `NumberFlow` live in independent `.cc` units so unused widgets add zero binary size.

Use a unique, nonzero `type_tag` for each state type in a store. The built-ins reserve `core::HashId("mcui::kit::RollerState")` and `core::HashId("mcui::kit::NumberFlowState")`. Supply the storage size, power-of-two alignment, construction callback, and destruction callback. The default heap supports alignment up to `alignof(std::max_align_t)`. A supplied allocator handles requests for greater alignment. A null `is_active` callback makes the entry inactive for `HasActiveAnimations()`.

The store copies the descriptor and owns the resulting object. `FindRaw` checks the type tag and leaves the entry's last-used frame untouched. The typed wrappers cast the returned pointer, so callers must pair `T` with its descriptor or tag. Successful `GetOrCreateRaw` calls refresh the last-used frame. Reusing an ID with a different tag replaces its object after successful allocation and construction. Allocation failure leaves the existing object intact. Pruning, clearing, or successful replacement invalidates the affected pointers.

While a `KitStateOps` callback is running, `GetOrCreateRaw` on the same store returns `nullptr`. The store ignores reentrant `Clear`, `PruneStale`, `BeginFrame`, and move operations involving that store. `FindRaw` and `Count` remain available. `HasActiveAnimations` called from a callback returns `false` without invoking another activity callback.

---

## 5. Per-Widget Style Overrides (`StyleHooks`)

**Header**: `#include "mooncake_ui/kit/style.h"`

`StyleHooks` exposes function-pointer draw hooks for all 14 widgets plus `Card` and `Scrollbar`. Any `nullptr` hook falls back to the built-in default style. Apply page-wide via `PageContext::styles` or locally via `PageBuilder::WithStyles(...)`.

```cpp
struct StyleHooks {
  void (*draw_card)(...);
  void (*draw_label)(...);
  void (*draw_divider)(...);
  void (*draw_progress_bar)(...);
  void (*draw_progress_arc)(...);
  void (*draw_button)(...);
  void (*draw_switch)(...);
  void (*draw_slider)(...);
  void* user_data = nullptr;
  void (*draw_icon)(...);
  void (*draw_list_item)(...);
  void (*draw_scrollbar)(...);
  void (*draw_segmented)(...);
  void (*draw_image)(...);
  void (*draw_backdrop)(...);
  void (*draw_roller)(...);
  void (*draw_number_flow)(...);
};

// Derive stable sub-command DrawIds inside custom StyleHooks:
constexpr uint32_t SubDrawId(core::WidgetId widget_id, uint32_t slot);
```
