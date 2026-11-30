# mooncake-ui L1 rendering engine reference (`mcui::render`)

* Target module: `mcui::render` (L1 standalone 2D compositing rendering engine)
* Related docs: [`docs/ARCHITECTURE.md`](ARCHITECTURE.md) (three-layer architecture), [`AGENTS.md`](../AGENTS.md) (coding and compliance rules), [`docs/DEVELOPMENT.md`](DEVELOPMENT.md) (build and simulation)

## 1. Scope and engineering principles

`mcui::render` (L1) is a standalone, orthogonally composable 2D graphics engine for embedded C++20 targets. It contains no UI widgets, gestures, or application-state types:

* Standalone delivery: applications can ship gauges, boot animations, vector motion, frosted overlays, multi-line text cards, photo or GIF viewers, and high-FPS custom visuals using L1 alone.
* Orthogonal composition: transforms, vector geometry, paint shaders, blend modes, general-purpose alpha masks, offscreen targets, and post-processing filters combine independently to match hardware and frame-rate budgets.
* Broad embedded color-display support: built with zero OS dependencies for color displays on MCUs (ESP32, ESP32-S3, ESP32-P4, RP2350, STM32H7 using RGB565, premultiplied ARGB8888, Alpha8, internal-SRAM dual-strip async DMA, and optional PSRAM), Embedded Linux single-board computers (such as Raspberry Pi driving `SDL2`, `fbdev`, or `DRM/KMS` with little-endian `kArgb8888`/`kRgb565`), and host desktop or browser simulation (`backends/headless/`, `backends/wasm/`). The repository ships `m5gfx/`, `headless/`, and `wasm/` built-in backends and does not bundle Raspberry Pi examples; L1 does not compromise its architecture for 1-bit monochrome displays.

### Five engineering principles

1. Zero implicit heap on hot paths, explicit domain allocation for setup and convenience layers. Per-frame recording, `PrepareFrame`, strip replay, rasterization, and GIF playback perform zero implicit heap allocations. Across all 128 feature-flag combinations, `libmcui_render.a` and `libmcui_core.a` contain zero implicit heap allocation symbols (`malloc`, `calloc`, `realloc`, `free`, and `operator new` are all 0; compiler-emitted deleting destructors on virtual base classes may retain an uncalled `operator delete` reference). Initialization, asset loading, and managed convenience types (`FrameArena`, `OwnedSurface`, `OwnedPath`, `GifPlayer`) allocate by domain through an externally injected `IAllocator` (a header-only `StdHeapAllocator` is provided separately).
2. Stable IDs and value-hash diffing prevent pointer dereferencing and false redraws. `DrawIdGen` generates scope-stable integer hashes, and managed resources maintain automatic version counters. `DisplayList::TryPush` distinguishes `kFull` from `kDuplicateId`. `DrawCmdContentEquals` and `EqualPaint` compare value hashes (`paint_hash`, `alpha_mask_hash`, `text_hash`) and presence flags rather than dereferencing prior-frame descriptor pointers, so unchanged descriptors moved to a new address still return `RenderStatus::kIdle`.
3. Minimal invariant comments. Following `AGENTS.md` §3.1, non-`examples/` code avoids redundant comments, TODOs, and commented-out code, allowing only 1-2 verifiable sentences beside non-obvious math conventions, lifetime boundaries, or hardware synchronization points.
4. Physical stripping across 7 independent module flags and a permissive license allowlist. CMake, ESP-IDF `Kconfig`, and PlatformIO (`library.json` + `tools/pio_build.py`) physically exclude disabled optional modules with zero residual symbols. Every bundled third-party source file is audited in `third_party/THIRD_PARTY_LICENSES.md` and restricted to MIT, Apache-2.0, BSD, Zlib, or Public Domain.
5. Pragmatic 2D hardware and SIMD acceleration without chip lock-in. The core library contains no chip drivers or platform assembly. Instead, `IRasterizer` exposes `FinishSurface(const Surface&)` for full decorators, and `SoftwareRasterizer::SetAccelerator(IBlitFillAccelerator*)` provides an optional fine-grained fill/blit delegation hook so synchronous SIMD or asynchronous 2D peripherals (PPA, DMA2D, PXP) can accelerate primitives without rewriting clipping or rounded-rect decomposition.

## 2. Six-dimensional orthogonal pipeline and dataflow

`mcui::render` models 2D drawing across **6 orthogonal dimensions**:

```text
Output = Geometry / Source  (Rect / RoundRect / Line / Arc / Text / TextLayout / Blit / NineSlice / Path / Image / GIF)
       x Affine Transform   (Matrix2D stack: Translate / Rotate / Scale / Skew)
       x Paint Source       (Solid / LinearGradient / RadialGradient / ConicGradient / SurfacePattern)
       x Blend Mode         (SrcOver / Src / Add / Multiply / Screen / DstIn / SrcIn)
       x Clip & Mask        (ClipRect stack / Core general-purpose Alpha8 mask AlphaMaskDesc)
       x Offscreen & Filter (RenderToSurface + CustomPixelPass / Filter utilities)
```

```text
+-----------------------------------------------------------------------------+
|  Application / L2 & L3                                                      |
|  Canvas API (ClipGuard scopes: Clip / Layer / Transform / Quality / Mask)   |
|  Utilities: IAllocator / FrameArena / OwnedSurface / DrawIdGen / TextLayout |
+--------------------------------------+--------------------------------------+
                                       | Record fixed-capacity DisplayList + frame descriptors
                                       v
+-----------------------------------------------------------------------------+
|  DisplayList (exact TryPush status) + content_version & value-hash snapshot |
+--------------------------------------+--------------------------------------+
                                       | Frame-to-frame diff (O(N) steady fast path / mask & filter propagation)
                                       v
+-----------------------------------------------------------------------------+
|  DirtyTracker  -->  Compositor (returns RenderStatus + FrameStats)          |
|    - kDirectBuffer   : Direct dirty-rect rendering to target buffer         |
|    - kPartialStrip   : Dual-SRAM async DMA strips + tight narrow-rect pack  |
|    - RenderToSurface : Explicit offscreen target (blocks read/write alias)  |
+--------------------------------------+--------------------------------------+
                                       | Pre-flight PrepareFrame + Z-order occlusion cull + replay
                                       v
+-----------------------------------------------------------------------------+
|  Core Rasterizer + 7 Independent Optional Modules (128 combos, 0 heap syms) |
|  +------------------+ +------------------+ +----------------+ +-----------+ |
|  | Core Fast 2D     | | MCUI_RENDER_     | | MCUI_RENDER_   | | 4 Codecs  | |
|  | RGB565/Swapped   | | VECTOR           | | EFFECTS        | | QOI / PNG | |
|  | Premul ARGB8888  | | SVG 1.1 / Owned  | | Add/Mul/Screen | | JPEG / GIF| |
|  | Alpha8 / 9-Slice | | Dash & TrimPath  | | DstIn / SrcIn  | | ReadStream| |
|  | TextLayout / Mask| | ConicGradient    | | StackBlur/Pass | | HeaderPrb | |
|  |                  | |                  | | DropShadow     | | GifPlayer | |
|  +------------------+ +------------------+ +----------------+ +-----------+ |
|  | MCUI_RENDER_TTF  : stb_truetype 2-phase collect + frame-pinned LRU +     |
|  |                    TextTtfN ellipsis                                     |
|  +------------------------------------------------------------------------+ |
+--------------------------------------+--------------------------------------+
                                       | BeginFrame / WaitSurfaceReady / Present / EndFrame
                                       v
+-----------------------------------------------------------------------------+
|  IDisplayBackend (M5GfxBackend / Headless / WASM / custom DMA or Linux HAL) |
+-----------------------------------------------------------------------------+
```

## 3. Core architecture (zero optional flag dependencies)

### 3.1 Multi-format `Surface`, premultiplied alpha, and single-pass quantization

* Four pixel formats (`types.h`, `surface.h`):
  * `kRgb565` and `kRgb565Swapped` (2 B/px): default direct UI output path. Supports 4x4 Bayer ordered dithering keyed to absolute device coordinates `(x, y)` with quantization applied before byte-swapping, preventing banding seams across strips and dirty rects.
  * `kArgb8888` (4 B/px): strictly premultiplied alpha for transparent offscreen compositing, drop shadows, and high-precision bilinear sampling.
  * `kAlpha8` (1 B/px): single-channel coverage and mask surface for general-purpose `Alpha8` masking, TTF glyph atlases, and single-channel shadows.
* Safety boundaries: writable `Surface` is separated from read-only `SurfaceView`. `ByteRange` and `ByteSpan` overlap checks block read/write memory aliasing across `RenderToSurface`, image codecs, and filters.

### 3.2 Layered memory convenience utilities and L1 stable IDs

* `IAllocator` and `StdHeapAllocator` (`allocator.h`, `std_allocator.h`): supports `MemoryDomain` (`kDefault`, `kPsramPreferred`, `kPsramRequired`, `kDmaSram`), alignment requests, and overflow-safe helpers (`CheckedMulSize`, `CheckedAddSize`). `StdHeapAllocator` rejects unsatisfiable `kPsramRequired` and `kDmaSram` requests and stays outside core static archives.
* `FrameArena` (`frame_arena.h`): single bounded linear buffer (caller static storage or one-shot allocation via `IAllocator`) restricted to trivially destructible types. Provides `Alloc<T>`, `CopyBytes`, `CopyString`, `Checkpoint`, `Rollback`, `PeakBytes`, and an explicit `Reset()` called by the application after the frame's final replay.
* `OwnedSurface` (`owned_surface.h`): wraps an offscreen `Surface` lifetime with a non-zero monotonic version counter (`RenderTo` increments automatically on `kOk`; direct external writes call `MarkDirty()`). Failed reallocations leave the previous surface intact.
* `DrawIdGen` and `DrawIdScopeGuard` (`draw_id.h`): pure 32-bit FNV-1a scope-stable ID generator with zero dependency on L2 `WidgetId`, so inserting or removing list entries leaves sibling IDs unchanged.

### 3.3 `DisplayList`, deterministic dirty tracking, and `Compositor` scheduling

* `DisplayList::TryPush` and O(1) open-addressing index: returns exact `PushStatus::kOk`, `kFull`, or `kDuplicateId`. Callers may attach a caller-supplied power-of-two `int32_t` index table strictly larger than `capacity` (or use `StaticDisplayList<N>`) for amortized O(1) `TryPush` and `FindIndexById` with zero heap allocation.
* `DirtyTracker`: takes an O(N) steady-frame fast path when command index and ID match, and tracks per-`z_layer` `old_index` monotonicity in `AddChanges()` to skip `AddOrderChanges()` on pure head/middle/tail insertions or deletions (amortized O(N) when both lists are indexed). Standard primitives with a non-empty `dirty_hint` and local content changes may emit only `dirty_hint`. When `dirty_hint` is empty, the command is vector/TTF/post-process (`UsesCompleteBounds`), or `content_version`, `blend_mode`, `dither`, or `alpha_mask` changes, `DirtyTracker` forces full old-and-new bounding-box invalidation plus bidirectional filter propagation.
* `Compositor` pre-flight validation and Ping-Pong swap: history table overflow (`curr.Count() > prev_.Capacity()`), vector or TTF scratch exhaustion during `PrepareFrame`, or Effects tile pre-flight failure all return `RenderStatus::kScratchExhausted` **before the first `BeginFrame` or `Present`** (zero hardware calls and zero partial-frame corruption). `Compositor::RenderFrameSwap(DisplayList&)` swaps equal-capacity `prev_` and `curr` buffers (and optional history index tables) in O(1) and clears `curr` for the next frame, eliminating per-frame `memmove`.
* Core rasterization fast paths and occlusion culling:
  * `Covers()` activates only when a command is opaque, uses `kSrcOver` or `kSrc`, has no active `Alpha8` mask, and fully covers the dirty rect. `kPartialStrip` packs narrow dirty rects tightly so backends can issue a single `pushImageDMA` synchronized on the underlying buffer base address; in `kDirectBuffer`, `M5GfxBackend` also supports optional single/dual DMA staging buffers (`dma_staging_pixels` / `dma_staging_pixels_alt`) to pack strided narrow dirty rects into async DMA bursts.
  * `DrawArc` computes inner and outer ring intervals per scanline to skip zero-coverage spans. Opaque, unstroked RGB565 and RGB565Swapped `DrawRoundRect` fills interior solid spans in bulk using a conservative coverage margin while keeping the exact SDF formula at edges, matching full-pixel SDF output bit-for-bit.

### 3.4 General-purpose `Alpha8` mask, transform stack, nine-slice, and text layout

* Core general-purpose `Alpha8` mask (`AlphaMaskDesc`, `Canvas::SetAlphaMask`):
  * The descriptor belongs to the caller or `FrameArena` and attaches at the top level of `DrawCmd` (`alpha_mask` + 64-bit `alpha_mask_hash`). `ClipGuard` is a lightweight state snapshot that must be paired explicitly with `canvas.ExitClipScope(guard)` to restore clip, transform, and mask state.
  * Applies to all standard primitives, blits, TTF text, and vector paths; `Canvas::Clear` always ignores the mask. When a mask is active, `Covers()` and the RGB565 direct-copy fast path in `DrawTranslatedSurface` disable automatically.
  * Unified pixel semantics: compute premultiplied source `S_raw`, then scale by mask coverage `m` (`0` outside the mask bounds) to obtain `S = Scale(S_raw, m)`. `kSrcOver` (as well as `kAdd`, `kMultiply`, and `kScreen`) leaves `dst` unchanged outside the mask and intersects command bounds with the mask rect at record time. `kSrc`, `kDstIn`, and `kSrcIn` do not intersect with the mask rect and clear `dst` cleanly outside the mask or where `m == 0`.
* 2D affine transform stack and atomic nine-slice: 8-level `Matrix2D` stack (`Canvas::PushTransform` / `PopTransform`, saved and depth-locked by `EnterClipScope` / `ExitClipScope`), plus `BlitSubSurface` and atomic `BlitNineSlice` (pre-checks all slots, IDs, and matrices; scales insets proportionally when the destination is smaller than their sum; applies per-patch bilinear `EdgeMode::kClamp` to eliminate dark seams along transparent borders).
* `Canvas::PushTransform` scope contract:
  * Full affine transforms (`Translate`, `Rotate`, `Scale`, `Skew`): `BlitSurface`, `BlitSubSurface`, `BlitTransform`, `BlitNineSlice`, `AlphaMaskTransform`, `FillPath` / `StrokePath` (`MCUI_RENDER_VECTOR`), and `CustomPixelPass` region bounds (`MCUI_RENDER_EFFECTS`).
  * Pure integer translations (`IsIntegerTranslation`): also applied automatically to the 8 core primitives (`FillRect`, `RoundRect`, `Line`, `Arc`, `Text`, `TextTtf` / `TextTtfN`, `Blit`, `AlphaMask`, and non-empty `dirty_hint`). Calling those 8 primitives under a non-translation affine transform increments `Canvas::IgnoredTransformCount()` (exposed in `HeadlessBackend` / `WasmBackend::ExportStatsJson` as `ignored_transform_cmds`) and submits untransformed coordinates.
  * Unaffected by the transform stack (stays in screen/device coordinates): `Clear`, clip rects (`SetClip`, `PushClip`, `EnterClipScope`), and `AlphaMaskDesc::origin` in `SetAlphaMask`.
* `Canvas` text safety and `FrameArena` ownership: binding an optional `FrameArena*` (`Canvas(..., arena)` / `SetFrameArena()`) deep-copies `TextTtf` / `TextTtfN` strings (preventing stack-buffer dangling pointers) and externalizes `Text` strings longer than 24 bytes inside `DrawCmd::payload.text` via an anonymous union with zero `sizeof(DrawCmd)` growth (diffed by length and 64-bit FNV-1a hash without dereferencing prior-frame pointers). Without a bound `FrameArena`, `Canvas::Text` truncates at UTF-8 codepoint boundaries and increments `TruncatedTextCount()`.
* Multi-line `TextLayout` (`text_layout.h`, `text_layout.cc`): zero-heap support for `kLeft`, `kCenter`, and `kRight` alignment, explicit `\n`, word and over-wide codepoint wrapping, `max_lines`, and `"..."` ellipsis. Bitmap fonts split UTF-8 safely across multiple `Canvas::Text` commands to bypass the 24-byte per-command inline limit.
* Single-pass `ReadStream` (`stream.h`): zero-heap, exception-free read-only stream interface and `MemoryReadStream` adapter paired with an internal bounded `BufferedStreamReader` that accumulates short reads, guards out-of-range return values, reports `CodecStatus::kIoError`, and supports `seek == nullptr`.

### 3.5 External 2D hardware acceleration contract (`IRasterizer::FinishSurface` & `IBlitFillAccelerator`)

* Single synchronization hook and 5 exact call sites: `IRasterizer` defines a default no-op `virtual void FinishSurface(const Surface&) {}` (symmetric with `IDisplayBackend::WaitSurfaceReady`). `Compositor` and `RenderToSurface` call it at all 5 write-then-read or present boundaries:
  1. End of `DrawTile` (before `Present`, covering `kDirectBuffer`, `kPartialStrip`, and regular Effects tiles).
  2. In `EffectsPlan::RenderTile` during `kCustomPass`, before `CopyPixels`.
  3. In `EffectsPlan::RenderTile`, before lending `center`.
  4. In `RenderToSurface` with Effects active, before completing a regular tile.
  5. In `RenderToSurface` without Effects, before completing the direct output path.
  `RenderStatus::kIdle` and `PrepareFrame` / `EffectsPlan::Prepare` pre-flight failures guarantee 0 calls.
* Fine-grained delegation via `IBlitFillAccelerator` (`SoftwareRasterizer::SetAccelerator`): callers can attach an optional `IBlitFillAccelerator*` (default `nullptr`, zero overhead) instead of subclassing `IRasterizer`. When no row mask, `Alpha8` mask, or dithering is active and the clipped rectangle fits without `int16_t` truncation, `SoftwareRasterizer` delegates `FillRectRaw`, `kFillRect`, the opaque interior solid block of `kRoundRect` (after CPU draws the mutually exclusive corners and borders), equivalent non-overlapping `kBlit`, and `kBlitSurface` (including `BlitNineSlice` patches) via `TryFillRect` / `TryBlitSurface`. Returning `false` falls back cleanly to software; `SoftwareRasterizer` automatically calls `accelerator->FinishSurface(target)` before any CPU write to `target` and forwards `SoftwareRasterizer::FinishSurface(target)`.
* Five-tuple view matching and three-party cache/ownership split: view equivalence compares `(BytesData(), width, height, EffectiveStrideBytes(), format)`. Idle views may complete in O(1) as a no-op; overlapping views must flush prior work before conflicting access, and required D-Cache invalidation must never be skipped.
  * Rasterizer owns source and old-destination visibility before launching 2D DMA, prevents stale dirty cache-line writeback on overwrite-only targets, and completes hardware wait plus D-Cache invalidate in `FinishSurface`.
  * Display backend owns display-DMA visibility and strip ownership return in `Present` and `WaitSurfaceReady`.
  * Caller owns exclusive writable access to the entry surface (`clear=false` requires prior pixel data to be CPU-readable).
* External decorator rules and strong postcondition: decorators must enqueue commands by value in fixed-capacity storage (never storing `&cmd`, because clear paths pass stack-temporary `DrawCmd` objects), forward `PrepareFrame`, call `FinishSurface` on the same `target` before falling back to `SoftwareRasterizer` to preserve strict draw order, and never round DMA or cache operations blindly up to cache-line multiples on derived `SubSurface` views or Effects dual-plane buffers. `CustomPixelPass` bypasses `IRasterizer::Draw`; callbacks that invoke hardware must synchronize before returning. Normal return from `void FinishSurface` guarantees a strong postcondition: pixels are accurate, CPU-readable, and hardware access has finished; unrecoverable partial-write failures must never pass silently to `Present`.

## 4. Seven independent optional extension modules

| Module flag | Sources & third-party deps (license) | Core mechanisms & key invariants |
| :--- | :--- | :--- |
| `MCUI_RENDER_VECTOR` | `vector_path.cc`, `vector_rasterizer.cc` (original MIT) | Single-precision `float` 8x sub-scanline coverage rasterizer (with fast equivalent integration for opposite-sign crossing pairs); `PathBuilder::AddSvgPath` full SVG 1.1 (including `A/a` 4-flag `<=90°` cubic splits, atomic rollback on syntax error without polluting `Overflowed()`) and managed `OwnedPath`; external `StrokePattern` (`Dash` + `TrimPath`, local-space arc length, closed wrap-around seam continuity, `kMaxDashIntervals = 4096`); `PrepareFrame` and `DrawVector` both intersect `cmd.bounds` with the visible clip so pre-flight width is a strict upper bound on replay width; `Paint` supports solid, linear, radial, `ConicGradient`, and pattern |
| `MCUI_RENDER_EFFECTS` | `effects.cc` (original MIT) | Extended blends `kAdd`, `kMultiply`, `kScreen`, `kDstIn`, `kSrcIn`; zero-heap `FilterStackBlur`, `FilterColorMatrix`, absolute-coordinate `FilterNoiseOverlay`, explicit offscreen zero-pad `FilterDropShadow` (positive, negative, and out-of-bounds offsets, `kAlpha8`/`kArgb8888` sources, three-way non-overlap checks); `Canvas::CustomPixelPass` (read-only snapshot + isolated center output, O(1) `validate_only` pre-flight, 2D padded tiling, and old-canvas snapshot protection for `RenderToSurface(clear=false)`) |
| `MCUI_RENDER_TTF` | `ttf_font.cc`, `third_party/stb/stb_truetype.h` (MIT/PD) | Table-only `loca` validation in `TtfFont::Init()` with lazy per-glyph `ValidGlyph()` on `TtfGlyphRun` / `BuildGlyphPath`; two-phase collection + frame-pinned LRU `TtfGlyphCache` and full-control `TtfScratch`; configurable `TtfOverflowPolicy` (default `kSkipGlyph` + `LastTtfDroppedGlyphs()` to avoid whole-frame blackouts, or `kStrictFail`); explicit-length `Canvas::TextTtfN` + `trailing_ellipsis_dots`; enables `BuildGlyphPath` when combined with `MCUI_RENDER_VECTOR` |
| `MCUI_RENDER_CODEC_QOI` | `codec_qoi.cc` (original MIT) | `ProbeQoi`, `DecodeQoiToSurface` (three formats + Bayer dithering), `DecodeQoiStream` row-streaming decode |
| `MCUI_RENDER_CODEC_PNG` | `codec_png.cc`, `third_party/pngdec/` (Apache-2.0 + Zlib) | Memory-buffer and zero-`seek` single-pass `ReadStream` overloads; zero-scratch `ProbePngHeader` (reads up to the first `IDAT` without inflate) and strict full-stream `ProbePng`; per-chunk CRC32 checks; interlaced and 16-bit PNGs return `kUnsupportedFormat` |
| `MCUI_RENDER_CODEC_JPEG` | `codec_jpeg.cc`, `third_party/jpegdec/` (Apache-2.0) | Memory-buffer and zero-`seek` single-pass `ReadStream` overloads; zero-scratch `ProbeJpegHeader` (stops at `SOF0`/`SOF2` without entropy decode) and strict full-stream `ProbeJpeg`; `1/1`, `1/2`, `1/4`, `1/8` scaled decode plus Progressive `1/8` thumbnails |
| `MCUI_RENDER_CODEC_GIF` | `codec_gif.cc`, `third_party/animatedgif/` (Apache-2.0, pinned SHA `17a6a2e`) | Minimal LZW raw-row kernel + native L1 compositor (excludes `GIFPlayer.h` and `malloc`); supports GCT/LCT, transparent skip, 4-pass interlacing, Disposal 0/1/2/3, and wide-integer `delay_ms` (preserving `0`); four-part capacity query (`GifDisposalBackupBytes = GifCanvasBytes + width * height`), two-phase atomic commit against partial frames, and zero-allocation playback in `GifPlayer` |

## 5. Multi-ecosystem stripping, ABI, and hardware benchmarks

* Three-ecosystem stripping: CMake (`MCUI_RENDER_*`), ESP-IDF (`CONFIG_MCUI_RENDER_*`), and PlatformIO (`library.json` excludes all 7 module sources by default while `tools/pio_build.py` appends sources, include paths, and `Z_SOLO` + `Z_PREFIX` from `CPPDEFINES`) isolate all 7 flags physically. All **128/128 flag combinations** build with zero disabled symbols and zero implicit heap symbols.
* Header macro compatibility: public headers use `#if MCUI_RENDER_*`, supporting undefined macros, `-DMACRO`, `-DMACRO=1`, and PlatformIO `-DMACRO=0`.

### `sizeof(DrawCmd)` by platform

| Architecture | ALL OFF | VECTOR only | ALL ON |
| :--- | ---: | ---: | ---: |
| arm64 (64-bit) | 120 B | 168 B | 168 B |
| wasm32 (32-bit) | 104 B | 144 B | 144 B |
| ESP32 Xtensa (32-bit) | 104 B | 144 B | 144 B |

### Measured hardware footprint and performance

* **ESP-IDF 5.4 `esp32` (no PSRAM) footprint**: Flash (`.flash.text + .flash.rodata`) is **153,308 B** with ALL OFF and **269,868 B** with ALL ON; static RAM (`.data + .bss`) stays at **10,820 B** across all configurations (**0 B** delta).
* **M5Stack Core2 (ESP32 standard SPI panel, internal-SRAM dual strips)**:
  * Base L3 settings UI: **48.3-50.4 FPS**, **1.3-2.8 ms** per frame.
  * L3 settings UI + concurrent `72x24` GIF playback: **43.4-43.7 FPS**, **3.76 ms** median frame time, **214 KiB** free internal RAM.
  * 160 MHz `96x96` offscreen `ConicGradient` (with `atan2f`) delta vs solid fill: **+4.79 ms/frame**.
* **M5Stack Tab5 (ESP32-P4 360 MHz, 1280x720 MIPI-DSI, zero-fork PPA decorator in `examples/tab5_ppa_benchmark/`)**:
  * `fill_heavy` (`strict_exact`, bit-exact): full frame **4.19x** (55.6 -> 13.3 ms), dirty rect **4.12x** (18.4 -> 4.5 ms, **67.5 FPS**).
  * `srm_transform` orthogonal rotation (`strict_exact`, bit-exact): full frame **7.44x** (68.4 -> 9.2 ms), dirty rect **9.10x** (38.6 -> 4.2 ms, **133.7 FPS**).
  * `blit_blend` (`experimental_approx`, max 1/1/1 LSB): full frame **4.85x** (120.7 -> 24.9 ms), dirty rect **7.70x** (74.9 -> 9.7 ms, **50.2 FPS**).
  * `srm_transform` bilinear scaling (`experimental_approx`, max 1/1/1 LSB): full frame **78.68x** (1,044.2 -> 13.3 ms), dirty rect **100.98x** (1,018.1 -> 10.1 ms, **54.3 FPS**).
  * `mixed_ui_effects` dirty-rect bypass (`strict_exact`, bit-exact): **338.9 FPS**, **19.5 MB** free PSRAM, **545 KB** free internal SRAM.
