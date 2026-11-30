#pragma once

#include "mooncake_ui/render/rasterizer.h"

#if MCUI_RENDER_TTF
#include "mooncake_ui/render/ttf.h"
#endif

namespace mcui::render {

class SoftwareRasterizer : public IRasterizer {
 public:
  void SetAccelerator(IBlitFillAccelerator* accelerator);
  IBlitFillAccelerator* Accelerator() const;
#if MCUI_RENDER_VECTOR
  void SetVectorScratch(VectorScratch scratch);
  std::size_t VectorScratchCapacityBytes() const;
  std::size_t LastVectorScratchPeakBytes() const;
#endif
#if MCUI_RENDER_TTF
  void SetTtfCache(TtfGlyphCache* cache, TtfScratch scratch);
  std::size_t LastTtfScratchPeakBytes() const;
  void SetTtfOverflowPolicy(TtfOverflowPolicy policy);
  TtfOverflowPolicy GetTtfOverflowPolicy() const;
  uint32_t LastTtfDroppedGlyphs() const;
  const TtfPrepareDiag& LastTtfDiag() const;
#endif
#if MCUI_RENDER_VECTOR || MCUI_RENDER_TTF
  RenderStatus PrepareFrame(const DisplayList& list, const Rect& viewport) override;
#endif
  void FillRectRaw(const Surface& target, const Point& target_origin, const Rect& clip_screen,
                   Color color, const IMaskSpanProvider* mask) override;
  void Draw(const Surface& target, const Point& target_origin, const Rect& clip_screen,
            const DrawCmd& cmd, const IMaskSpanProvider* mask) override;
  void FinishSurface(const Surface& target) override;

 private:
  IBlitFillAccelerator* accelerator_ = nullptr;

#if MCUI_RENDER_VECTOR
  using CoverageRow = void (*)(void*, int, int, int, const float*);

  bool MeasureVectorScratch(const DrawCmd& cmd, const Rect& viewport);
  void RasterizeVector(const DrawCmd& cmd, const Rect& clip, void* context, CoverageRow row);
  void DrawVector(const Surface& target, Point origin, const Rect& clip, const DrawCmd& cmd,
                  const IMaskSpanProvider* mask);

  VectorScratch vector_scratch_{};
  std::size_t last_vector_scratch_peak_bytes_ = 0;
#endif

#if MCUI_RENDER_TTF
  void RecordMissingTtfResources(const DrawCmd& cmd);
  bool PrepareTtfText(const DrawCmd& cmd);
  void DrawTtfText(const Surface& target, Point origin, const Rect& clip, const DrawCmd& cmd,
                   const IMaskSpanProvider* mask);

  TtfGlyphCache* ttf_cache_ = nullptr;
  TtfScratch ttf_scratch_{};
  std::size_t last_ttf_scratch_peak_bytes_ = 0;
  TtfOverflowPolicy ttf_overflow_policy_ = TtfOverflowPolicy::kSkipGlyph;
  uint32_t last_ttf_dropped_glyphs_ = 0;
  TtfPrepareDiag last_ttf_diag_{};
#endif
};

}
