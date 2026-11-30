#include "mooncake_ui/render/vector.h"

#if MCUI_RENDER_VECTOR

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <numbers>
#include <type_traits>
#include <utility>

#include "mooncake_ui/render/canvas.h"

namespace mcui::render {
namespace {

constexpr float kKappa = 0.5522847498f;
constexpr std::size_t kMaxPathCount = std::numeric_limits<uint16_t>::max();

bool Finite(PointF p) { return std::isfinite(p.x) && std::isfinite(p.y); }

bool FinitePoints(const PointF* points, std::size_t count) {
  for (std::size_t i = 0; i < count; ++i) {
    if (!Finite(points[i])) {
      return false;
    }
  }
  return true;
}

bool PathFloat(double value, float& result) {
  constexpr double kOverflowThreshold = 0x1.ffffffp127;
  if (!(std::abs(value) < kOverflowThreshold)) {
    return false;
  }
  result = static_cast<float>(value);
  return true;
}

struct SvgPoint {
  double x;
  double y;

  SvgPoint operator+(SvgPoint other) const { return {x + other.x, y + other.y}; }
  SvgPoint operator*(double scale) const { return {x * scale, y * scale}; }
};

bool ArcPoints(PointF from, PointF to, float rx, float ry, float rotation, bool large, bool sweep,
               PointF (&points)[12], std::size_t& count) {
  constexpr double kPi = std::numbers::pi;
  const double angle = std::fmod(rotation, 360.0) * (kPi / 180);
  const double sine = std::sin(angle);
  const double cosine = std::cos(angle);
  const double dx = (double{from.x} - to.x) * 0.5;
  const double dy = (double{from.y} - to.y) * 0.5;
  double radius_x = std::abs(double{rx});
  double radius_y = std::abs(double{ry});
  const double x = (cosine * dx + sine * dy) / radius_x;
  const double y = (cosine * dy - sine * dx) / radius_y;
  const double length = std::hypot(x, y);
  const double scale = std::max(1.0, length);
  radius_x *= scale;
  radius_y *= scale;
  const double half_chord = std::min(1.0, length);
  const double center_shift =
      (large == sweep ? -1.0 : 1.0) * std::sqrt((1.0 - half_chord) * (1.0 + half_chord));
  const double nx = x / length;
  const double ny = y / length;
  const SvgPoint start{nx * half_chord - ny * center_shift, ny * half_chord + nx * center_shift};
  const double small_angle = 2.0 * std::asin(half_chord);
  const double magnitude = large ? 2 * kPi - small_angle : small_angle;
  count = static_cast<std::size_t>(std::ceil(magnitude / (kPi / 2)));
  const double step = (sweep ? magnitude : -magnitude) / count;
  const double tangent = (4.0 / 3) * std::tan(step / 4);
  const auto map = [&](SvgPoint v) -> SvgPoint {
    return {cosine * radius_x * v.x - sine * radius_y * v.y,
            sine * radius_x * v.x + cosine * radius_y * v.y};
  };
  const SvgPoint origin{from.x, from.y};
  SvgPoint previous = origin;
  SvgPoint previous_unit = start;
  for (std::size_t i = 0; i < count; ++i) {
    const double offset = (i + 1) * step;
    const double sin_offset = std::sin(offset);
    const double sin_half = std::sin(offset * 0.5);
    const double cos_delta = -2 * sin_half * sin_half;
    const SvgPoint change{start.x * cos_delta - start.y * sin_offset,
                          start.y * cos_delta + start.x * sin_offset};
    const SvgPoint unit = start + change;
    const SvgPoint end = i + 1 == count ? SvgPoint{to.x, to.y} : origin + map(change);
    const SvgPoint first = previous + map({-previous_unit.y * tangent, previous_unit.x * tangent});
    const SvgPoint second = end + map({unit.y * tangent, -unit.x * tangent});
    const SvgPoint controls[] = {first, second, end};
    for (std::size_t j = 0; j < std::size(controls); ++j) {
      PointF& out = points[i * 3 + j];
      if (!PathFloat(controls[j].x, out.x) || !PathFloat(controls[j].y, out.y)) {
        return false;
      }
    }
    previous = end;
    previous_unit = unit;
  }
  return true;
}

class SvgPathParser {
 public:
  SvgPathParser(const char* text, std::size_t length, PathBuilder* output = nullptr)
      : text_(text), length_(length), output_(output) {}

  bool Parse() {
    if (text_ == nullptr) {
      return false;
    }
    char command = '\0';
    SkipWhitespace();
    while (cursor_ != length_) {
      const char next = Peek();
      const bool explicit_command = (next >= 'A' && next <= 'Z') || (next >= 'a' && next <= 'z');
      if (explicit_command) {
        command = next;
        ++cursor_;
      }
      if ((!started_ && command != 'M' && command != 'm') ||
          !ReadCommand(command, !explicit_command)) {
        return false;
      }
      started_ = true;
      if (command == 'M' || command == 'm') {
        command = command == 'M' ? 'L' : 'l';
      } else if (command == 'Z' || command == 'z') {
        command = '\0';
      }
      SkipWhitespace();
    }
    return true;
  }

  std::size_t verb_count() const { return verb_count_; }
  std::size_t point_count() const { return point_count_; }

 private:
  static bool IsDigit(char c) { return c >= '0' && c <= '9'; }

  char Peek() const { return cursor_ < length_ ? text_[cursor_] : '\0'; }

  void SkipWhitespace() {
    while (Peek() == ' ' || Peek() == '\t' || Peek() == '\r' || Peek() == '\n') {
      ++cursor_;
    }
  }

  void SkipSeparator(bool comma_allowed) {
    SkipWhitespace();
    if (comma_allowed && Peek() == ',') {
      ++cursor_;
      SkipWhitespace();
    }
  }

  bool TakeMinus() {
    const char sign = Peek();
    if (sign == '+' || sign == '-') {
      ++cursor_;
    }
    return sign == '-';
  }

  bool ReadNumber(float& value, bool comma_allowed = true) {
    SkipSeparator(comma_allowed);
    const bool negative = TakeMinus();
    const std::size_t start = cursor_;
    double significand = 0;
    double exponent = 0;
    unsigned digits = 0;
    while (IsDigit(Peek())) {
      const int digit = text_[cursor_++] - '0';
      if (digits == 17) {
        ++exponent;
      } else if (digit != 0 || digits != 0) {
        significand = significand * 10 + digit;
        ++digits;
      }
    }
    if (Peek() == '.') {
      ++cursor_;
      if (cursor_ == start + 1 && !IsDigit(Peek())) {
        return false;
      }
      while (IsDigit(Peek())) {
        const int digit = text_[cursor_++] - '0';
        if (digits < 17) {
          --exponent;
          if (digit != 0 || digits != 0) {
            significand = significand * 10 + digit;
            ++digits;
          }
        }
      }
    } else if (cursor_ == start) {
      return false;
    }
    if (Peek() == 'e' || Peek() == 'E') {
      ++cursor_;
      const bool subtract = TakeMinus();
      if (!IsDigit(Peek())) {
        return false;
      }
      double explicit_exponent = 0;
      while (IsDigit(Peek())) {
        const int digit = text_[cursor_++] - '0';
        if (explicit_exponent < 1e20) {
          explicit_exponent = explicit_exponent * 10 + digit;
        }
      }
      exponent += subtract ? -explicit_exponent : explicit_exponent;
    }
    if (significand == 0 || exponent < -64) {
      value = negative ? -0.0f : 0.0f;
      return true;
    }
    if (exponent > 38) {
      return false;
    }
    const double magnitude = significand * (exponent == 0 ? 1.0 : std::pow(10.0, exponent));
    return PathFloat(negative ? -magnitude : magnitude, value);
  }

  bool ReadFlag(bool& value) {
    SkipSeparator(true);
    const char flag = Peek();
    if (flag != '0' && flag != '1') {
      return false;
    }
    value = flag == '1';
    ++cursor_;
    return true;
  }

  bool ReadPoint(PointF& point, bool relative, bool comma_allowed = true) {
    return ReadNumber(point.x, comma_allowed) && ReadNumber(point.y) &&
           (!relative || (PathFloat(double{point.x} + current_.x, point.x) &&
                          PathFloat(double{point.y} + current_.y, point.y)));
  }

  bool Emit(PathVerb verb, const PointF* points, std::size_t count) {
    if (!FinitePoints(points, count)) {
      return false;
    }
    if (verb_count_ <= kMaxPathCount) {
      ++verb_count_;
    }
    if (point_count_ <= kMaxPathCount) {
      point_count_ += count;
    }
    if (output_ == nullptr) {
      return true;
    }
    switch (verb) {
      case PathVerb::kMoveTo:
        return output_->MoveTo(points[0].x, points[0].y);
      case PathVerb::kLineTo:
        return output_->LineTo(points[0].x, points[0].y);
      case PathVerb::kQuadTo:
        return output_->QuadTo(points[0].x, points[0].y, points[1].x, points[1].y);
      case PathVerb::kCubicTo:
        return output_->CubicTo(points[0].x, points[0].y, points[1].x, points[1].y, points[2].x,
                                points[2].y);
      case PathVerb::kClose:
        return output_->Close();
    }
    return false;
  }

  bool Reflect(PointF& point, char first, char second) const {
    point = current_;
    return (previous_ != first && previous_ != second) ||
           (PathFloat(2.0 * current_.x - control_.x, point.x) &&
            PathFloat(2.0 * current_.y - control_.y, point.y));
  }

  bool ReadArc(bool relative, bool comma_allowed) {
    float rx, ry, rotation;
    bool large, sweep;
    PointF end;
    if (!ReadNumber(rx, comma_allowed) || !ReadNumber(ry) || !ReadNumber(rotation) ||
        !ReadFlag(large) || !ReadFlag(sweep) || !ReadPoint(end, relative)) {
      return false;
    }
    const PointF from = std::exchange(current_, end);
    if (from.x == end.x && from.y == end.y) {
      return true;
    }
    if (rx == 0 || ry == 0) {
      return Emit(PathVerb::kLineTo, &end, 1);
    }
    PointF points[12];
    std::size_t count = 0;
    if (!ArcPoints(from, end, rx, ry, rotation, large, sweep, points, count)) {
      return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
      if (!Emit(PathVerb::kCubicTo, points + i * 3, 3)) {
        return false;
      }
    }
    return true;
  }

  bool ReadCommand(char command, bool comma_allowed) {
    const bool relative = command >= 'a' && command <= 'z';
    const char op = relative ? static_cast<char>(command - 'a' + 'A') : command;
    PointF p[3]{};
    bool ok;
    switch (op) {
      case 'M':
      case 'L':
        if (!ReadPoint(p[0], relative, comma_allowed)) {
          return false;
        }
        current_ = p[0];
        if (op == 'M') {
          first_ = current_;
        }
        ok = Emit(op == 'M' ? PathVerb::kMoveTo : PathVerb::kLineTo, p, 1);
        break;
      case 'H':
      case 'V': {
        float& coordinate = op == 'H' ? current_.x : current_.y;
        float value;
        if (!ReadNumber(value, comma_allowed) ||
            (relative && !PathFloat(double{value} + coordinate, value))) {
          return false;
        }
        coordinate = value;
        ok = Emit(PathVerb::kLineTo, &current_, 1);
        break;
      }
      case 'C':
      case 'S':
        if (!(op == 'C' ? ReadPoint(p[0], relative, comma_allowed) : Reflect(p[0], 'C', 'S')) ||
            !ReadPoint(p[1], relative, op == 'C' || comma_allowed) || !ReadPoint(p[2], relative)) {
          return false;
        }
        control_ = p[1];
        current_ = p[2];
        ok = Emit(PathVerb::kCubicTo, p, 3);
        break;
      case 'Q':
      case 'T':
        if (!(op == 'Q' ? ReadPoint(p[0], relative, comma_allowed) : Reflect(p[0], 'Q', 'T')) ||
            !ReadPoint(p[1], relative, op == 'Q' || comma_allowed)) {
          return false;
        }
        control_ = p[0];
        current_ = p[1];
        ok = Emit(PathVerb::kQuadTo, p, 2);
        break;
      case 'A':
        ok = ReadArc(relative, comma_allowed);
        break;
      case 'Z':
        current_ = first_;
        ok = Emit(PathVerb::kClose, nullptr, 0);
        break;
      default:
        return false;
    }
    previous_ = op;
    return ok;
  }

  const char* text_;
  std::size_t length_;
  PathBuilder* output_;
  std::size_t cursor_ = 0;
  std::size_t verb_count_ = 0;
  std::size_t point_count_ = 0;
  PointF current_{};
  PointF first_{};
  PointF control_{};
  char previous_ = '\0';
  bool started_ = false;
};

int PointsUsed(PathVerb verb) {
  switch (verb) {
    case PathVerb::kMoveTo:
    case PathVerb::kLineTo:
      return 1;
    case PathVerb::kQuadTo:
      return 2;
    case PathVerb::kCubicTo:
      return 3;
    case PathVerb::kClose:
      return 0;
  }
  return -1;
}

class PaintHash {
 public:
  template <typename T>
  void Add(T value) {
    if constexpr (std::is_same_v<T, float>) {
      if (value == 0.0f) {
        value = 0.0f;
      }
    }
    for (uint8_t byte : std::bit_cast<std::array<uint8_t, sizeof(T)>>(value)) {
      value_ = (value_ ^ byte) * 1099511628211ULL;
    }
  }

  void Add(PointF point) {
    Add(point.x);
    Add(point.y);
  }

  void Add(Color color) {
    Add(color.r);
    Add(color.g);
    Add(color.b);
    Add(color.a);
  }

  void Add(const Matrix2D& matrix) {
    Add(matrix.a);
    Add(matrix.b);
    Add(matrix.c);
    Add(matrix.d);
    Add(matrix.tx);
    Add(matrix.ty);
  }

  void Add(const SurfaceView& surface) {
    Add(reinterpret_cast<std::uintptr_t>(surface.data));
    Add(surface.width);
    Add(surface.height);
    Add(surface.stride_bytes);
    Add(surface.format);
  }

  uint64_t value() const { return value_; }

 private:
  uint64_t value_ = 14695981039346656037ULL;
};

template <typename Gradient>
bool HashGradient(const Gradient& gradient, PaintHash& hash) {
  if (gradient.stop_count < 2 || gradient.stop_count > Gradient::kMaxStops ||
      gradient.spread > SpreadMode::kReflect || !gradient.local_transform.IsFinite()) {
    return false;
  }
  hash.Add(gradient.stop_count);
  hash.Add(gradient.spread);
  hash.Add(gradient.local_transform);
  for (int i = 0; i < gradient.stop_count; ++i) {
    const auto& stop = gradient.stops[i];
    if (!std::isfinite(stop.offset)) {
      return false;
    }
    hash.Add(stop.offset);
    hash.Add(stop.color);
  }
  return true;
}

}

bool PathView::Valid() const {
  if (verb_count == 0 || verbs == nullptr || point_count == 0 || points == nullptr ||
      verbs[0] != PathVerb::kMoveTo) {
    return false;
  }
  std::size_t used = 0;
  for (std::size_t i = 0; i < verb_count; ++i) {
    const int count = PointsUsed(verbs[i]);
    if (count < 0 || used + count > point_count) {
      return false;
    }
    used += count;
  }
  return used == point_count && FinitePoints(points, used);
}

RectF PathView::ComputeBounds() const {
  if (Empty() || points == nullptr || point_count == 0) {
    return {};
  }
  RectF bounds{points[0].x, points[0].y, points[0].x, points[0].y};
  for (std::size_t i = 1; i < point_count; ++i) {
    const PointF point = points[i];
    bounds.left = std::min(bounds.left, point.x);
    bounds.top = std::min(bounds.top, point.y);
    bounds.right = std::max(bounds.right, point.x);
    bounds.bottom = std::max(bounds.bottom, point.y);
  }
  return bounds;
}

PathBuilder::PathBuilder(PathVerb* verbs, std::size_t verb_capacity, PointF* points,
                         std::size_t point_capacity)
    : verbs_(verbs),
      verb_capacity_(verbs ? std::min(verb_capacity, kMaxPathCount) : 0),
      points_(points),
      point_capacity_(points ? std::min(point_capacity, kMaxPathCount) : 0) {}

void PathBuilder::Clear() {
  verb_count_ = 0;
  point_count_ = 0;
  overflowed_ = false;
}

bool PathBuilder::Reserve(std::size_t verbs, std::size_t points) {
  if (verbs > verb_capacity_ - verb_count_ || points > point_capacity_ - point_count_) {
    overflowed_ = true;
    return false;
  }
  return true;
}

bool PathBuilder::Append(PathVerb verb, const PointF* points, std::size_t count) {
  return AppendGeometry(&verb, 1, points, count);
}

bool PathBuilder::AppendGeometry(const PathVerb* verbs, std::size_t verb_count,
                                 const PointF* points, std::size_t point_count) {
  if (!FinitePoints(points, point_count) || !Reserve(verb_count, point_count)) {
    return false;
  }
  if (point_count != 0) {
    std::copy_n(points, point_count, points_ + point_count_);
  }
  std::copy_n(verbs, verb_count, verbs_ + verb_count_);
  point_count_ += point_count;
  verb_count_ += verb_count;
  return true;
}

bool PathBuilder::CanContinue() const { return verb_count_ != 0; }

bool PathBuilder::MoveTo(float x, float y) {
  const PointF point{x, y};
  return Append(PathVerb::kMoveTo, &point, 1);
}

bool PathBuilder::LineTo(float x, float y) {
  const PointF point{x, y};
  return CanContinue() && Append(PathVerb::kLineTo, &point, 1);
}

bool PathBuilder::QuadTo(float cx, float cy, float x, float y) {
  const PointF points[] = {{cx, cy}, {x, y}};
  return CanContinue() && Append(PathVerb::kQuadTo, points, 2);
}

bool PathBuilder::CubicTo(float c1x, float c1y, float c2x, float c2y, float x, float y) {
  const PointF points[] = {{c1x, c1y}, {c2x, c2y}, {x, y}};
  return CanContinue() && Append(PathVerb::kCubicTo, points, 3);
}

bool PathBuilder::Close() { return CanContinue() && Append(PathVerb::kClose, nullptr, 0); }

bool PathBuilder::AddRect(float x, float y, float w, float h) {
  if (!(w > 0 && h > 0)) {
    return false;
  }
  const PointF points[] = {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}};
  return AddPolygon(points, std::size(points));
}

bool PathBuilder::AddRoundRect(float x, float y, float w, float h, float rx, float ry) {
  if (!(w > 0 && h > 0) || !Finite({rx, ry}) || !Finite({w, h})) {
    return false;
  }
  rx = std::clamp(rx, 0.0f, w * 0.5f);
  ry = std::clamp(ry, 0.0f, h * 0.5f);
  if (rx == 0 || ry == 0) {
    return AddRect(x, y, w, h);
  }
  const float right = x + w;
  const float bottom = y + h;
  const float dx = rx * (1.0f - kKappa);
  const float dy = ry * (1.0f - kKappa);
  const PointF points[] = {
      {x + rx, y},          {right - rx, y},      {right - dx, y},      {right, y + dy},
      {right, y + ry},      {right, bottom - ry}, {right, bottom - dy}, {right - dx, bottom},
      {right - rx, bottom}, {x + rx, bottom},     {x + dx, bottom},     {x, bottom - dy},
      {x, bottom - ry},     {x, y + ry},          {x, y + dy},          {x + dx, y},
      {x + rx, y},
  };
  constexpr PathVerb verbs[] = {
      PathVerb::kMoveTo,  PathVerb::kLineTo, PathVerb::kCubicTo, PathVerb::kLineTo,
      PathVerb::kCubicTo, PathVerb::kLineTo, PathVerb::kCubicTo, PathVerb::kLineTo,
      PathVerb::kCubicTo, PathVerb::kClose,
  };
  return AppendGeometry(verbs, std::size(verbs), points, std::size(points));
}

bool PathBuilder::AddCircle(float cx, float cy, float r) { return AddEllipse(cx, cy, r, r); }

bool PathBuilder::AddEllipse(float cx, float cy, float rx, float ry) {
  if (!(rx > 0 && ry > 0) || !Finite({rx, ry})) {
    return false;
  }
  const float dx = rx * kKappa;
  const float dy = ry * kKappa;
  const PointF points[] = {
      {cx + rx, cy},      {cx + rx, cy + dy}, {cx + dx, cy + ry}, {cx, cy + ry},
      {cx - dx, cy + ry}, {cx - rx, cy + dy}, {cx - rx, cy},      {cx - rx, cy - dy},
      {cx - dx, cy - ry}, {cx, cy - ry},      {cx + dx, cy - ry}, {cx + rx, cy - dy},
      {cx + rx, cy},
  };
  constexpr PathVerb verbs[] = {
      PathVerb::kMoveTo,  PathVerb::kCubicTo, PathVerb::kCubicTo,
      PathVerb::kCubicTo, PathVerb::kCubicTo, PathVerb::kClose,
  };
  return AppendGeometry(verbs, std::size(verbs), points, std::size(points));
}

bool PathBuilder::AddPolygon(const PointF* pts, std::size_t count, bool close) {
  if (pts == nullptr || count < 2) {
    return false;
  }
  if (count > kMaxPathCount) {
    overflowed_ = true;
    return false;
  }
  if (!Reserve(count + close, count) || !FinitePoints(pts, count)) {
    return false;
  }
  std::memmove(points_ + point_count_, pts, count * sizeof(PointF));
  verbs_[verb_count_++] = PathVerb::kMoveTo;
  std::fill_n(verbs_ + verb_count_, count - 1, PathVerb::kLineTo);
  verb_count_ += count - 1;
  if (close) {
    verbs_[verb_count_++] = PathVerb::kClose;
  }
  point_count_ += count;
  return true;
}

bool PathBuilder::AddSvgPath(const char* d, std::size_t length) {
  const PathBuilder saved = *this;
  SvgPathParser preflight(d, length);
  if (!preflight.Parse() || !Reserve(preflight.verb_count(), preflight.point_count())) {
    return false;
  }
  if (!SvgPathParser(d, length, this).Parse()) {
    *this = saved;
    return false;
  }
  return true;
}

bool PathBuilder::AddSvgPath(const char* d) {
  return d != nullptr && AddSvgPath(d, std::strlen(d));
}

PathView PathBuilder::View() const {
  return {verbs_, points_, static_cast<uint16_t>(verb_count_), static_cast<uint16_t>(point_count_)};
}

bool PathBuilder::Overflowed() const { return overflowed_; }
std::size_t PathBuilder::VerbCount() const { return verb_count_; }
std::size_t PathBuilder::PointCount() const { return point_count_; }

OwnedPath::~OwnedPath() { Destroy(); }

OwnedPath::OwnedPath(OwnedPath&& other) noexcept { *this = std::move(other); }

OwnedPath& OwnedPath::operator=(OwnedPath&& other) noexcept {
  if (this != &other) {
    Destroy();
    allocator_ = std::exchange(other.allocator_, nullptr);
    verbs_ = std::exchange(other.verbs_, nullptr);
    points_ = std::exchange(other.points_, nullptr);
    verbs_req_ = std::exchange(other.verbs_req_, {});
    points_req_ = std::exchange(other.points_req_, {});
    builder_ = std::exchange(other.builder_, {});
    version_ = std::exchange(other.version_, 0);
  }
  return *this;
}

RenderStatus OwnedPath::Create(IAllocator& allocator, std::size_t verb_capacity,
                               std::size_t point_capacity, MemoryDomain domain) {
  if (verb_capacity == 0 || verb_capacity > kMaxPathCount || point_capacity == 0 ||
      point_capacity > kMaxPathCount) {
    return RenderStatus::kInvalidConfig;
  }
  const AllocRequest verbs_req{verb_capacity * sizeof(PathVerb), alignof(PathVerb), domain};
  const AllocRequest points_req{point_capacity * sizeof(PointF), alignof(PointF), domain};
  void* verbs = allocator.Allocate(verbs_req);
  if (verbs == nullptr) {
    return RenderStatus::kScratchExhausted;
  }
  void* points = allocator.Allocate(points_req);
  if (points == nullptr || reinterpret_cast<std::uintptr_t>(points) % alignof(PointF) != 0) {
    if (points != nullptr) {
      allocator.Deallocate(points, points_req);
    }
    allocator.Deallocate(verbs, verbs_req);
    return RenderStatus::kScratchExhausted;
  }
  const uint32_t version = version_;
  Destroy();
  allocator_ = &allocator;
  verbs_ = ::new (verbs) PathVerb[verb_capacity];
  points_ = ::new (points) PointF[point_capacity];
  verbs_req_ = verbs_req;
  points_req_ = points_req;
  builder_ = {verbs_, verb_capacity, points_, point_capacity};
  version_ = version;
  MarkDirty();
  return RenderStatus::kOk;
}

RenderStatus OwnedPath::CreateFromSvg(IAllocator& allocator, const char* d, std::size_t length,
                                      MemoryDomain domain) {
  SvgPathParser preflight(d, length);
  if (!preflight.Parse() || preflight.verb_count() == 0) {
    return RenderStatus::kInvalidConfig;
  }
  if (preflight.verb_count() > kMaxPathCount || preflight.point_count() > kMaxPathCount) {
    return RenderStatus::kScratchExhausted;
  }
  OwnedPath replacement;
  const RenderStatus status =
      replacement.Create(allocator, preflight.verb_count(), preflight.point_count(), domain);
  if (status != RenderStatus::kOk) {
    return status;
  }
  if (!SvgPathParser(d, length, &replacement.builder_).Parse()) {
    return RenderStatus::kInvalidConfig;
  }
  replacement.version_ = version_;
  replacement.MarkDirty();
  *this = std::move(replacement);
  return RenderStatus::kOk;
}

RenderStatus OwnedPath::CreateFromSvg(IAllocator& allocator, const char* d, MemoryDomain domain) {
  return d == nullptr ? RenderStatus::kInvalidConfig
                      : CreateFromSvg(allocator, d, std::strlen(d), domain);
}

RenderStatus OwnedPath::Reserve(IAllocator& allocator, std::size_t verb_capacity,
                                std::size_t point_capacity, MemoryDomain domain) {
  if (verb_capacity == 0 || verb_capacity > kMaxPathCount || point_capacity == 0 ||
      point_capacity > kMaxPathCount) {
    return RenderStatus::kInvalidConfig;
  }
  if (verb_capacity <= VerbCapacity() && point_capacity <= PointCapacity()) {
    return RenderStatus::kOk;
  }
  OwnedPath replacement;
  const RenderStatus status = replacement.Create(allocator, std::max(verb_capacity, VerbCapacity()),
                                                 std::max(point_capacity, PointCapacity()), domain);
  if (status != RenderStatus::kOk) {
    return status;
  }
  if (builder_.verb_count_ != 0 &&
      !replacement.builder_.AppendGeometry(builder_.verbs_, builder_.verb_count_, builder_.points_,
                                           builder_.point_count_)) {
    return RenderStatus::kInvalidConfig;
  }
  replacement.builder_.overflowed_ = builder_.overflowed_;
  replacement.version_ = version_;
  replacement.MarkDirty();
  *this = std::move(replacement);
  return RenderStatus::kOk;
}

void OwnedPath::Destroy() {
  if (allocator_ != nullptr) {
    allocator_->Deallocate(points_, points_req_);
    allocator_->Deallocate(verbs_, verbs_req_);
  }
  allocator_ = nullptr;
  verbs_ = nullptr;
  points_ = nullptr;
  verbs_req_ = {};
  points_req_ = {};
  builder_ = {};
  version_ = 0;
}

bool OwnedPath::Valid() const { return allocator_ != nullptr; }
PathBuilder& OwnedPath::Builder() { return builder_; }
const PathBuilder& OwnedPath::Builder() const { return builder_; }
PathView OwnedPath::View() const { return builder_.View(); }
uint32_t OwnedPath::Version() const { return version_; }
std::size_t OwnedPath::VerbCapacity() const { return verbs_req_.bytes / sizeof(PathVerb); }
std::size_t OwnedPath::PointCapacity() const { return points_req_.bytes / sizeof(PointF); }

void OwnedPath::MarkDirty() {
  if (Valid() && ++version_ == 0) {
    version_ = 1;
  }
}

namespace detail {

bool HashStrokePattern(const StrokePattern& pattern, uint64_t& value) {
  if (pattern.dash_count > StrokePattern::kMaxDashCount || !std::isfinite(pattern.dash_offset) ||
      !std::isfinite(pattern.trim_offset) ||
      !(pattern.trim_start >= 0 && pattern.trim_start <= 1) ||
      !(pattern.trim_end >= 0 && pattern.trim_end <= 1)) {
    return false;
  }
  PaintHash hash;
  hash.Add(value);
  hash.Add(pattern.dash_count);
  float total = 0;
  for (std::size_t i = 0; i < pattern.dash_count; ++i) {
    const float dash = pattern.dashes[i];
    if (!(dash >= 0) || !std::isfinite(dash)) {
      return false;
    }
    total += dash;
    hash.Add(dash);
  }
  if (pattern.dash_count != 0 && (!(total > 0) || !std::isfinite(total))) {
    return false;
  }
  hash.Add(pattern.dash_offset);
  hash.Add(pattern.trim_start);
  hash.Add(pattern.trim_end);
  hash.Add(pattern.trim_offset);
  value = hash.value();
  return true;
}

}

bool Canvas::HashVectorPaint(const Paint& paint, uint64_t& value) {
  PaintHash hash;
  hash.Add(paint.type);
  hash.Add(paint.color);
  switch (paint.type) {
    case PaintType::kSolid:
      break;
    case PaintType::kLinearGradient: {
      const auto* linear = paint.shader.linear;
      if (linear == nullptr || !Finite(linear->p0) || !Finite(linear->p1) ||
          !HashGradient(*linear, hash)) {
        return false;
      }
      hash.Add(linear->p0);
      hash.Add(linear->p1);
      break;
    }
    case PaintType::kRadialGradient: {
      const auto* radial = paint.shader.radial;
      if (radial == nullptr || !Finite(radial->center) || !std::isfinite(radial->radius) ||
          radial->radius < 0 || !HashGradient(*radial, hash)) {
        return false;
      }
      hash.Add(radial->center);
      hash.Add(radial->radius);
      break;
    }
    case PaintType::kPattern: {
      const auto* pattern = paint.shader.pattern;
      if (pattern == nullptr || !pattern->surface.Valid() || !pattern->local_transform.IsFinite() ||
          pattern->tile_x > TileMode::kMirror || pattern->tile_y > TileMode::kMirror ||
          pattern->sample_mode > SampleMode::kBilinear) {
        return false;
      }
      hash.Add(pattern->surface);
      hash.Add(pattern->local_transform);
      hash.Add(pattern->tile_x);
      hash.Add(pattern->tile_y);
      hash.Add(pattern->sample_mode);
      break;
    }
    case PaintType::kConicGradient: {
      const auto* conic = paint.shader.conic;
      if (conic == nullptr || !Finite(conic->center) || !std::isfinite(conic->start_angle_rad) ||
          !std::isfinite(conic->sweep_angle_rad) || !HashGradient(*conic, hash)) {
        return false;
      }
      hash.Add(conic->center);
      hash.Add(conic->start_angle_rad);
      hash.Add(conic->sweep_angle_rad);
      break;
    }
    default:
      return false;
  }
  value = hash.value();
  return true;
}

}

#endif
