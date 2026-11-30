# L1 Memory, Streams & Utilities API (`mcui::render`)

> Namespace: `mcui::render` · Always enabled · Domain-aware allocation, frame-scoped bump arenas, versioned offscreen surfaces, stable draw IDs, and zero-`seek` sequential streams.

## 1. Domain-Aware Allocator (`IAllocator` & `StdHeapAllocator`)

**Headers**:
* `#include "mooncake_ui/render/allocator.h"`
* `#include "mooncake_ui/render/std_allocator.h"` (standalone header-only; not linked into core archives)

```cpp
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
  constexpr bool Valid() const;  // bytes > 0 and power-of-two alignment
};

constexpr bool CheckedAddSize(std::size_t a, std::size_t b, std::size_t& out);
constexpr bool CheckedMulSize(std::size_t a, std::size_t b, std::size_t& out);

class IAllocator {
 public:
  virtual ~IAllocator() = default;
  virtual void* Allocate(const AllocRequest& request) = 0;
  virtual void Deallocate(void* ptr, const AllocRequest& request) = 0;
};

class StdHeapAllocator final : public IAllocator { /* accepts kDefault and kPsramPreferred only */ };
```

> **Contract**: On MCUs such as ESP32, implement a platform `IAllocator` backed by `heap_caps_aligned_alloc` (`kDmaSram` → `MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA`, `kPsram*` → `MALLOC_CAP_SPIRAM`). `StdHeapAllocator` returns `nullptr` for `kPsramRequired` and `kDmaSram`.

---

## 2. Frame Bump Arena (`FrameArena`)

**Header**: `#include "mooncake_ui/render/frame_arena.h"`

Holds per-frame descriptors (`AlphaMaskDesc`, gradients, temporary path buffers, UTF-8 copies) with zero fragmentation.

```cpp
class FrameArena {
 public:
  FrameArena() = default;
  FrameArena(void* buffer, std::size_t capacity_bytes);  // Non-owning external buffer
  ~FrameArena();

  RenderStatus Init(IAllocator& allocator, std::size_t capacity_bytes,
                    std::size_t alignment = alignof(std::max_align_t),
                    MemoryDomain domain = MemoryDomain::kDefault);
  void Release();

  bool Valid() const;
  std::size_t CapacityBytes() const;
  std::size_t UsedBytes() const;
  std::size_t RemainingBytes() const;
  std::size_t PeakBytes() const;

  std::size_t Checkpoint() const;
  void Rollback(std::size_t checkpoint);
  void Reset();

  void* AllocRaw(std::size_t bytes, std::size_t alignment = alignof(std::max_align_t));
  template <typename T>
  T* Alloc(std::size_t count = 1);  // Requires std::is_trivially_destructible_v<T>
  void* CopyBytes(const void* src, std::size_t bytes,
                  std::size_t alignment = alignof(std::max_align_t));
  const char* CopyString(const char* str, std::size_t len);
};
```

> **Contract**: Call `FrameArena::Reset()` only **after** the final `Compositor::RenderFrame` / `RenderToSurface` of the frame has returned.

---

## 3. Versioned Offscreen Surface (`OwnedSurface`)

**Header**: `#include "mooncake_ui/render/owned_surface.h"`

```cpp
class OwnedSurface {
 public:
  OwnedSurface() = default;
  ~OwnedSurface();

  RenderStatus Create(IAllocator& allocator, int16_t width, int16_t height, PixelFormat format,
                      MemoryDomain domain = MemoryDomain::kPsramPreferred,
                      int32_t row_align_bytes = 0);
  void Destroy();

  bool Valid() const;
  Surface MutableSurface();
  SurfaceView View() const;
  uint32_t Version() const;
  void MarkDirty();  // Bump version after writing directly to MutableSurface()

  RenderStatus RenderTo(IRasterizer& rasterizer, const DisplayList& list,
                        Color clear_color = Color::FromHex(0, 0), bool clear = true,
                        const IMaskSpanProvider* mask = nullptr);
};
```

> **Contracts**:
> * `RenderTo()` increments `Version()` automatically when returning `RenderStatus::kOk`; pass `owned.Version()` as `content_version` to `Canvas::BlitSurface`.
> * Failed `Create()` calls leave any previously valid surface intact.
> * Cache only **low-frequency, compute-heavy** content (e.g. rotated dials or static vector backgrounds). Avoid caching large solid-color widgets in slow PSRAM.

---

## 4. Scoped Stable Draw IDs (`DrawIdGen`)

**Header**: `#include "mooncake_ui/render/draw_id.h"`

```cpp
class DrawIdGen {
 public:
  static constexpr std::size_t kMaxScopeDepth = 8;

  void Reset();
  bool PushScope(uint32_t scope_key);
  bool PushScope(const char* scope_name);
  bool PopScope();
  std::size_t Depth() const;

  uint32_t Id(uint32_t item_key, uint32_t part_key = 0) const;
  uint32_t Id(const char* item_name, uint32_t part_key = 0) const;
};

class DrawIdScopeGuard {
 public:
  DrawIdScopeGuard(DrawIdGen& gen, uint32_t scope_key);
  DrawIdScopeGuard(DrawIdGen& gen, const char* scope_name);
  ~DrawIdScopeGuard();
  bool Active() const;
};
```

---

## 5. Sequential Read Streams (`ReadStream` & `MemoryReadStream`)

**Header**: `#include "mooncake_ui/render/stream.h"`

Zero-heap, non-seeking sequential reader used by PNG, JPEG, and GIF codecs.

```cpp
struct ReadStream {
  using ReadFn = int32_t (*)(void* user_data, uint8_t* dst, std::size_t max_bytes);
  using SeekFn = bool (*)(void* user_data, std::size_t offset);

  ReadFn read = nullptr;  // >0 bytes read, 0 EOF, <0 I/O error
  SeekFn seek = nullptr;  // Optional; nullptr for strictly sequential sources
  void* user_data = nullptr;

  constexpr bool Valid() const;
  constexpr bool Seekable() const;
};

struct MemoryReadStream {
  const uint8_t* data = nullptr;
  std::size_t size = 0;
  std::size_t pos = 0;

  ReadStream AsStream(bool allow_seek = true);
};
```
