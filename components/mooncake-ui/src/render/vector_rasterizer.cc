#include "mooncake_ui/render/software_rasterizer.h"

#if MCUI_RENDER_VECTOR

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <new>
#include <numbers>
#include <utility>

namespace mcui::render {
namespace detail {
bool HashStrokePattern(const StrokePattern& pattern, uint64_t& value);
}

namespace {

constexpr int kSubscanlines = 8;
constexpr int kMaxCurveDepth = 18;
constexpr float kCurveTolerance = 0.125f;
constexpr float kSampleHeight = 1.0f / kSubscanlines;

struct Vertex {
  float x;
  float y;

  Vertex operator+(Vertex other) const { return {x + other.x, y + other.y}; }
  Vertex operator-(Vertex other) const { return {x - other.x, y - other.y}; }
  Vertex operator*(float scale) const { return {x * scale, y * scale}; }
};

Vertex ToVertex(PointF point) { return {point.x, point.y}; }
Vertex Normal(Vertex direction) { return {-direction.y, direction.x}; }
float Dot(Vertex a, Vertex b) { return a.x * b.x + a.y * b.y; }
float Cross(Vertex a, Vertex b) { return a.x * b.y - a.y * b.x; }
float Length(Vertex p) {
  const float squared = Dot(p, p);
  return squared > 0 && std::isfinite(squared) ? sqrtf(squared) : hypotf(p.x, p.y);
}

Vertex MapDelta(const Matrix2D& m, Vertex p) {
  return {m.a * p.x + m.c * p.y, m.b * p.x + m.d * p.y};
}

class ScratchArena {
 public:
  explicit ScratchArena(VectorScratch scratch)
      : base_(static_cast<std::byte*>(scratch.data)), capacity_(scratch.size_bytes) {}

  template <typename T>
  T* Take(std::size_t count) {
    std::size_t available = capacity_ - used_;
    if (base_ == nullptr || count > available / sizeof(T)) {
      return nullptr;
    }
    void* aligned = base_ + used_;
    const std::size_t bytes = count * sizeof(T);
    if (std::align(alignof(T), bytes, aligned, available) == nullptr) {
      return nullptr;
    }
    used_ = capacity_ - available + bytes;
    return ::new (aligned) T[count];
  }

  template <typename T>
  const T& At(std::size_t offset) const {
    return *std::launder(reinterpret_cast<const T*>(base_ + offset));
  }

  std::size_t used() const { return used_; }

 private:
  std::byte* base_;
  std::size_t capacity_;
  std::size_t used_ = 0;
};

struct Edge {
  float y_min;
  float y_max;
  float x_at_ymin;
  float inv_slope;
  int direction;
};

struct Crossing {
  float x;
  int direction;
};

struct Curve {
  Vertex start;
  Vertex first;
  Vertex second;
  Vertex end;
  int depth;
};

bool Flat(const Curve& curve, const Matrix2D* transform) {
  const auto delta = [&](Vertex value) { return transform ? MapDelta(*transform, value) : value; };
  const Vertex end = delta(curve.end - curve.start);
  const float extent = Dot(end, end);
  const auto near_chord = [&](Vertex control) {
    const Vertex point = delta(control - curve.start);
    const float t = extent > 0 ? std::clamp(Dot(point, end) / extent, 0.0f, 1.0f) : 0;
    const Vertex distance = point - end * t;
    return Dot(distance, distance) <= kCurveTolerance * kCurveTolerance;
  };
  return near_chord(curve.first) && near_chord(curve.second);
}

Curve Quadratic(Vertex start, Vertex control, Vertex end) {
  return {start, start + (control - start) * (2.0f / 3.0f), end + (control - end) * (2.0f / 3.0f),
          end, 0};
}

template <typename Line>
bool Flatten(Curve curve, Curve* stack, const Matrix2D* transform, const Line& line) {
  int pending = 0;
  stack[pending++] = curve;
  while (pending > 0) {
    curve = stack[--pending];
    if (Flat(curve, transform)) {
      if (!line(curve.end)) {
        return false;
      }
      continue;
    }
    if (curve.depth == kMaxCurveDepth) {
      return false;
    }
    const Vertex a = (curve.start + curve.first) * 0.5f;
    const Vertex b = (curve.first + curve.second) * 0.5f;
    const Vertex c = (curve.second + curve.end) * 0.5f;
    const Vertex d = (a + b) * 0.5f;
    const Vertex e = (b + c) * 0.5f;
    const Vertex mid = (d + e) * 0.5f;
    stack[pending++] = {mid, e, c, curve.end, curve.depth + 1};
    stack[pending++] = {curve.start, a, d, mid, curve.depth + 1};
  }
  return true;
}

class EdgeTable {
 public:
  EdgeTable(ScratchArena& arena, const Matrix2D& transform, Rect clip)
      : arena_(arena), transform_(transform), top_(clip.y), bottom_(clip.y + clip.height) {}

  bool Add(Vertex from, Vertex to) {
    from = MapDelta(transform_, from) + Vertex{transform_.tx, transform_.ty};
    to = MapDelta(transform_, to) + Vertex{transform_.tx, transform_.ty};
    if (!std::isfinite(from.x) || !std::isfinite(from.y) || !std::isfinite(to.x) ||
        !std::isfinite(to.y)) {
      valid_ = false;
      return true;
    }
    const bool ascending = from.y < to.y;
    const Vertex low = ascending ? from : to;
    const Vertex high = ascending ? to : from;
    if (low.y == high.y || high.y <= top_ || low.y >= bottom_) {
      return true;
    }
    Edge* edge = arena_.Take<Edge>(1);
    if (edge == nullptr) {
      return false;
    }
    if (count_ == 0) {
      first_offset_ = arena_.used() - sizeof(Edge);
    }
    *edge = {low.y, high.y, low.x, Slope(low, high), ascending ? 1 : -1};
    ++count_;
    return true;
  }

  bool AddPolygon(const Vertex* points, int count, bool forward = true) {
    for (int i = 0, j = count - 1; i < count; j = i++) {
      if (!(forward ? Add(points[j], points[i]) : Add(points[i], points[j]))) {
        return false;
      }
    }
    return true;
  }

  void SortByStart(const Edge** order) const {
    for (std::size_t i = 0; i < count_; ++i) {
      order[i] = &arena_.At<Edge>(first_offset_ + i * sizeof(Edge));
    }
    std::sort(order, order + count_,
              [](const Edge* a, const Edge* b) { return a->y_min < b->y_min; });
  }

  bool valid() const { return valid_; }
  std::size_t count() const { return count_; }

 private:
  static float Slope(Vertex low, Vertex high) {
    const float dx = high.x - low.x;
    const float dy = high.y - low.y;
    const float slope = std::isfinite(dx) && std::isfinite(dy)
                            ? dx / dy
                            : (high.x * 0.5f - low.x * 0.5f) / (high.y * 0.5f - low.y * 0.5f);
    return std::isfinite(slope) ? slope : copysignf(std::numeric_limits<float>::max(), slope);
  }

  ScratchArena& arena_;
  const Matrix2D& transform_;
  float top_;
  float bottom_;
  std::size_t first_offset_ = 0;
  std::size_t count_ = 0;
  bool valid_ = true;
};

class StrokeOutline {
 public:
  StrokeOutline(EdgeTable& edges, const StrokeStyle& style, const Matrix2D& transform)
      : edges_(edges), style_(style), half_(style.width * 0.5f) {
    if (style.cap == LineCap::kRound || style.join == LineJoin::kRound) {
      const float radius =
          half_ * Length({Length({transform.a, transform.b}), Length({transform.c, transform.d})});
      arc_step_ = radius > 0 ? std::min(arc_step_, sqrtf(8 * kCurveTolerance / radius)) : arc_step_;
      single_wedge_cosine_ = cosf(arc_step_);
    }
  }

  bool Segment(Vertex start, Vertex end, Vertex direction) {
    const Vertex normal = Normal(direction) * half_;
    const Vertex points[] = {start - normal, end - normal, end + normal, start + normal};
    return edges_.AddPolygon(points, 4);
  }

  bool Join(Vertex center, Vertex before, Vertex after) {
    const float turn = Cross(before, after);
    if (turn == 0) {
      return style_.join != LineJoin::kRound || Dot(before, after) >= 0 ||
             Arc(center, Normal(before) * -half_, Normal(before) * half_,
                 std::numbers::pi_v<float>);
    }
    const float side = turn > 0 ? -half_ : half_;
    const Vertex first = Normal(before) * side;
    const Vertex last = Normal(after) * side;
    if (style_.join == LineJoin::kRound) {
      const float cosine = Dot(before, after);
      if (cosine < single_wedge_cosine_) {
        return Arc(center, first, last, atan2f(turn, cosine));
      }
      const Vertex points[] = {center, center + first, center + last};
      return edges_.AddPolygon(points, 3, turn > 0);
    }
    if (style_.join == LineJoin::kMiter) {
      const float denominator = 1.0f + Dot(before, after);
      if (denominator > 0) {
        const Vertex miter = (first + last) * (1.0f / denominator);
        if (Length(miter) <= half_ * style_.miter_limit) {
          const Vertex points[] = {center, center + first, center + miter, center + last};
          return edges_.AddPolygon(points, 4, turn > 0);
        }
      }
    }
    const Vertex points[] = {center, center + first, center + last};
    return edges_.AddPolygon(points, 3, turn > 0);
  }

  bool Cap(Vertex center, Vertex outward) {
    if (style_.cap == LineCap::kButt) {
      return true;
    }
    const Vertex normal = Normal(outward) * half_;
    if (style_.cap == LineCap::kRound) {
      return Arc(center, normal * -1, normal, std::numbers::pi_v<float>);
    }
    return Segment(center, center + outward * half_, outward);
  }

  bool DotCap(Vertex center) {
    if (style_.cap == LineCap::kButt) {
      return true;
    }
    return Cap(center, {1, 0}) && Cap(center, {-1, 0});
  }

 private:
  bool Arc(Vertex center, Vertex first, Vertex last, float sweep) {
    const float segments = std::max(1.0f, ceilf(std::abs(sweep) / arc_step_));
    if (!(segments <= 65536)) {
      return false;
    }
    const int count = static_cast<int>(segments);
    const float angle = sweep / count;
    const float sine = sinf(angle);
    const float cosine = cosf(angle);
    const bool forward = sweep > 0;
    Vertex offset = first;
    Vertex previous = center + first;
    if (!(forward ? edges_.Add(center, previous) : edges_.Add(previous, center))) {
      return false;
    }
    for (int i = 1; i <= count; ++i) {
      offset = i == count ? last
                          : Vertex{offset.x * cosine - offset.y * sine,
                                   offset.x * sine + offset.y * cosine};
      const Vertex point = center + offset;
      if (!(forward ? edges_.Add(previous, point) : edges_.Add(point, previous))) {
        return false;
      }
      previous = point;
    }
    return forward ? edges_.Add(previous, center) : edges_.Add(center, previous);
  }

  EdgeTable& edges_;
  const StrokeStyle& style_;
  float half_;
  float arc_step_ = std::numbers::pi_v<float> / 4;
  float single_wedge_cosine_ = 1;
};

Vertex Interpolate(Vertex start, Vertex end, double fraction) {
  return {static_cast<float>(std::lerp(double{start.x}, double{end.x}, fraction)),
          static_cast<float>(std::lerp(double{start.y}, double{end.y}, fraction))};
}

class DashStroke {
 public:
  DashStroke(StrokeOutline& stroke, const StrokePattern& pattern, std::size_t& intervals,
             Vertex start, bool closed)
      : stroke_(stroke), pattern_(pattern), intervals_(intervals), last_(start), closed_(closed) {
    pattern_count_ = pattern.dash_count;
    if (pattern_count_ == 0) {
      limit_ = std::numeric_limits<double>::infinity();
      return;
    }
    if ((pattern_count_ & 1) != 0) {
      pattern_count_ *= 2;
    }
    double period = 0;
    for (std::size_t i = 0; i < pattern_count_; ++i) {
      period += DashLength(i);
    }
    double phase = std::fmod(pattern.dash_offset, period);
    if (phase < 0) {
      phase = std::min(phase + period, std::nextafter(period, 0.0));
    }
    while (index_ + 1 < pattern_count_ && phase > 0 && phase >= DashLength(index_)) {
      phase -= DashLength(index_);
      ++index_;
    }
    remaining_ = DashLength(index_) - phase;
  }

  bool Line(Vertex start, Vertex end, Vertex direction, double length) {
    const double base = position_;
    const double finish = base + length;
    if (!(finish > base)) {
      return false;
    }
    Vertex from = start;
    while (position_ < finish) {
      if (!Advance(from)) {
        return false;
      }
      const double next = std::min(finish, limit_);
      const Vertex to = next == finish ? end : Interpolate(start, end, (next - base) / length);
      if (On() && !Segment(from, to, direction)) {
        return false;
      }
      position_ = next;
      from = to;
    }
    last_ = end;
    return true;
  }

  bool Finish() {
    if (closed_ && has_head_ && drawing_) {
      return stroke_.Join(last_, direction_, head_direction_);
    }
    if (has_head_ && !stroke_.Cap(head_, head_direction_ * -1)) {
      return false;
    }
    if (!EndRun()) {
      return false;
    }
    if (closed_) {
      return true;
    }
    if (position_ == 0) {
      return Advance(last_) && (!On() || stroke_.DotCap(last_));
    }
    if (position_ == limit_) {
      index_ = (index_ + 1) % pattern_count_;
      while (DashLength(index_) == 0) {
        if (++intervals_ > StrokePattern::kMaxDashIntervals || (On() && !stroke_.DotCap(last_))) {
          return false;
        }
        index_ = (index_ + 1) % pattern_count_;
      }
    }
    return true;
  }

 private:
  bool On() const { return (index_ & 1) == 0; }
  double DashLength(std::size_t index) const {
    return pattern_.dashes[index % pattern_.dash_count];
  }

  bool Advance(Vertex at) {
    while (position_ == limit_) {
      if (!EndRun()) {
        return false;
      }
      if (interval_started_) {
        index_ = (index_ + 1) % pattern_count_;
        remaining_ = DashLength(index_);
      }
      interval_started_ = true;
      if (++intervals_ > StrokePattern::kMaxDashIntervals) {
        return false;
      }
      if (remaining_ > 0) {
        limit_ = position_ + remaining_;
        return limit_ > position_;
      }
      if (On() && !stroke_.DotCap(at)) {
        return false;
      }
    }
    return true;
  }

  bool Segment(Vertex start, Vertex end, Vertex direction) {
    if (drawing_) {
      if (!stroke_.Join(start, direction_, direction)) {
        return false;
      }
    } else if (closed_ && position_ == 0) {
      has_head_ = true;
      head_ = start;
      head_direction_ = direction;
    } else if (!stroke_.Cap(start, direction * -1)) {
      return false;
    }
    drawing_ = true;
    last_ = end;
    direction_ = direction;
    return stroke_.Segment(start, end, direction);
  }

  bool EndRun() { return !std::exchange(drawing_, false) || stroke_.Cap(last_, direction_); }

  StrokeOutline& stroke_;
  const StrokePattern& pattern_;
  std::size_t& intervals_;
  Vertex last_;
  bool closed_;
  Vertex direction_{};
  Vertex head_{};
  Vertex head_direction_{};
  double position_ = 0;
  double limit_ = 0;
  double remaining_ = 0;
  std::size_t pattern_count_ = 0;
  std::size_t index_ = 0;
  bool interval_started_ = false;
  bool drawing_ = false;
  bool has_head_ = false;
};

struct Subpath {
  Vertex start;
  const PathVerb* begin;
  const PathVerb* end;
  const PointF* points;
  bool closed;

  template <typename Segment>
  bool Walk(Curve* stack, const Segment& segment) const {
    Vertex current = start;
    const auto line = [&](Vertex to) { return segment(std::exchange(current, to), to); };
    const PointF* next = points;
    for (const PathVerb* verb = begin; verb != end; ++verb) {
      switch (*verb) {
        case PathVerb::kLineTo:
          if (!line(ToVertex(*next++))) {
            return false;
          }
          break;
        case PathVerb::kQuadTo: {
          const Curve curve = Quadratic(current, ToVertex(next[0]), ToVertex(next[1]));
          next += 2;
          if (!Flatten(curve, stack, nullptr, line)) {
            return false;
          }
          break;
        }
        case PathVerb::kCubicTo: {
          const Curve curve{current, ToVertex(next[0]), ToVertex(next[1]), ToVertex(next[2]), 0};
          next += 3;
          if (!Flatten(curve, stack, nullptr, line)) {
            return false;
          }
          break;
        }
        default:
          return false;
      }
    }
    return !closed || line(start);
  }
};

class PatternOutline {
 public:
  PatternOutline(StrokeOutline& stroke, const StrokePattern& pattern, Curve* stack)
      : stroke_(stroke), pattern_(pattern), stack_(stack) {}

  bool Build(PathView path) {
    const PathVerb* tail = path.verbs + path.verb_count;
    const PathVerb* verb = path.verbs;
    const PointF* point = path.points;
    Vertex start{};
    while (verb != tail) {
      if (*verb == PathVerb::kMoveTo) {
        start = ToVertex(*point++);
        ++verb;
      }
      const PathVerb* begin = verb;
      const PointF* subpath_points = point;
      while (verb != tail && *verb != PathVerb::kClose && *verb != PathVerb::kMoveTo) {
        const int count = *verb == PathVerb::kLineTo ? 1 : *verb == PathVerb::kQuadTo ? 2 : 3;
        point += count;
        ++verb;
      }
      const bool closed = verb != tail && *verb == PathVerb::kClose;
      if (!Outline(Subpath{start, begin, verb, subpath_points, closed})) {
        return false;
      }
      if (closed) {
        ++verb;
      }
    }
    return true;
  }

 private:
  static double Distance(Vertex from, Vertex to) {
    const double x = double{to.x} - from.x;
    const double y = double{to.y} - from.y;
    return std::sqrt(x * x + y * y);
  }

  bool Slice(const Subpath& path, double first, double last, DashStroke& dash) const {
    double position = 0;
    return path.Walk(stack_, [&](Vertex from, Vertex to) {
      if (position >= last) {
        return true;
      }
      const double length = Distance(from, to);
      const double next = position + length;
      if (!std::isfinite(next) || (length > 0 && next <= position)) {
        return false;
      }
      const double begin = std::max(first, position);
      const double end = std::min(last, next);
      bool ok = true;
      if (end > begin) {
        const Vertex direction{static_cast<float>((double{to.x} - from.x) / length),
                               static_cast<float>((double{to.y} - from.y) / length)};
        const Vertex a =
            begin == position ? from : Interpolate(from, to, (begin - position) / length);
        const Vertex b = end == next ? to : Interpolate(from, to, (end - position) / length);
        ok = dash.Line(a, b, direction, end - begin);
      }
      position = next;
      return ok;
    });
  }

  bool Outline(const Subpath& path) {
    const float s0 = std::min(pattern_.trim_start, pattern_.trim_end);
    const float span = std::max(pattern_.trim_start, pattern_.trim_end) - s0;
    if (span == 0) {
      return true;
    }
    if (span >= 1) {
      DashStroke dash(stroke_, pattern_, intervals_, path.start, path.closed);
      return Slice(path, 0, std::numeric_limits<double>::infinity(), dash) && dash.Finish();
    }
    double length = 0;
    if (!path.Walk(stack_, [&](Vertex from, Vertex to) {
          const double step = Distance(from, to);
          const double next = length + step;
          if (!std::isfinite(next) || (step > 0 && next <= length)) {
            return false;
          }
          length = next;
          return true;
        })) {
      return false;
    }
    if (length == 0) {
      return true;
    }
    float u0 = fmodf(s0 + pattern_.trim_offset, 1);
    if (u0 < 0) {
      u0 = std::min(u0 + 1, std::nextafter(1.0f, 0.0f));
    }
    const double u1 = u0 + double{span};
    const double first = u0 * length;
    const double last = std::min(u1, 1.0) * length;
    if (last <= first) {
      return true;
    }
    DashStroke dash(stroke_, pattern_, intervals_, path.start, false);
    if (!Slice(path, first, last, dash)) {
      return false;
    }
    if (u1 <= 1) {
      return dash.Finish();
    }
    const double wrap_end = (u1 - 1) * length;
    if (path.closed) {
      return Slice(path, 0, wrap_end, dash) && dash.Finish();
    }
    DashStroke wrap(stroke_, pattern_, intervals_, path.start, false);
    return dash.Finish() && Slice(path, 0, wrap_end, wrap) && wrap.Finish();
  }

  StrokeOutline& stroke_;
  const StrokePattern& pattern_;
  Curve* stack_;
  std::size_t intervals_ = 0;
};

class PathOutline {
 public:
  PathOutline(EdgeTable& edges, const DrawCmd& cmd)
      : edges_(edges),
        data_(cmd.payload.vector_path),
        stroke_(edges, data_.stroke, data_.transform),
        stroked_(cmd.type == CmdType::kStrokePath) {}

  bool Build(Curve* stack) {
    if (stroked_ && data_.stroke.pattern != nullptr) {
      uint64_t hash = 0;
      return detail::HashStrokePattern(*data_.stroke.pattern, hash) &&
             PatternOutline(stroke_, *data_.stroke.pattern, stack).Build(data_.path);
    }
    const auto line = [&](Vertex end) { return Line(end); };
    const PointF* points = data_.path.points;
    for (std::size_t i = 0; i < data_.path.verb_count; ++i) {
      switch (data_.path.verbs[i]) {
        case PathVerb::kMoveTo: {
          if (!Finish(false)) {
            return false;
          }
          first_ = current_ = ToVertex(*points++);
          active_ = true;
          break;
        }
        case PathVerb::kLineTo:
          if (!Line(ToVertex(*points++))) {
            return false;
          }
          break;
        case PathVerb::kQuadTo: {
          const Vertex control = ToVertex(points[0]);
          const Vertex end = ToVertex(points[1]);
          points += 2;
          if (!Flatten(Quadratic(current_, control, end), stack, &data_.transform, line)) {
            return false;
          }
          break;
        }
        case PathVerb::kCubicTo: {
          const Curve curve{current_, ToVertex(points[0]), ToVertex(points[1]), ToVertex(points[2]),
                            0};
          points += 3;
          if (!Flatten(curve, stack, &data_.transform, line)) {
            return false;
          }
          break;
        }
        case PathVerb::kClose:
          if (!Finish(true)) {
            return false;
          }
          current_ = first_;
          break;
      }
    }
    return Finish(false);
  }

 private:
  bool Line(Vertex end) {
    active_ = true;
    const Vertex start = current_;
    current_ = end;
    if (!stroked_) {
      return edges_.Add(start, end);
    }

    const Vertex delta = end - start;
    const float length = Length(delta);
    if (length == 0) {
      return true;
    }
    const Vertex direction = length >= std::numeric_limits<float>::min()
                                 ? delta * (1.0f / length)
                                 : Vertex{delta.x / length, delta.y / length};
    if (has_segment_ && !stroke_.Join(start, previous_direction_, direction)) {
      return false;
    }
    if (!has_segment_) {
      first_direction_ = direction;
    }
    previous_direction_ = direction;
    has_segment_ = true;
    return stroke_.Segment(start, end, direction);
  }

  bool Finish(bool closed) {
    if (!active_) {
      return true;
    }
    active_ = false;
    if (!stroked_) {
      return edges_.Add(current_, first_);
    }
    if (!has_segment_) {
      return closed || stroke_.DotCap(first_);
    }

    bool ok;
    if (closed) {
      ok = Line(first_) && stroke_.Join(first_, previous_direction_, first_direction_);
    } else {
      ok = stroke_.Cap(first_, first_direction_ * -1) && stroke_.Cap(current_, previous_direction_);
    }
    has_segment_ = false;
    active_ = false;
    return ok;
  }

  EdgeTable& edges_;
  const decltype(DrawCmd::payload.vector_path)& data_;
  StrokeOutline stroke_;
  bool stroked_;
  bool active_ = false;
  bool has_segment_ = false;
  Vertex first_{};
  Vertex current_{};
  Vertex first_direction_{};
  Vertex previous_direction_{};
};

struct VectorWorkspace {
  ScratchArena arena;
  EdgeTable edges;
  float* coverage = nullptr;
  const Edge** order = nullptr;
  Crossing* crossings = nullptr;

  VectorWorkspace(VectorScratch scratch, const DrawCmd& cmd, Rect clip)
      : arena(scratch), edges(arena, cmd.payload.vector_path.transform, clip) {}

  bool Build(const DrawCmd& cmd, int width) {
    const auto& data = cmd.payload.vector_path;
    Matrix2D inverse;
    if (!data.path.Valid() || !data.transform.Invert(inverse)) {
      return true;
    }
    if (cmd.type == CmdType::kStrokePath &&
        (!std::isfinite(data.stroke.width) || data.stroke.width <= 0 ||
         !std::isfinite(data.stroke.miter_limit) || data.stroke.miter_limit < 1)) {
      return true;
    }

    coverage = arena.Take<float>(width);
    if (coverage == nullptr) {
      return false;
    }
    Curve* stack = nullptr;
    for (std::size_t i = 0; i < data.path.verb_count; ++i) {
      if (data.path.verbs[i] == PathVerb::kQuadTo || data.path.verbs[i] == PathVerb::kCubicTo) {
        stack = arena.Take<Curve>(kMaxCurveDepth + 1);
        if (stack == nullptr) {
          return false;
        }
        break;
      }
    }

    if (!PathOutline(edges, cmd).Build(stack)) {
      return false;
    }
    const std::size_t count = std::max<std::size_t>(1, edges.count());
    order = arena.Take<const Edge*>(count);
    crossings = arena.Take<Crossing>(count);
    return order != nullptr && crossings != nullptr;
  }
};

class ActiveEdges {
 public:
  ActiveEdges(const Edge** order, std::size_t count) : order_(order), count_(count) {}

  void AdvanceRow(int y) {
    while (end_ < count_ && order_[end_]->y_min < y + 1) {
      ++end_;
    }
    for (std::size_t i = first_; i < end_; ++i) {
      if (order_[i]->y_max <= y) {
        std::swap(order_[i], order_[first_++]);
      }
    }
  }

  bool Empty() const { return first_ == end_; }

  int NextRow(int bottom) const {
    return end_ < count_ ? static_cast<int>(floorf(order_[end_]->y_min)) : bottom;
  }

  std::size_t Collect(float y, Crossing* crossings) const {
    std::size_t count = 0;
    for (std::size_t i = first_; i < end_; ++i) {
      const Edge& edge = *order_[i];
      if (edge.y_min <= y && y < edge.y_max) {
        crossings[count++] = {edge.x_at_ymin + (y - edge.y_min) * edge.inv_slope, edge.direction};
      }
    }
    return count;
  }

 private:
  const Edge** order_;
  std::size_t count_;
  std::size_t first_ = 0;
  std::size_t end_ = 0;
};

struct CoverageRange {
  int first;
  int last;
};

void AddInterval(float* coverage, int left, int right, float start, float end,
                 CoverageRange& range) {
  start = std::max(start, static_cast<float>(left));
  end = std::min(end, static_cast<float>(right));
  if (start >= end) {
    return;
  }
  const int first = static_cast<int>(floorf(start));
  const int last = static_cast<int>(ceilf(end)) - 1;
  range.first = std::min(range.first, first);
  range.last = std::max(range.last, last + 1);
  if (first == last) {
    coverage[first - left] += (end - start) * kSampleHeight;
    return;
  }
  coverage[first - left] += (first + 1 - start) * kSampleHeight;
  for (int x = first + 1; x < last; ++x) {
    coverage[x - left] += kSampleHeight;
  }
  coverage[last - left] += (end - last) * kSampleHeight;
}

void SortCrossings(Crossing* crossings, std::size_t count) {
  constexpr std::size_t kInsertionLimit = 16;
  if (count > kInsertionLimit) {
    std::sort(crossings, crossings + count,
              [](const Crossing& a, const Crossing& b) { return a.x < b.x; });
    return;
  }
  for (std::size_t i = 1; i < count; ++i) {
    const Crossing item = crossings[i];
    std::size_t j = i;
    while (j != 0 && item.x < crossings[j - 1].x) {
      crossings[j] = crossings[j - 1];
      --j;
    }
    crossings[j] = item;
  }
}

CoverageRange IntegrateRow(VectorWorkspace& work, const ActiveEdges& active, FillRule rule,
                           int left, int right, int y) {
  std::fill_n(work.coverage, right - left, 0.0f);
  CoverageRange range{right, left};
  for (int sample = 0; sample < kSubscanlines; ++sample) {
    const float sub_y = y + (sample + 0.5f) * kSampleHeight;
    const std::size_t count = active.Collect(sub_y, work.crossings);
    if (count == 0) {
      continue;
    }
    if (count == 2 && work.crossings[0].direction != work.crossings[1].direction) {
      const float x0 = work.crossings[0].x;
      const float x1 = work.crossings[1].x;
      if (x0 < x1) {
        AddInterval(work.coverage, left, right, x0, x1, range);
      } else if (x1 < x0) {
        AddInterval(work.coverage, left, right, x1, x0, range);
      }
      continue;
    }
    SortCrossings(work.crossings, count);
    std::ptrdiff_t winding = 0;
    bool was_inside = false;
    float start = 0;
    for (std::size_t i = 0; i < count;) {
      const float x = work.crossings[i].x;
      do {
        winding += work.crossings[i++].direction;
      } while (i < count && work.crossings[i].x == x);
      const bool inside = rule == FillRule::kNonZero ? winding != 0 : (winding & 1) != 0;
      if (inside != was_inside) {
        if (inside) {
          start = x;
        } else {
          AddInterval(work.coverage, left, right, start, x, range);
        }
        was_inside = inside;
      }
    }
  }
  return range;
}

}

bool SoftwareRasterizer::MeasureVectorScratch(const DrawCmd& cmd, const Rect& viewport) {
  const Rect visible = viewport.Intersect(cmd.clip).Intersect(cmd.bounds);
  VectorWorkspace work(vector_scratch_, cmd, visible);
  const bool fits = work.Build(cmd, visible.width);
  last_vector_scratch_peak_bytes_ = std::max(last_vector_scratch_peak_bytes_, work.arena.used());
  return fits;
}

void SoftwareRasterizer::RasterizeVector(const DrawCmd& cmd, const Rect& clip, void* context,
                                         CoverageRow row) {
  if (clip.Empty() || !vector_scratch_.Valid()) {
    return;
  }
  VectorWorkspace work(vector_scratch_, cmd, clip);
  if (!work.Build(cmd, clip.width) || !work.edges.valid() || work.edges.count() == 0) {
    return;
  }
  const FillRule rule =
      cmd.type == CmdType::kStrokePath ? FillRule::kNonZero : cmd.payload.vector_path.fill_rule;
  const int right = clip.x + clip.width;
  const int bottom = clip.y + clip.height;
  work.edges.SortByStart(work.order);
  ActiveEdges active(work.order, work.edges.count());
  for (int y = clip.y; y < bottom;) {
    active.AdvanceRow(y);
    if (active.Empty()) {
      y = active.NextRow(bottom);
      continue;
    }
    const auto [first, last] = IntegrateRow(work, active, rule, clip.x, right, y);
    if (first < last) {
      row(context, first, last, y, work.coverage + (first - clip.x));
    }
    ++y;
  }
}

}

#endif
