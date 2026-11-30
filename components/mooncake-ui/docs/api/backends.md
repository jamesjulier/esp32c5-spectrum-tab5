# Display & Simulation Backends API (`mcui::backend`)

> Namespace: `mcui::backend` · All backends implement `mcui::render::IDisplayBackend`. Board-specific MCU display/bus drivers are kept outside this repository; high-throughput targets should implement a dedicated `IDisplayBackend` in the host project.

---

## 1. M5GFX / LovyanGFX Adapter (`M5GfxBackend`)

**Header**: `#include "backends/m5gfx/m5gfx_backend.h"` (header-only, C++20 Concepts)

```cpp
struct M5GfxBackendConfig {
  uint8_t align_x = 1;
  uint8_t align_y = 1;
  bool use_dma = true;
  bool byte_swap_565 = true;  // true selects PixelFormat::kRgb565Swapped
  const render::IMaskSpanProvider* mask = nullptr;
  uint16_t* dma_staging_pixels = nullptr;
  std::size_t dma_staging_capacity_px = 0;
  uint16_t* dma_staging_pixels_alt = nullptr;
};

template <LgfxDisplayLike Device>
class M5GfxBackend : public render::IDisplayBackend {
 public:
  M5GfxBackend(Device& device, M5GfxBackendConfig config = {});

  render::DisplayCaps Caps() const override;
  void BeginFrame(const render::Rect& dirty_union) override;
  void WaitSurfaceReady(const render::Surface& surface) override;
  void Present(const render::Rect& area, const render::Surface& src) override;
  void EndFrame() override;
};
```

> **Performance & Integration Notes**:
> * Contiguous RGB565 input is sent directly. For strided input, a DMA-capable device with `use_dma` enabled packs up to `dma_staging_capacity_px / width` rows per transfer when the primary staging buffer fits at least one row. Otherwise it sends rows synchronously.
> * Supply DMA-accessible staging storage with `dma_staging_capacity_px` pixels in each buffer. Keep it separate from render surfaces and available through `EndFrame()`. An optional, separate alternate buffer lets CPU packing overlap the previous DMA transfer. A null alternate or an alternate equal to the primary uses a single buffer.
> * Each DMA dispatch waits for the previous transfer. The backend also waits before overwriting staging storage used by an in-flight transfer. `WaitSurfaceReady()` waits when the given surface starts at the active DMA buffer, and `EndFrame()` always finishes pending DMA.
> * For high-FPS QSPI/AMOLED panels, implement a host-side `IDisplayBackend` that disables the panel PSRAM framebuffer, uses dual internal-SRAM DMA strips, waits in `WaitSurfaceReady()` only when reusing an in-flight slot, and optionally integrates TE sync and trailing-DMA deferral (verifying slot reuse, idle poll, next-frame start, and teardown flush paths).
> * Keep panel bus, render target strips, and static opaque assets aligned on `PixelFormat::kRgb565Swapped`.

---

## 2. Zero-Dependency Headless Backend (`HeadlessBackend`)

**Header**: `#include "backends/headless/headless_backend.h"`

Used for native host unit tests, pixel-exact regression comparisons, dirty-rect overlays, and JSON diagnostics.

```cpp
class HeadlessBackend : public render::IDisplayBackend {
 public:
  explicit HeadlessBackend(render::DisplayCaps caps);

  render::DisplayCaps Caps() const override;
  void BeginFrame(const render::Rect& union_dirty) override;
  void Present(const render::Rect& area, const render::Surface& src) override;
  void EndFrame() override;

  const uint16_t* Framebuffer() const;
  std::size_t FramebufferPixelCount() const;
  uint32_t BeginFrameCount() const;
  uint32_t PresentCallCount() const;
  uint32_t EndFrameCount() const;
  std::size_t LastFrameDirtyRectCount() const;
  const render::Rect* LastFrameDirtyRects() const;

  bool SavePng(const char* path) const;
  bool SaveDirtyOverlayPng(const char* path) const;
  std::string ExportStatsJson(const render::FrameStats& stats,
                              uint32_t ignored_transform_cmds = 0) const;
};
```

Pass `Canvas::IgnoredTransformCount()` as the second argument to include the canvas diagnostic
count in `"ignored_transform_cmds"`. The field defaults to zero and follows `"full_frame"`
before `"dirty_rects"`.

---

## 3. Browser WASM Workbench Backend (`WasmBackend` & `ChannelBus`)

**Header**: `#include "backends/wasm/wasm_backend.h"`

Converts rendered frames into an RGBA8888 buffer for browser Canvas display and provides a bounded, zero-heap bidirectional `ChannelBus` for host/UI messaging.

```cpp
struct ChannelMessage {
  static constexpr std::size_t kMaxNameLen = 32;
  static constexpr std::size_t kMaxPayloadLen = 128;
  char name[kMaxNameLen]{};
  char payload[kMaxPayloadLen]{};
};

using ChannelHandler = void (*)(const char* payload, void* user_data);

class ChannelBus {
 public:
  static constexpr std::size_t kMaxHandlers = 16;
  static constexpr std::size_t kMaxOutboundQueue = 32;

  bool RegisterHandler(const char* name, ChannelHandler handler, void* user_data);
  bool DispatchInbound(const char* name, const char* payload) const;
  bool EmitOutbound(const char* name, const char* payload);
  bool PopOutbound(ChannelMessage& out);
  std::size_t OutboundCount() const;
};

class WasmBackend : public render::IDisplayBackend {
 public:
  explicit WasmBackend(render::DisplayCaps caps);

  const uint8_t* RgbaFramebuffer() const;
  std::size_t RgbaByteCount() const;
  std::size_t LastFrameDirtyRectCount() const;
  const render::Rect* LastFrameDirtyRects() const;
  std::string ExportStatsJson(const render::FrameStats& stats,
                              uint32_t ignored_transform_cmds = 0) const;

  ChannelBus& Channels();
  const ChannelBus& Channels() const;
};
```

`ExportStatsJson()` emits `"ignored_transform_cmds"` after `"full_frame"` and before
`"dirty_rects"`, matching the Headless backend. The count defaults to zero.
