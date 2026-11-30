#pragma once

#include <algorithm>
#include <cmath>
#include <limits>

#include "mooncake_ui/render/types.h"

namespace mcui::render {

struct PointF {
  float x = 0.0f;
  float y = 0.0f;
};

struct Matrix2D {
  float a = 1.0f;
  float b = 0.0f;
  float c = 0.0f;
  float d = 1.0f;
  float tx = 0.0f;
  float ty = 0.0f;

  static constexpr Matrix2D Identity() { return {}; }
  static constexpr Matrix2D Translate(float dx, float dy) { return {.tx = dx, .ty = dy}; }
  static constexpr Matrix2D Scale(float sx, float sy) { return {.a = sx, .d = sy}; }

  static Matrix2D Rotate(float radians) {
    const float cosine = std::cos(radians);
    const float sine = std::sin(radians);
    return {cosine, sine, -sine, cosine, 0.0f, 0.0f};
  }

  static constexpr Matrix2D Multiply(const Matrix2D& lhs, const Matrix2D& rhs) {
    return {
        lhs.a * rhs.a + lhs.c * rhs.b,
        lhs.b * rhs.a + lhs.d * rhs.b,
        lhs.a * rhs.c + lhs.c * rhs.d,
        lhs.b * rhs.c + lhs.d * rhs.d,
        lhs.a * rhs.tx + lhs.c * rhs.ty + lhs.tx,
        lhs.b * rhs.tx + lhs.d * rhs.ty + lhs.ty,
    };
  }

  constexpr bool IsIdentity() const {
    return a == 1.0f && b == 0.0f && c == 0.0f && d == 1.0f && tx == 0.0f && ty == 0.0f;
  }

  bool IsFinite() const {
    return std::isfinite(a) && std::isfinite(b) && std::isfinite(c) && std::isfinite(d) &&
           std::isfinite(tx) && std::isfinite(ty);
  }

  bool Invert(Matrix2D& out) const {
    const float det = a * d - b * c;
    if (!IsFinite() || !std::isfinite(det) || std::abs(det) <= 1e-6f) {
      return false;
    }
    const float reciprocal = 1.0f / det;
    Matrix2D inverse{d * reciprocal, -b * reciprocal, -c * reciprocal, a * reciprocal};
    inverse.tx = -(inverse.a * tx + inverse.c * ty);
    inverse.ty = -(inverse.b * tx + inverse.d * ty);
    if (!inverse.IsFinite()) {
      return false;
    }
    out = inverse;
    return true;
  }

  constexpr PointF TransformPoint(PointF p) const {
    return {a * p.x + c * p.y + tx, b * p.x + d * p.y + ty};
  }

  Rect TransformBounds(const Rect& rect) const;
};

namespace detail {

inline bool IsIntegerTranslation(const Matrix2D& matrix) {
  return matrix.a == 1.0f && matrix.b == 0.0f && matrix.c == 0.0f && matrix.d == 1.0f &&
         std::isfinite(matrix.tx) && std::isfinite(matrix.ty) &&
         matrix.tx == std::trunc(matrix.tx) && matrix.ty == std::trunc(matrix.ty);
}

inline Rect AffineBounds(const Matrix2D& matrix, PointF lo, PointF hi, PointF clip_lo,
                         PointF clip_hi) {
  const PointF p0 = matrix.TransformPoint(lo);
  const PointF p1 = matrix.TransformPoint({hi.x, lo.y});
  const PointF p2 = matrix.TransformPoint({lo.x, hi.y});
  const PointF p3 = matrix.TransformPoint(hi);
  if (std::isnan(p0.x) || std::isnan(p0.y) || std::isnan(p1.x) || std::isnan(p1.y) ||
      std::isnan(p2.x) || std::isnan(p2.y) || std::isnan(p3.x) || std::isnan(p3.y)) {
    return {};
  }
  const float left = std::max(clip_lo.x, std::floor(std::min({p0.x, p1.x, p2.x, p3.x})));
  const float top = std::max(clip_lo.y, std::floor(std::min({p0.y, p1.y, p2.y, p3.y})));
  const float right = std::min(clip_hi.x, std::ceil(std::max({p0.x, p1.x, p2.x, p3.x})));
  const float bottom = std::min(clip_hi.y, std::ceil(std::max({p0.y, p1.y, p2.y, p3.y})));
  constexpr float kMax = std::numeric_limits<int16_t>::max();
  if (left >= right || top >= bottom || left > kMax || top > kMax) {
    return {};
  }
  return {static_cast<int16_t>(left), static_cast<int16_t>(top),
          static_cast<int16_t>(std::min(kMax, right - left)),
          static_cast<int16_t>(std::min(kMax, bottom - top))};
}

}

inline Rect Matrix2D::TransformBounds(const Rect& rect) const {
  if (rect.Empty() || !IsFinite()) {
    return {};
  }
  constexpr float kMin = std::numeric_limits<int16_t>::min();
  constexpr float kMax = std::numeric_limits<int16_t>::max();
  return detail::AffineBounds(*this, {static_cast<float>(rect.x), static_cast<float>(rect.y)},
                              {static_cast<float>(int32_t{rect.x} + rect.width),
                               static_cast<float>(int32_t{rect.y} + rect.height)},
                              {kMin, kMin}, {kMax, kMax});
}

}
