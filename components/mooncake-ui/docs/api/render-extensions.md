# L1 Optional Extensions API (`mcui::render`)

> Namespace: `mcui::render` · All 7 extensions are `OFF` by default (physically excluded, zero symbols). Enable independently via CMake (`-DMCUI_RENDER_*=ON`), ESP-IDF `Kconfig`, or PlatformIO `CPPDEFINES`.

**Contents**: [1. Vector Path Engine](#1-vector-path-engine-mcui_render_vector) · [2. Extended Blends, Filters & Post-Processing](#2-extended-blends-filters--post-processing-mcui_render_effects) · [3. Runtime TTF Fonts](#3-runtime-ttf-fonts-mcui_render_ttf) · [4. Image & GIF Codecs](#4-image--gif-codecs-mcui_render_codec_)

---

## 1. Vector Path Engine (`MCUI_RENDER_VECTOR`)

**Header**: `#include "mooncake_ui/render/vector.h"` (plus vector methods on `Canvas` and `SoftwareRasterizer`)

### Paths & Builders
```cpp
struct RectF { float left = 0, top = 0, right = 0, bottom = 0; constexpr bool Empty() const; };
enum class PathVerb : uint8_t { kMoveTo = 0, kLineTo = 1, kQuadTo = 2, kCubicTo = 3, kClose = 4 };

struct PathView {
  const PathVerb* verbs = nullptr;
  const PointF* points = nullptr;
  uint16_t verb_count = 0;
  uint16_t point_count = 0;
  constexpr bool Empty() const;
  bool Valid() const;
  RectF ComputeBounds() const;
};

class PathBuilder {
 public:
  PathBuilder() = default;
  PathBuilder(PathVerb* verbs, std::size_t verb_capacity, PointF* points,
              std::size_t point_capacity);

  void Clear();
  bool MoveTo(float x, float y);
  bool LineTo(float x, float y);
  bool QuadTo(float cx, float cy, float x, float y);
  bool CubicTo(float c1x, float c1y, float c2x, float c2y, float x, float y);
  bool Close();

  bool AddRect(float x, float y, float w, float h);
  bool AddRoundRect(float x, float y, float w, float h, float rx, float ry);
  bool AddCircle(float cx, float cy, float r);
  bool AddEllipse(float cx, float cy, float rx, float ry);
  bool AddPolygon(const PointF* pts, std::size_t count, bool close = true);
  bool AddSvgPath(const char* d, std::size_t length);
  bool AddSvgPath(const char* d);

  PathView View() const;
  bool Overflowed() const;
  std::size_t VerbCount() const;
  std::size_t PointCount() const;
};

class OwnedPath {
 public:
  RenderStatus Create(IAllocator& allocator, std::size_t verb_capacity, std::size_t point_capacity,
                      MemoryDomain domain = MemoryDomain::kDefault);
  RenderStatus CreateFromSvg(IAllocator& allocator, const char* d, std::size_t length,
                             MemoryDomain domain = MemoryDomain::kDefault);
  RenderStatus CreateFromSvg(IAllocator& allocator, const char* d,
                             MemoryDomain domain = MemoryDomain::kDefault);
  RenderStatus Reserve(IAllocator& allocator, std::size_t verb_capacity, std::size_t point_capacity,
                       MemoryDomain domain = MemoryDomain::kDefault);
  void Destroy();

  bool Valid() const;
  PathBuilder& Builder();
  PathView View() const;
  uint32_t Version() const;
  void MarkDirty();
};
```

### Stroke Styles, Dash/Trim & Paints
```cpp
enum class FillRule : uint8_t { kNonZero = 0, kEvenOdd = 1 };
enum class LineCap  : uint8_t { kButt = 0, kRound = 1, kSquare = 2 };
enum class LineJoin : uint8_t { kMiter = 0, kRound = 1, kBevel = 2 };
enum class SpreadMode : uint8_t { kClamp = 0, kRepeat = 1, kReflect = 2 };
enum class TileMode   : uint8_t { kClamp = 0, kRepeat = 1, kMirror = 2 };

struct StrokePattern {
  static constexpr std::size_t kMaxDashCount = 8;
  static constexpr std::size_t kMaxDashIntervals = 4096;
  float dashes[kMaxDashCount]{};
  uint8_t dash_count = 0;
  float dash_offset = 0.0f;
  float trim_start = 0.0f;
  float trim_end = 1.0f;
  float trim_offset = 0.0f;
};

struct StrokeStyle {
  float width = 1.0f;
  float miter_limit = 4.0f;
  LineCap cap = LineCap::kButt;
  LineJoin join = LineJoin::kMiter;
  const StrokePattern* pattern = nullptr;
};

struct GradientStop { float offset = 0.0f; Color color{}; };

struct LinearGradient {
  static constexpr std::size_t kMaxStops = 8;
  PointF p0{}, p1{};
  GradientStop stops[kMaxStops]{};
  uint8_t stop_count = 0;
  SpreadMode spread = SpreadMode::kClamp;
  Matrix2D local_transform = Matrix2D::Identity();
};

struct RadialGradient {
  static constexpr std::size_t kMaxStops = 8;
  PointF center{};
  float radius = 0.0f;
  GradientStop stops[kMaxStops]{};
  uint8_t stop_count = 0;
  SpreadMode spread = SpreadMode::kClamp;
  Matrix2D local_transform = Matrix2D::Identity();
};

struct ConicGradient {
  static constexpr std::size_t kMaxStops = 8;
  PointF center{};
  float start_angle_rad = 0.0f;
  float sweep_angle_rad = 2.0f * 3.14159265358979323846f;
  GradientStop stops[kMaxStops]{};
  uint8_t stop_count = 0;
  SpreadMode spread = SpreadMode::kClamp;
  Matrix2D local_transform = Matrix2D::Identity();
};

struct SurfacePattern {
  SurfaceView surface{};
  Matrix2D local_transform = Matrix2D::Identity();
  TileMode tile_x = TileMode::kClamp;
  TileMode tile_y = TileMode::kClamp;
  SampleMode sample_mode = SampleMode::kBilinear;
};

struct Paint {
  static constexpr Paint Solid(Color c);
  static constexpr Paint Linear(const LinearGradient* grad);
  static constexpr Paint Radial(const RadialGradient* grad);
  static constexpr Paint Pattern(const SurfacePattern* pat);
  static constexpr Paint Conic(const ConicGradient* grad);
};
```

### Canvas Recording & `VectorScratch`
```cpp
struct VectorScratch { void* data = nullptr; std::size_t size_bytes = 0; constexpr bool Valid() const; };

// Bind scratch on SoftwareRasterizer:
rasterizer.SetVectorScratch({scratch_buf, sizeof(scratch_buf)});
std::size_t peak = rasterizer.LastVectorScratchPeakBytes();

// Record on Canvas:
canvas.FillPath(id, path, paint, FillRule::kNonZero, local_transform, content_version, blend, opacity, dither, dirty_hint);
canvas.StrokePath(id, path, paint, stroke, local_transform, content_version, blend, opacity, dither, dirty_hint);
```

> **Contracts**:
> * Both `PrepareFrame` and `DrawVector` intersect `cmd.bounds` into the visible clip, guaranteeing that preflight scratch width is a strict upper bound for replay width. Insufficient scratch fails atomically with `RenderStatus::kScratchExhausted` before `BeginFrame`.
> * Gradient descriptors, path arrays, and `StrokePattern` pointers must outlive the frame's `RenderFrame` call (use `FrameArena`).

---

## 2. Extended Blends, Filters & Post-Processing (`MCUI_RENDER_EFFECTS`)

**Header**: `#include "mooncake_ui/render/effects.h"`

Enables `BlendMode::kAdd`, `kMultiply`, `kScreen`, `kDstIn`, and `kSrcIn`.

```cpp
struct EffectsScratch { void* data = nullptr; std::size_t size_bytes = 0; constexpr bool Valid() const; };

struct ColorMatrix {
  float m[20];
  static constexpr ColorMatrix Identity();
  static ColorMatrix BrightnessContrast(float brightness, float contrast);
  static ColorMatrix Saturation(float saturation);
};

struct PixelPassContext {
  SurfaceView input{};
  Rect input_rect{};
  Surface output{};
  Rect output_rect{};
  EffectsScratch scratch{};
  const void* user_data = nullptr;
  bool validate_only = false;
};

using PixelPassFn = RenderStatus (*)(const PixelPassContext& ctx);

struct StackBlurPassParams {
  uint16_t radius = 0;
  Color tint = Color::FromHex(0x000000, 0);
  uint8_t noise_amplitude = 0;
  uint32_t noise_seed = 0;
};

struct DropShadowParams {
  int16_t offset_x = 0, offset_y = 0;
  uint16_t blur_radius = 0;
  Color shadow_color = Color::FromHex(0x000000, 128);
  bool include_source = true;
};

std::size_t DropShadowScratchBytes(int16_t width, int16_t height, uint16_t blur_radius);
RenderStatus FilterDropShadow(const SurfaceView& src, const Surface& dst,
                              const DropShadowParams& params, EffectsScratch scratch);

std::size_t StackBlurScratchBytes(int16_t width, int16_t height, uint16_t radius, PixelFormat format);
RenderStatus FilterStackBlur(const Surface& surface, uint16_t radius, EffectsScratch scratch);
RenderStatus FilterColorMatrix(const Surface& surface, const ColorMatrix& matrix);
RenderStatus FilterNoiseOverlay(const Surface& surface, Point screen_origin, uint8_t amplitude,
                                uint32_t seed = 0);
RenderStatus EffectsPassStackBlur(const PixelPassContext& ctx);

// Record on Canvas (supply EffectsScratch in CompositorConfig or RenderToSurface):
canvas.CustomPixelPass(id, rect, &EffectsPassStackBlur, &params, params.radius, content_version, dirty_hint);
```

---

## 3. Runtime TTF Fonts (`MCUI_RENDER_TTF`)

**Header**: `#include "mooncake_ui/render/ttf.h"` (plus TTF overloads in `canvas.h`, `text_layout.h`, and `software_rasterizer.h`)

```cpp
enum class TtfOverflowPolicy : uint8_t { kSkipGlyph = 0, kStrictFail = 1 };
enum class TtfFailureReason : uint8_t {
  kNone = 0,
  kMissingCacheOrScratch = 1,
  kInvalidCommand = 2,
  kGlyphExceedsCell = 3,
  kCacheSlotsExhausted = 4,
  kScratchExhausted = 5,
};
struct TtfPrepareDiag {
  TtfFailureReason last_failure = TtfFailureReason::kNone;
  uint32_t glyph_index = 0;
  uint16_t glyph_width = 0;
  uint16_t glyph_height = 0;
  uint16_t cell_width = 0;
  uint16_t cell_height = 0;
  uint16_t size_px_x4 = 0;
};
struct TtfScratch { void* data = nullptr; std::size_t size_bytes = 0; constexpr bool Valid() const; };
struct TtfMetrics { int16_t ascent = 0, descent = 0, line_gap = 0, line_height = 0; };

class TtfFont {
 public:
  bool Init(const uint8_t* ttf_data, std::size_t ttf_size, uint32_t font_id,
            uint32_t font_version = 0);
  bool Valid() const;
  TtfMetrics Metrics(float size_px) const;
  float PixelHeightForEm(float em_px) const;
  int16_t MeasureTextWidth(const char* utf8, float size_px) const;
#if MCUI_RENDER_VECTOR
  bool BuildGlyphPath(uint32_t codepoint, float size_px, PathBuilder& out, PointF origin = {}) const;
#endif
};

class TtfGlyphCache {
 public:
  TtfGlyphCache(TtfGlyphSlot* slots, std::size_t slot_capacity, uint8_t* atlas_bytes,
                std::size_t atlas_bytes_capacity, uint16_t cell_width, uint16_t cell_height);
  bool Valid() const;
  void Clear();
  void BeginFrame();
  std::size_t UsedSlots() const;
  std::size_t PinnedSlots() const;
  uint32_t EvictionCount() const;
};

class SoftwareRasterizer : public IRasterizer {
 public:
  void SetTtfCache(TtfGlyphCache* cache, TtfScratch scratch);
  std::size_t LastTtfScratchPeakBytes() const;
  void SetTtfOverflowPolicy(TtfOverflowPolicy policy);
  TtfOverflowPolicy GetTtfOverflowPolicy() const;
  uint32_t LastTtfDroppedGlyphs() const;
  const TtfPrepareDiag& LastTtfDiag() const;
};

// Bind cache and scratch on SoftwareRasterizer:
rasterizer.SetTtfCache(&cache, {ttf_scratch_buf, sizeof(ttf_scratch_buf)});

// Record & multi-line layout:
canvas.TextTtf(id, origin, utf8, font, size_px, color, content_version, blend, dither, dirty_hint);
canvas.TextTtfN(id, origin, utf8, length, font, size_px, color, content_version, blend, dither,
                dirty_hint, trailing_ellipsis_dots);
DrawTtfTextLayout(canvas, id_gen, item_key, box, utf8, length, font, size_px, color, options,
                  content_version, blend, dither, out_result);
```

`TtfFont::Init()` validates the font tables and checks that `loca` offsets are non-decreasing and within `glyf`. The font borrows the original bytes. Keep them alive and unchanged while using the font. Glyph outlines are validated on demand. Text treats a malformed glyph as empty and preserves its advance. `BuildGlyphPath()` returns `false` and leaves the path builder unchanged for that glyph.

`size_px` is measured across the font's full ascent-to-descent pixel height (`ascent - descent`), not `em` height. When migrating `em`-sized typography (e.g. from LVGL TinyTTF or CSS), convert with `font.PixelHeightForEm(em_px)` (which returns `0.0f` for invalid inputs or uninitialized fonts). To align text to a target baseline `baseline_y`, pass `origin.y = baseline_y - font.Metrics(size_px).ascent` to `Canvas::TextTtf`.

The default `TtfOverflowPolicy::kSkipGlyph` skips individual glyphs that exceed cache cell or coordinate limits, encounter a cache fully pinned for the frame, or exhaust rasterization scratch. `LastTtfDroppedGlyphs()` counts these failures per `PrepareFrame()` call, including the first failure in strict mode, and `LastTtfDiag()` records the most recent failure's `TtfFailureReason`, glyph index, rasterized glyph size, cache cell size, and quantized `size_px_x4` under both policies. Both `PrepareFrame()` and `SetTtfCache()` reset the count, scratch peak, and `LastTtfDiag()`. `SetTtfCache()` preserves the policy. Invalid cache or scratch configuration (`kMissingCacheOrScratch`) and invalid TTF commands (`kInvalidCommand`) return `RenderStatus::kScratchExhausted` under either policy.

If `LastTtfDroppedGlyphs() > 0`, inspect `LastTtfDiag()` to distinguish an oversized glyph (`kGlyphExceedsCell`) from slot saturation (`kCacheSlotsExhausted`) or scratch exhaustion (`kScratchExhausted`), and record the affected region before the next preflight resets the diagnostics. When cache pressure eases and the original `DrawCmd` is unchanged, call `Compositor::Invalidate(rect)` or `Compositor::InvalidateAll()` to repaint the skipped text. Use `TtfOverflowPolicy::kStrictFail` when the entire frame must fail before drawing so it can be retried after capacity is restored.

---

## 4. Image & GIF Codecs (`MCUI_RENDER_CODEC_*`)

**Header**: `#include "mooncake_ui/render/codecs.h"`

### Common Types
```cpp
struct ImageInfo {
  int16_t width = 0;
  int16_t height = 0;
  uint8_t channels = 0;
  PixelFormat native_format = PixelFormat::kRgb565;
};

struct CodecScratch { void* data = nullptr; std::size_t size_bytes = 0; constexpr bool Valid() const; };

enum class CodecStatus : uint8_t {
  kOk = 0,
  kInvalidData = 1,
  kUnsupportedFormat = 2,
  kInvalidConfig = 3,
  kScratchExhausted = 4,
  kIoError = 5,
};

using DecodeRowCallback = bool (*)(int16_t y, const uint8_t* row_bytes, int16_t width,
                                   PixelFormat row_format, void* user_data);
```

### 4.1 QOI (`MCUI_RENDER_CODEC_QOI`)
```cpp
std::size_t QoiStreamScratchBytes(int16_t width, PixelFormat row_format);
CodecStatus ProbeQoi(const uint8_t* data, std::size_t size, ImageInfo& out_info);
CodecStatus DecodeQoiToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                               bool dither = false);
CodecStatus DecodeQoiStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                            CodecScratch scratch, DecodeRowCallback cb, void* user_data = nullptr,
                            bool dither = false);
```

### 4.2 PNG (`MCUI_RENDER_CODEC_PNG`)
```cpp
// Zero-scratch header-only probe (stops at first IDAT; consumes stream prefix)
CodecStatus ProbePngHeader(const uint8_t* data, std::size_t size, ImageInfo& out_info);
CodecStatus ProbePngHeader(ReadStream stream, ImageInfo& out_info);

// Strict full-stream probe & decode (memory and zero-seek ReadStream overloads)
std::size_t PngDecoderScratchBytes(int16_t max_width = 0);
std::size_t PngStreamDecoderScratchBytes(int16_t max_width = 0);
CodecStatus ProbePng(const uint8_t* data, std::size_t size, ImageInfo& out_info, CodecScratch scratch);
CodecStatus ProbePng(ReadStream stream, ImageInfo& out_info, CodecScratch scratch);
CodecStatus DecodePngToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                               CodecScratch scratch, bool dither = false);
CodecStatus DecodePngToSurface(ReadStream stream, const Surface& target, CodecScratch scratch,
                               bool dither = false);
CodecStatus DecodePngStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                            CodecScratch scratch, DecodeRowCallback cb, void* user_data = nullptr,
                            bool dither = false);
CodecStatus DecodePngStream(ReadStream stream, PixelFormat row_format, CodecScratch scratch,
                            DecodeRowCallback cb, void* user_data = nullptr, bool dither = false);
```

### 4.3 JPEG (`MCUI_RENDER_CODEC_JPEG`)
```cpp
enum class JpegScale : uint8_t { kFull = 0, kHalf = 1, kQuarter = 2, kEighth = 3 };

// Zero-scratch header-only probe (stops at SOF0/SOF2; consumes stream prefix)
CodecStatus ProbeJpegHeader(const uint8_t* data, std::size_t size, ImageInfo& out_info,
                            JpegScale scale = JpegScale::kFull);
CodecStatus ProbeJpegHeader(ReadStream stream, ImageInfo& out_info,
                            JpegScale scale = JpegScale::kFull);

// Strict full-stream probe & decode (memory and zero-seek ReadStream overloads)
std::size_t JpegDecoderScratchBytes(int16_t max_width = 0);
std::size_t JpegStreamDecoderScratchBytes(int16_t max_width = 0);
CodecStatus ProbeJpeg(const uint8_t* data, std::size_t size, ImageInfo& out_info,
                      CodecScratch scratch, JpegScale scale = JpegScale::kFull);
CodecStatus ProbeJpeg(ReadStream stream, ImageInfo& out_info, CodecScratch scratch,
                      JpegScale scale = JpegScale::kFull);
CodecStatus DecodeJpegToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                                CodecScratch scratch, JpegScale scale = JpegScale::kFull);
CodecStatus DecodeJpegToSurface(ReadStream stream, const Surface& target, CodecScratch scratch,
                                JpegScale scale = JpegScale::kFull);
CodecStatus DecodeJpegStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                             CodecScratch scratch, DecodeRowCallback cb, void* user_data = nullptr,
                             JpegScale scale = JpegScale::kFull);
CodecStatus DecodeJpegStream(ReadStream stream, PixelFormat row_format, CodecScratch scratch,
                             DecodeRowCallback cb, void* user_data = nullptr,
                             JpegScale scale = JpegScale::kFull);
```

> **Contracts**:
> * For file/Flash streams of unknown size, call `ProbePngHeader` / `ProbeJpegHeader` first, size buffers with `PngStreamDecoderScratchBytes(info.width)` / `JpegStreamDecoderScratchBytes(info.width)`, then reopen or `seek(0)` before decoding.
> * Adam7 interlaced PNG, 16-bit PNG, and Progressive JPEG (except `JpegScale::kEighth`) return `CodecStatus::kUnsupportedFormat`.

### 4.4 GIF (`MCUI_RENDER_CODEC_GIF`)
```cpp
struct GifInfo {
  int16_t width = 0, height = 0;
  Color background_color{};
  bool has_global_palette = false;
  bool has_background_color = false;
};

struct GifFrameInfo {
  uint32_t frame_index = 0;
  uint32_t delay_ms = 0;
  Rect frame_rect{};
  Rect dirty_rect{};
  uint8_t disposal_method = 0;
  bool has_transparency = false;
  bool interlaced = false;
};

enum class GifStepStatus : uint8_t {
  kFrameReady = 0, kEndOfStream = 1, kInvalidData = 2,
  kUnsupportedFormat = 3, kInvalidConfig = 4, kScratchExhausted = 5, kIoError = 6,
};

// Four-part memory sizing helpers
std::size_t GifDecoderScratchBytes(int16_t max_width = 0);
std::size_t GifCanvasBytes(int16_t width, int16_t height, PixelFormat format, int32_t row_align_bytes = 0);
std::size_t GifDisposalBackupBytes(int16_t width, int16_t height, PixelFormat format, int32_t row_align_bytes = 0);
std::size_t GifPlayerTotalBytes(int16_t width, int16_t height, PixelFormat format,
                                bool enable_disposal_backup, int32_t row_align_bytes = 0);

// Zero-heap low-level decoder
class GifDecoder {
 public:
  CodecStatus Open(ReadStream stream, CodecScratch scratch, GifInfo& out_info);
  CodecStatus BindCanvas(const Surface& canvas, CodecScratch disposal_backup = {},
                         bool dither = false, Color clear_color = Color::FromHex(0, 0));
  GifStepStatus DecodeNextFrame(GifFrameInfo& out_frame);
  CodecStatus Rewind();
  void Close();
};

// Managed player (allocates via IAllocator on Open; zero allocations during Step)
struct GifPlayerOptions {
  PixelFormat format = PixelFormat::kArgb8888;
  MemoryDomain canvas_domain = MemoryDomain::kPsramPreferred;
  MemoryDomain scratch_domain = MemoryDomain::kDefault;
  bool enable_disposal_backup = false;
  bool dither = false;
  Color clear_color = Color::FromHex(0, 0);
  int32_t row_align_bytes = 0;
};

class GifPlayer {
 public:
  CodecStatus Open(IAllocator& allocator, ReadStream stream, const GifPlayerOptions& options = {});
  void Close();
  bool Valid() const;
  const GifInfo& Info() const;
  SurfaceView View() const;
  uint32_t Version() const;
  const GifFrameInfo& LastFrame() const;
  GifStepStatus Step(GifFrameInfo* out_frame = nullptr);
  CodecStatus Rewind();
};
```
