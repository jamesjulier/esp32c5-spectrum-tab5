#pragma once

#include "mooncake_ui/render/allocator.h"
#include "mooncake_ui/render/compositor.h"

namespace mcui::render {

class OwnedSurface {
 public:
  OwnedSurface() = default;
  ~OwnedSurface();

  OwnedSurface(const OwnedSurface&) = delete;
  OwnedSurface& operator=(const OwnedSurface&) = delete;
  OwnedSurface(OwnedSurface&& other) noexcept;
  OwnedSurface& operator=(OwnedSurface&& other) noexcept;

  RenderStatus Create(IAllocator& allocator, int16_t width, int16_t height, PixelFormat format,
                      MemoryDomain domain = MemoryDomain::kPsramPreferred,
                      int32_t row_align_bytes = 0);
  void Destroy();

  bool Valid() const;
  Surface MutableSurface();
  SurfaceView View() const;
  uint32_t Version() const;
  void MarkDirty();

  RenderStatus RenderTo(IRasterizer& rasterizer, const DisplayList& list,
                        Color clear_color = Color::FromHex(0, 0), bool clear = true,
                        const IMaskSpanProvider* mask = nullptr);

 private:
  Surface surface_{};
  IAllocator* allocator_ = nullptr;
  AllocRequest request_{};
  uint32_t version_ = 0;
};

}
