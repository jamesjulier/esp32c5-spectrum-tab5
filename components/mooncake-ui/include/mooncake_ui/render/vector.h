#pragma once

#if MCUI_RENDER_VECTOR

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/allocator.h"
#include "mooncake_ui/render/matrix.h"
#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

namespace mcui::render {

struct RectF {
  float left = 0.0f;
  float top = 0.0f;
  float right = 0.0f;
  float bottom = 0.0f;

  constexpr bool Empty() const { return left >= right || top >= bottom; }
};

enum class PathVerb : uint8_t {
  kMoveTo = 0,
  kLineTo = 1,
  kQuadTo = 2,
  kCubicTo = 3,
  kClose = 4,
};

struct PathView {
  const PathVerb* verbs = nullptr;
  const PointF* points = nullptr;
  uint16_t verb_count = 0;
  uint16_t point_count = 0;

  constexpr bool Empty() const { return verb_count == 0; }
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

 private:
  friend class OwnedPath;

  bool Reserve(std::size_t verbs, std::size_t points);
  bool Append(PathVerb verb, const PointF* points, std::size_t count);
  bool AppendGeometry(const PathVerb* verbs, std::size_t verb_count, const PointF* points,
                      std::size_t point_count);
  bool CanContinue() const;

  PathVerb* verbs_ = nullptr;
  std::size_t verb_capacity_ = 0;
  std::size_t verb_count_ = 0;
  PointF* points_ = nullptr;
  std::size_t point_capacity_ = 0;
  std::size_t point_count_ = 0;
  bool overflowed_ = false;
};

class OwnedPath {
 public:
  OwnedPath() = default;
  ~OwnedPath();

  OwnedPath(const OwnedPath&) = delete;
  OwnedPath& operator=(const OwnedPath&) = delete;
  OwnedPath(OwnedPath&& other) noexcept;
  OwnedPath& operator=(OwnedPath&& other) noexcept;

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
  const PathBuilder& Builder() const;
  PathView View() const;
  uint32_t Version() const;
  void MarkDirty();
  std::size_t VerbCapacity() const;
  std::size_t PointCapacity() const;

 private:
  IAllocator* allocator_ = nullptr;
  PathVerb* verbs_ = nullptr;
  PointF* points_ = nullptr;
  AllocRequest verbs_req_{};
  AllocRequest points_req_{};
  PathBuilder builder_{};
  uint32_t version_ = 0;
};

enum class FillRule : uint8_t {
  kNonZero = 0,
  kEvenOdd = 1,
};

enum class LineCap : uint8_t {
  kButt = 0,
  kRound = 1,
  kSquare = 2,
};

enum class LineJoin : uint8_t {
  kMiter = 0,
  kRound = 1,
  kBevel = 2,
};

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

enum class SpreadMode : uint8_t {
  kClamp = 0,
  kRepeat = 1,
  kReflect = 2,
};

enum class TileMode : uint8_t {
  kClamp = 0,
  kRepeat = 1,
  kMirror = 2,
};

struct GradientStop {
  float offset = 0.0f;
  Color color{};
};

struct LinearGradient {
  static constexpr std::size_t kMaxStops = 8;

  PointF p0{};
  PointF p1{};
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

enum class PaintType : uint8_t {
  kSolid = 0,
  kLinearGradient = 1,
  kRadialGradient = 2,
  kPattern = 3,
  kConicGradient = 4,
};

struct Paint {
  PaintType type = PaintType::kSolid;
  Color color{};
  union {
    const LinearGradient* linear;
    const RadialGradient* radial;
    const SurfacePattern* pattern;
    const ConicGradient* conic;
  } shader{nullptr};

  static constexpr Paint Solid(Color c) { return {PaintType::kSolid, c, {nullptr}}; }
  static constexpr Paint Linear(const LinearGradient* grad) {
    Paint p{};
    p.type = PaintType::kLinearGradient;
    p.shader.linear = grad;
    return p;
  }
  static constexpr Paint Radial(const RadialGradient* grad) {
    Paint p{};
    p.type = PaintType::kRadialGradient;
    p.shader.radial = grad;
    return p;
  }
  static constexpr Paint Pattern(const SurfacePattern* pat) {
    Paint p{};
    p.type = PaintType::kPattern;
    p.shader.pattern = pat;
    return p;
  }
  static constexpr Paint Conic(const ConicGradient* grad) {
    Paint p{};
    p.type = PaintType::kConicGradient;
    p.shader.conic = grad;
    return p;
  }
};

struct VectorScratch {
  void* data = nullptr;
  std::size_t size_bytes = 0;

  constexpr bool Valid() const { return data != nullptr && size_bytes > 0; }
};

}

#endif
