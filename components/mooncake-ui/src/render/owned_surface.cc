#include "mooncake_ui/render/owned_surface.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace mcui::render {

OwnedSurface::~OwnedSurface() { Destroy(); }

OwnedSurface::OwnedSurface(OwnedSurface&& other) noexcept { *this = std::move(other); }

OwnedSurface& OwnedSurface::operator=(OwnedSurface&& other) noexcept {
  if (this != &other) {
    Destroy();
    surface_ = std::exchange(other.surface_, {});
    allocator_ = std::exchange(other.allocator_, nullptr);
    request_ = std::exchange(other.request_, {});
    version_ = std::exchange(other.version_, 0);
  }
  return *this;
}

RenderStatus OwnedSurface::Create(IAllocator& allocator, int16_t width, int16_t height,
                                  PixelFormat format, MemoryDomain domain,
                                  int32_t row_align_bytes) {
  const std::size_t pixel_bytes = BytesPerPixel(format);
  if (width <= 0 || height <= 0 || pixel_bytes == 0 || row_align_bytes < 0) {
    return RenderStatus::kInvalidConfig;
  }
  const auto row_align = static_cast<std::size_t>(row_align_bytes);
  if (row_align != 0 && (row_align & (row_align - 1)) != 0) {
    return RenderStatus::kInvalidConfig;
  }
  const std::size_t alignment = std::max(pixel_bytes, row_align);
  const std::size_t row_bytes = static_cast<std::size_t>(width) * pixel_bytes;
  const std::size_t stride = (row_bytes + alignment - 1) & ~(alignment - 1);
  AllocRequest request{.alignment = alignment, .domain = domain};
  if (stride > std::numeric_limits<int32_t>::max() ||
      !CheckedMulSize(stride, static_cast<std::size_t>(height), request.bytes)) {
    return RenderStatus::kInvalidConfig;
  }
  void* pixels = allocator.Allocate(request);
  if (pixels == nullptr) {
    return RenderStatus::kScratchExhausted;
  }
  const Surface surface =
      Surface::FromBytes(pixels, width, height, static_cast<int32_t>(stride), format);
  if (!surface.Valid()) {
    allocator.Deallocate(pixels, request);
    return RenderStatus::kScratchExhausted;
  }
  Destroy();
  surface_ = surface;
  allocator_ = &allocator;
  request_ = request;
  version_ = 1;
  return RenderStatus::kOk;
}

void OwnedSurface::Destroy() {
  if (allocator_ != nullptr) {
    allocator_->Deallocate(surface_.BytesData(), request_);
  }
  surface_ = {};
  allocator_ = nullptr;
  request_ = {};
  version_ = 0;
}

bool OwnedSurface::Valid() const { return version_ != 0; }
Surface OwnedSurface::MutableSurface() { return surface_; }
SurfaceView OwnedSurface::View() const { return SurfaceView::FromSurface(surface_); }
uint32_t OwnedSurface::Version() const { return version_; }

void OwnedSurface::MarkDirty() {
  if (Valid() && ++version_ == 0) {
    version_ = 1;
  }
}

RenderStatus OwnedSurface::RenderTo(IRasterizer& rasterizer, const DisplayList& list,
                                    Color clear_color, bool clear, const IMaskSpanProvider* mask) {
  const RenderStatus status = RenderToSurface(rasterizer, surface_, list, clear_color, clear, mask);
  if (status == RenderStatus::kOk) {
    MarkDirty();
  }
  return status;
}

}
