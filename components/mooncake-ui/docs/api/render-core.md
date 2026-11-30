# L1 Core Rendering & Compositing API (`mcui::render`)

> Namespace: `mcui::render` · Always enabled (no optional flags) · Zero implicit heap allocation on hot paths.

**Contents**: [1. Pixel Formats, Color & Geometry](#1-pixel-formats-color--geometry) · [2. 2D Affine Matrix](#2-2d-affine-matrix) · [3. Surfaces & Alpha Mask Descriptor](#3-surfaces--alpha-mask-descriptor) · [4. DisplayList, DirtyTracker & Canvas](#4-displaylist-dirtytracker--canvas) · [5. Bitmap Fonts & Multi-Line Text Layout](#5-bitmap-fonts--multi-line-text-layout) · [6. Compositor, Rasterizer & Display Backend](#6-compositor-rasterizer--display-backend)

## 1. Pixel Formats, Color & Geometry

**Header**: `#include "mooncake_ui/render/types.h"`

### Core Enums
```cpp
enum class PixelFormat : uint8_t {
  kRgb565 = 0,
  kRgb565Swapped = 1,  // Big-endian RGB565 for SPI/QSPI panels (zero CPU byte-swap)
  kArgb8888 = 2,       // Premultiplied alpha
  kAlpha8 = 3,
};

constexpr uint8_t BytesPerPixel(PixelFormat format);

enum class BlendMode : uint8_t {
  kSrcOver = 0,
  kSrc = 1,
  // Requires MCUI_RENDER_EFFECTS: kAdd, kMultiply, kScreen, kDstIn, kSrcIn
};

enum class SampleMode : uint8_t { kNearest = 0, kBilinear = 1 };
enum class EdgeMode : uint8_t { kTransparent = 0, kClamp = 1 };
enum class QualityHint : uint8_t { kSmooth = 0, kFast = 1 };

enum class RenderStatus : uint8_t {
  kOk = 0,
  kIdle = 1,
  kInvalidConfig = 2,
  kScratchExhausted = 3,
};
```

### Geometry, Color & Display Capabilities
```cpp
struct Point { int16_t x = 0; int16_t y = 0; };
struct Size  { int16_t width = 0; int16_t height = 0; };

struct Rect {
  int16_t x = 0;
  int16_t y = 0;
  int16_t width = 0;
  int16_t height = 0;

  constexpr bool Empty() const;
  constexpr int16_t Right() const;
  constexpr int16_t Bottom() const;
  constexpr int32_t Area() const;
  constexpr bool Intersects(const Rect& other) const;
  constexpr bool TouchesOrIntersects(const Rect& other) const;
  constexpr bool Contains(const Rect& other) const;
  constexpr Rect Intersect(const Rect& other) const;
  constexpr Rect Union(const Rect& other) const;
  constexpr Rect AlignTo(uint8_t align_x, uint8_t align_y, const Rect& bounds) const;
};

struct Color {
  uint8_t r = 0, g = 0, b = 0, a = 255;

  constexpr uint16_t ToRgb565() const;
  constexpr uint16_t ToRgb565Swapped() const;
  constexpr uint32_t ToPremulArgb8888() const;
  static constexpr Color FromPremulArgb8888(uint32_t premul);
  static constexpr Color FromRgb(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255);
  static constexpr Color FromHex(uint32_t rgb, uint8_t a = 255);
  static constexpr Color Lerp(Color from, Color to, float t);
};

struct NineSliceInsets { int16_t left = 0, top = 0, right = 0, bottom = 0; };
struct Span { int16_t x_min = 0, x_max = 0; constexpr bool Empty() const; };

class IMaskSpanProvider {
 public:
  virtual ~IMaskSpanProvider() = default;
  virtual Span RowSpan(int16_t y) const = 0;
};

struct DisplayCaps {
  int16_t width = 0;
  int16_t height = 0;
  uint8_t align_x = 1;
  uint8_t align_y = 1;
  PixelFormat format = PixelFormat::kRgb565;
  const IMaskSpanProvider* mask = nullptr;  // e.g. round-screen per-row active span LUT
};
```

> **Contract**: For SPI/QSPI panels, align `DisplayCaps::format`, strip `Surface::format`, and static opaque assets to `PixelFormat::kRgb565Swapped` to avoid per-pixel byte swapping in software blits.

`Color::Lerp` interpolates straight `r`, `g`, `b`, and `a` independently and rounds each channel to the nearest integer, with halves rounded up. It returns `from` for `t <= 0` or NaN, and `to` for `t >= 1`. The endpoint rules include negative and positive infinity, respectively.

---

## 2. 2D Affine Matrix

**Header**: `#include "mooncake_ui/render/matrix.h"`

```cpp
struct PointF { float x = 0.0f; float y = 0.0f; };

struct Matrix2D {
  float a = 1.0f, b = 0.0f, c = 0.0f, d = 1.0f, tx = 0.0f, ty = 0.0f;

  static constexpr Matrix2D Identity();
  static constexpr Matrix2D Translate(float dx, float dy);
  static constexpr Matrix2D Scale(float sx, float sy);
  static Matrix2D Rotate(float radians);
  static constexpr Matrix2D Multiply(const Matrix2D& lhs, const Matrix2D& rhs);

  constexpr bool IsIdentity() const;
  bool IsFinite() const;
  bool Invert(Matrix2D& out) const;
  constexpr PointF TransformPoint(PointF p) const;
  Rect TransformBounds(const Rect& rect) const;
};
```

---

## 3. Surfaces & Alpha Mask Descriptor

**Header**: `#include "mooncake_ui/render/surface.h"`

```cpp
struct ByteRange {
  std::uintptr_t begin = 0;
  std::uintptr_t end = 0;
  constexpr bool Empty() const;
  constexpr bool Overlaps(const ByteRange& other) const;
};

struct SurfaceView {
  const void* data = nullptr;
  int16_t width = 0;
  int16_t height = 0;
  int32_t stride_bytes = 0;
  PixelFormat format = PixelFormat::kRgb565;

  static SurfaceView FromSurface(const Surface& surface);
  static SurfaceView FromRgb565(const uint16_t* pixels, int16_t width, int16_t height,
                                int16_t stride_px, PixelFormat format = PixelFormat::kRgb565);
  static SurfaceView FromArgb8888(const uint32_t* pixels, int16_t width, int16_t height,
                                  int16_t stride_px);
  static SurfaceView FromAlpha8(const uint8_t* pixels, int16_t width, int16_t height,
                                int16_t stride_px);

  ByteRange ByteSpan() const;
  bool Valid() const;
  const uint8_t* RowBytes(int16_t y) const;
};

struct AlphaMaskDesc {
  SurfaceView mask{};  // Must be PixelFormat::kAlpha8
  Point origin{};      // Screen-space origin (unaffected by Canvas transform stack)
  uint32_t version = 0;
  constexpr bool Valid() const;
};

struct Surface {
  uint16_t* pixels = nullptr;
  int16_t width = 0;
  int16_t height = 0;
  int16_t stride_px = 0;
  PixelFormat format = PixelFormat::kRgb565;
  void* data = nullptr;
  int32_t stride_bytes = 0;

  static Surface FromBytes(void* data, int16_t width, int16_t height, int32_t stride_bytes,
                           PixelFormat format);
  static Surface FromArgb8888(uint32_t* pixels, int16_t width, int16_t height, int16_t stride_px);
  static Surface FromAlpha8(uint8_t* pixels, int16_t width, int16_t height, int16_t stride_px);

  uint8_t* BytesData() const;
  constexpr int32_t EffectiveStrideBytes() const;
  ByteRange ByteSpan() const;
  bool Valid() const;
  uint8_t* RowBytes(int16_t y) const;
  uint16_t* RowPtr(int16_t y) const;
  uint32_t* RowArgb8888(int16_t y) const;
  uint8_t* RowAlpha8(int16_t y) const;
  Surface SubSurface(const Rect& rect) const;
};
```

> **Contracts**:
> * `kArgb8888` pixels must be **premultiplied alpha**.
> * `AlphaMaskDesc` storage must remain alive until `Compositor::RenderFrame` / `RenderToSurface` completes; increment `AlphaMaskDesc::version` on in-place pixel mutations.

---

## 4. DisplayList, DirtyTracker & Canvas

**Headers**:
* `#include "mooncake_ui/render/display_list.h"`
* `#include "mooncake_ui/render/dirty_tracker.h"`
* `#include "mooncake_ui/render/canvas.h"`

### `DisplayList` & `DirtyConfig`
```cpp
enum class PushStatus : uint8_t { kOk, kFull, kDuplicateId };

class DisplayList {
 public:
  static constexpr std::size_t RecommendedIndexCapacity(std::size_t cmd_capacity);
  DisplayList() = default;
  DisplayList(DrawCmd* storage, std::size_t capacity);
  DisplayList(DrawCmd* storage, std::size_t capacity, int32_t* index_slots,
              std::size_t index_slot_capacity);
  DisplayList(const DisplayList& other) noexcept;
  DisplayList& operator=(const DisplayList& other) noexcept;
  DisplayList(DisplayList&& other) noexcept;
  DisplayList& operator=(DisplayList&& other) noexcept;

  void Clear();
  bool Push(const DrawCmd& cmd);
  PushStatus TryPush(const DrawCmd& cmd);
  std::size_t Count() const;
  std::size_t Capacity() const;
  const DrawCmd* Data() const;
  DrawCmd* MutableData();
  const DrawCmd* FindById(uint32_t id) const;
  int32_t FindIndexById(uint32_t id) const;
  bool HasIndex() const;
  void Swap(DisplayList& other) noexcept;
};

template <std::size_t N>
class StaticDisplayList {
 public:
  static constexpr std::size_t kIndexCapacity = DisplayList::RecommendedIndexCapacity(N);
  StaticDisplayList();
  StaticDisplayList(const StaticDisplayList&) = delete;
  StaticDisplayList& operator=(const StaticDisplayList&) = delete;
  DisplayList& List();
  const DisplayList& List() const;
  operator DisplayList&();
  operator const DisplayList&() const;
};

struct DirtyConfig {
  uint8_t max_rects = 8;
  uint8_t full_frame_threshold_percent = 65;
  uint32_t merge_overhead_px = 1024;
};
```

A list with command storage and a positive command capacity can use a caller-supplied index.
The index needs at least two slots, a power-of-two slot count, and strictly more slots than the
command capacity. Invalid or omitted slots leave `HasIndex()` false and queries use linear
lookup. `RecommendedIndexCapacity(N)` sizes a zero-heap index, and `StaticDisplayList<N>` embeds
both arrays. With an index, ID lookup and single-command insertion take amortized O(1).
`Clear()` resets the index along with the command count.

An indexed list borrows both arrays exclusively. Keep them alive while any list or compositor
borrows them, and keep recorded IDs stable even when editing other command fields through
`MutableData()`. A copy is a non-indexed shallow view of the same commands and cannot edit
storage while the indexed list holds the exclusive borrow. Clearing the copy leaves the
indexed list intact. A move transfers both borrows and empties the source. Self-assignment
preserves the list, and `Swap()` exchanges both borrows and command counts in O(1).

`DirtyTracker` skips pairwise order checks when matched commands keep their layer and relative
order within it. With both frame lists indexed, insertions and deletions under this condition
take amortized O(N). With either index absent, the frame diff can take O(N²) for ID lookup.

### `Canvas` State Stack & Drawing API
```cpp
struct AlphaMaskAsset {
  const uint8_t* data = nullptr;
  int16_t width = 0, height = 0, stride_bytes = 0;
  uint8_t bpp = 4;  // 1 / 4 / 8
};

class Canvas {
 public:
  static constexpr std::size_t kMaxClipStackDepth = 8;
  static constexpr std::size_t kMaxTransformStackDepth = 8;

  Canvas(DisplayList& list, const Rect& viewport, FrameArena* arena = nullptr);
  void SetFrameArena(FrameArena* arena);
  FrameArena* GetFrameArena() const;
  uint32_t TruncatedTextCount() const;
  uint32_t IgnoredTransformCount() const;

  // Layer, clip, transform, quality, and alpha-mask state
  void SetLayer(uint8_t z_layer);
  uint8_t Layer() const;
  void SetClip(const Rect& clip);
  void ResetClip();
  Rect Clip() const;
  bool PushClip(const Rect& clip);
  bool PopClip();
  ClipGuard EnterClipScope(const Rect& clip);
  void ExitClipScope(const ClipGuard& guard);
  bool PushTransform(const Matrix2D& matrix);
  bool PopTransform();
  Matrix2D Transform() const;
  void SetQuality(QualityHint quality);
  QualityHint Quality() const;
  bool SetAlphaMask(const AlphaMaskDesc* desc);
  void ClearAlphaMask();
  const AlphaMaskDesc* AlphaMask() const;

  // Core geometry & bitmap text
  bool Clear(uint32_t id, Color color);
  bool FillRect(uint32_t id, const Rect& rect, Color color, const Rect& dirty_hint = {});
  bool RoundRect(uint32_t id, const Rect& rect, int16_t radius, Color fill_color,
                 int16_t border_width = 0, Color border_color = {}, const Rect& dirty_hint = {});
  bool Line(uint32_t id, Point p0, Point p1, int16_t thickness, Color color,
            const Rect& dirty_hint = {});
  bool Arc(uint32_t id, Point center, int16_t radius, int16_t thickness, int16_t start_deg_10,
           int16_t end_deg_10, Color color, const Rect& dirty_hint = {});
  bool Text(uint32_t id, Point origin, const char* str, uint8_t scale, Color color,
            const Rect& dirty_hint = {});
  bool Text(uint32_t id, Point origin, const char* str, const BitmapFont& font, Color color,
            const Rect& dirty_hint = {});

  // Blits & masks
  bool Blit(uint32_t id, Point dst, const uint16_t* pixels, int16_t src_w, int16_t src_h,
            int16_t src_stride, bool opaque = true, const Rect& dirty_hint = {});
  bool AlphaMask(uint32_t id, Point dst, const uint8_t* mask_data, int16_t src_w, int16_t src_h,
                 int16_t src_stride_bytes, uint8_t bpp, Color color, const Rect& dirty_hint = {});
  bool AlphaMask(uint32_t id, Point dst, const AlphaMaskAsset& asset, Color color,
                 const Rect& dirty_hint = {});
  bool BlitSurface(uint32_t id, const SurfaceView& src, Point dst, uint32_t content_version = 0,
                   BlendMode blend = BlendMode::kSrcOver, bool dither = false,
                   const Rect& dirty_hint = {});
  bool BlitSubSurface(uint32_t id, const SurfaceView& src, const Rect& src_rect, Point dst,
                      uint32_t content_version = 0, BlendMode blend = BlendMode::kSrcOver,
                      bool dither = false, const Rect& dirty_hint = {});
  bool BlitNineSlice(uint32_t id_base, const SurfaceView& src, const Rect& src_rect,
                     const NineSliceInsets& insets, const Rect& dst_rect,
                     SampleMode sample = SampleMode::kBilinear, uint32_t content_version = 0,
                     BlendMode blend = BlendMode::kSrcOver, uint8_t opacity = 255,
                     bool dither = false);
  bool BlitTransform(uint32_t id, const SurfaceView& src, const Matrix2D& local_transform,
                     SampleMode sample = SampleMode::kBilinear, uint32_t content_version = 0,
                     BlendMode blend = BlendMode::kSrcOver, uint8_t opacity = 255,
                     bool dither = false, const Rect& dirty_hint = {},
                     EdgeMode edge_mode = EdgeMode::kTransparent);
  bool AlphaMaskTransform(uint32_t id, const SurfaceView& alpha8_src,
                          const Matrix2D& local_transform, Color color,
                          SampleMode sample = SampleMode::kBilinear, uint32_t content_version = 0,
                          BlendMode blend = BlendMode::kSrcOver, bool dither = false,
                          const Rect& dirty_hint = {});
};
```

> **Critical Invariants**:
> 1. **Unique Stable IDs**: Every command `id` within a `DisplayList` must be unique. Splitting rapidly changing digits into separate stable IDs drastically shrinks dirty rects.
> 2. **`Canvas::PushTransform` Scope Matrix**:
>    * **Transform-aware**: `BlitSurface`, `BlitSubSurface`, `BlitTransform`, `BlitNineSlice`, `AlphaMaskTransform`, `FillPath`/`StrokePath`, and `CustomPixelPass` bounds.
>    * **Integer translation**: `FillRect`, `RoundRect`, `Line`, `Arc`, both `Text` overloads, `TextTtf`/`TextTtfN`, `Blit`, and both `AlphaMask` overloads translate their coordinates and nonempty dirty hints. A dirty hint outside the coordinate range becomes empty, which restores bounds-based invalidation. Other affine transforms keep these commands at their supplied coordinates and increment the canvas's cumulative `IgnoredTransformCount()`.
>    * **Screen-space**: `Clear`, clip rects, and `AlphaMaskDesc::origin`.
> 3. **Text recording**. `Canvas::Text` stores up to 24 bytes inline. Without an arena, longer text is truncated at a UTF-8 code point boundary and increments the canvas's cumulative `TruncatedTextCount()`. With an arena, longer text is copied in full. `DrawBitmapTextLayout` handles wrapping, alignment, and ellipsis.
> 4. **In-Place Buffer Updates**: Increment `content_version` whenever mutating a `SurfaceView` in place so `DirtyTracker` invalidates the command.
> 5. **Paired `ClipGuard`**: Always pair `EnterClipScope` with `ExitClipScope` to restore clip, transform, layer, quality, and alpha-mask state.

Integer translation applies to L1 `Canvas` core primitives and their nonempty dirty hints.
L3 `PageBuilder` layout, widget clipping, and `HitRegistry` hit bounds use viewport device
coordinates. Use an identity canvas transform when calling `PageBuilder` and set the
`PageContext::viewport` origin to position the page.

With an arena bound, `TextTtf` and `TextTtfN` copy all input bytes for non-empty runs, so the caller can reuse the input buffer immediately after recording. Without an arena, those methods borrow the input through the last replay. A zero-length `TextTtfN` run can draw its trailing ellipsis without allocating arena storage.

Recording returns `false` when a required arena copy fails. Keep copied strings alive until the final replay of the frame, then reset the arena before recording the next frame. The dirty tracker compares the length and recorded hash of external strings, so resetting the arena between frames preserves idle detection for unchanged text.

When the absolute start-to-end angle difference is less than one turn, `Canvas::Arc` intersects the swept sector bounds, padded by two pixels for antialiasing, with the full-circle bounds. Full turns and empty intersections retain the full-circle bounds. The tighter bounds preserve the pixels of the recorded `kSrcOver` command, including when an `AlphaMaskDesc` or `IMaskSpanProvider` is active. If you use `DisplayList::MutableData()` to switch an arc with an `AlphaMaskDesc` to `kSrc`, `kDstIn`, or `kSrcIn`, set `DrawCmd::bounds` to the intended clearing region as part of that edit.

---

## 5. Bitmap Fonts & Multi-Line Text Layout

**Headers**:
* `#include "mooncake_ui/render/font.h"`
* `#include "mooncake_ui/render/text_layout.h"`

```cpp
enum class FontBpp : uint8_t { k1Bit = 1, k4Bit = 4 };

struct Glyph {
  uint32_t codepoint = 0;
  uint8_t width = 0, height = 0;
  int8_t x_offset = 0, y_offset = 0;
  uint8_t x_advance = 0;
  uint32_t bitmap_offset = 0;
};

struct BitmapFont {
  uint8_t line_height = 0;
  uint8_t baseline = 0;
  FontBpp bpp = FontBpp::k4Bit;
  const Glyph* glyphs = nullptr;
  uint16_t glyph_count = 0;
  const uint8_t* bitmap_data = nullptr;
  std::size_t bitmap_size = 0;

  const Glyph* FindGlyph(uint32_t codepoint) const;
  Size MeasureText(const char* utf8, std::size_t max_bytes) const;
};

enum class TextAlign : uint8_t { kLeft = 0, kCenter = 1, kRight = 2 };

struct TextLayoutOptions {
  int16_t max_width = 0;
  int16_t max_lines = 0;  // 0 = unlimited
  int16_t line_spacing = 0;
  TextAlign align = TextAlign::kLeft;
  bool ellipsis = true;
};

struct TextLayoutLine {
  std::size_t byte_offset = 0;
  std::size_t byte_length = 0;
  int16_t width = 0;
  int16_t y_offset = 0;
  bool truncated_ellipsis = false;
};

struct TextLayoutResult {
  std::size_t line_count = 0;
  Size bounds{};
  bool truncated = false;
  bool overflowed = false;
};

TextLayoutResult LayoutBitmapText(const char* utf8, std::size_t length, const BitmapFont& font,
                                  const TextLayoutOptions& options, TextLayoutLine* out_lines,
                                  std::size_t line_capacity);

bool DrawBitmapTextLayout(Canvas& canvas, DrawIdGen& id_gen, uint32_t item_key, const Rect& box,
                          const char* utf8, std::size_t length, const BitmapFont& font, Color color,
                          const TextLayoutOptions& options, TextLayoutResult* out_result = nullptr);
```

---

## 6. Compositor, Rasterizer & Display Backend

**Headers**:
* `#include "mooncake_ui/render/display_backend.h"`
* `#include "mooncake_ui/render/rasterizer.h"`
* `#include "mooncake_ui/render/software_rasterizer.h"`
* `#include "mooncake_ui/render/compositor.h"`

### Backend & Rasterizer Interfaces
```cpp
class IDisplayBackend {
 public:
  virtual ~IDisplayBackend() = default;
  virtual DisplayCaps Caps() const = 0;
  virtual void BeginFrame(const Rect& dirty_union) {}
  virtual void WaitSurfaceReady(const Surface& target) {}
  virtual void Present(const Rect& area, const Surface& src) = 0;
  virtual void EndFrame() {}
};

class IRasterizer {
 public:
  virtual ~IRasterizer() = default;
  virtual RenderStatus PrepareFrame(const DisplayList& list, const Rect& viewport);
  virtual void FillRectRaw(const Surface& target, const Point& target_origin,
                           const Rect& clip_screen, Color color,
                           const IMaskSpanProvider* mask) = 0;
  virtual void Draw(const Surface& target, const Point& target_origin, const Rect& clip_screen,
                    const DrawCmd& cmd, const IMaskSpanProvider* mask) = 0;
  virtual void FinishSurface(const Surface& target) {}  // HW 2D / DMA sync hook
};
```

### Optional fill and blit acceleration

```cpp
struct BlitSurfaceRequest {
  SurfaceView src{};
  Matrix2D transform = Matrix2D::Identity();
  uint8_t opacity = 255;
  BlendMode blend_mode = BlendMode::kSrcOver;
  SampleMode sample_mode = SampleMode::kNearest;
  EdgeMode edge_mode = EdgeMode::kClamp;
  Color tint_color{};
};

class IBlitFillAccelerator {
 public:
  virtual ~IBlitFillAccelerator() = default;
  virtual bool TryFillRect(const Surface& target, const Point& target_origin,
                           const Rect& clip_screen, Color color, BlendMode blend_mode);
  virtual bool TryBlitSurface(const Surface& target, const Point& target_origin,
                              const Rect& clip_screen, const BlitSurfaceRequest& request);
  virtual void FinishSurface(const Surface& target);
};

class SoftwareRasterizer : public IRasterizer {
 public:
  void SetAccelerator(IBlitFillAccelerator* accelerator);
  IBlitFillAccelerator* Accelerator() const;
  void FinishSurface(const Surface& target) override;
};
```

`SoftwareRasterizer` borrows the accelerator and defaults to `nullptr`. Complete pending work
on each submitted view before detaching or replacing the accelerator or releasing its storage.
The default `Try*` methods return `false`, and the default `FinishSurface` is a no-op.

`clip_screen` is a nonempty half-open rectangle in screen coordinates, clipped to the target.
Subtract `target_origin` to get local coordinates, including when drawing a strip. `TryFillRect`
paints that rectangle with the supplied straight color and blend mode. Raw fills use `kSrc`
with full alpha on RGB565 targets. A rounded rectangle with an opaque interior can send its
solid middle to the accelerator after the CPU paints the corners and border. A blit request
maps source coordinates to the screen with `transform`, limits writes to `clip_screen`, and
uses `tint_color` for Alpha8 sources. Preserve the software pixel semantics for every accepted
format, blend mode, and sampling mode. Extended blend modes are available with Effects enabled.

Row masks, alpha masks, dithering, and clips that cannot be represented without truncation use
the software path. Raw RGB565 blits also use software when source and target byte ranges overlap
or when drawing with alpha below 255 into an RGB565 target using `kSrcOver` or `kSrc`. For surface
blits with overlapping byte ranges, the accelerator may decline or implement overlap-safe output
with software-equivalent pixels.

A `true` result means the accelerator has accepted responsibility for producing the pixels in
submission order. A `false` result leaves the target unchanged by that request and queues no
work for it. For deferred work, copy request values and keep borrowed source pixels valid and
stable through completion. Identify each target view by `(BytesData(), width, height, EffectiveStrideBytes(),
format)`. `FinishSurface` completes work for that view and makes it CPU-visible. It is an O(1)
no-op for a view with no pending work or cache maintenance. The rasterizer calls it before
software writes, and the compositor calls it before consuming or presenting the view. Custom
callers of `Draw` or `FillRectRaw` must finish the submitted view before reading, reusing, or
accessing it through an overlapping view. Follow the existing DMA and cache ownership contract
when integrating a device. [L1 hardware acceleration contract](../L1_ARCHITECTURE.md)

### `Compositor` & Offscreen `RenderToSurface`
```cpp
enum class RenderMode : uint8_t {
  kDirectBuffer = 0,
  kPartialStrip = 1,
};

struct FrameStats {
  uint32_t cmd_count = 0;
  uint32_t dirty_rect_count = 0;
  uint32_t dirty_pixels = 0;
  uint32_t culled_cmds = 0;
  bool full_frame = false;
  RenderStatus status = RenderStatus::kOk;
  uint32_t replayed_pixels = 0;
};

struct CompositorConfig {
  RenderMode mode = RenderMode::kDirectBuffer;
  Surface primary_surface{};
  Surface secondary_surface{};  // Dual-strip async DMA buffer for kPartialStrip
  DrawCmd* prev_cmd_storage = nullptr;
  std::size_t prev_cmd_capacity = 0;
  Color clear_color = Color::FromHex(0x000000);
  DirtyConfig dirty_config{};
#if MCUI_RENDER_EFFECTS
  EffectsScratch effects_scratch{};
#endif
  int32_t* prev_cmd_index_slots = nullptr;
  std::size_t prev_cmd_index_capacity = 0;
};

class Compositor {
 public:
  Compositor(IDisplayBackend& backend, IRasterizer& rasterizer, const CompositorConfig& config);

  void Invalidate(const Rect& rect);
  void InvalidateAll();
  FrameStats RenderFrame(const DisplayList& curr);
  FrameStats RenderFrameSwap(DisplayList& curr);
#if MCUI_RENDER_EFFECTS
  std::size_t LastEffectsScratchPeakBytes() const;
#endif
};

RenderStatus RenderToSurface(IRasterizer& rasterizer, const Surface& target,
                             const DisplayList& list, Color clear_color = Color::FromHex(0, 0),
                             bool clear = true, const IMaskSpanProvider* mask = nullptr);
```

> **Contracts**:
> * **Display Ownership Handoff**: When a temporary overlay/app with its own `Compositor` releases the screen, call `InvalidateAll()` on the foreground `Compositor` to force a clean redraw even if its commands did not change.
> * **Atomic Preflight**: If history capacity or optional extension scratch is insufficient, `RenderFrame` returns `RenderStatus::kScratchExhausted` before the first `BeginFrame`/`Present` call.
> * **Frame Storage Exchange**. `RenderFrameSwap` returns `kOk` or `kIdle` only after it
>   completes normally and clears the input list. Distinct buffers with equal command capacity
>   exchange in O(1). An idle frame with equivalent commands just clears the input list.
>   Different capacities use the normal history copy path. The compositor invalidates history
>   as soon as the two command buffers have the same address, and that invalidation persists
>   if preflight ends the frame early. A successful swap call with aliased or absent history
>   storage requests a full redraw on the next frame.
> * **Extension Failures**. If rasterizer preparation, effects validation, or effects execution
>   returns `kIdle`, `RenderFrameSwap` reports `kInvalidConfig`. Failed swap calls preserve the
>   input commands, buffer, and index. An interruption during effects execution ends the
>   backend frame and requests a full redraw. `RenderFrame` forwards the extension status.
> * **History Index**. The history slots are optional and follow the same sizing rules as `DisplayList`. Both command arrays and their corresponding index arrays must outlive the compositor and the recording list because the buffers can alternate between them.
> * **HW 2D Decorators**: Custom `IRasterizer` wrappers must complete DMA waits and D-Cache invalidation inside `FinishSurface(target)` and must never retain `&cmd` pointers across calls.

### Minimal L1 Loop Example
```cpp
mcui::render::DrawCmd curr_cmds[64];
mcui::render::DrawCmd prev_cmds[64];
mcui::render::DisplayList list(curr_cmds, 64);
mcui::render::SoftwareRasterizer rasterizer;
mcui::render::Compositor compositor(backend, rasterizer, {
    .mode = mcui::render::RenderMode::kPartialStrip,
    .primary_surface = strip_a,
    .secondary_surface = strip_b,
    .prev_cmd_storage = prev_cmds,
    .prev_cmd_capacity = 64,
});

list.Clear();
mcui::render::Canvas canvas(list, {0, 0, width, height});
canvas.Clear(1, mcui::render::Color::FromHex(0x101010));
canvas.RoundRect(2, {20, 20, 160, 48}, 24, mcui::render::Color::FromHex(0xE8E8E8));
auto stats = compositor.RenderFrame(list);
```
