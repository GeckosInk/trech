#pragma once

#include <array>
#include <cmath>

// Small fixed-size vector helpers shared by the solid and debris methods.
namespace trech::vec {
using V = std::array<double, 3>;
inline V add(const V& a, const V& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline V sub(const V& a, const V& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline V scale(const V& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
inline double dot(const V& a, const V& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline V cross(const V& a, const V& b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
inline double norm(const V& a) { return std::sqrt(dot(a, a)); }
inline void axpy(V& y, double s, const V& x) {
  y[0] += s * x[0];
  y[1] += s * x[1];
  y[2] += s * x[2];
}
inline V unit(const V& a, const V& fallback = {0, 0, 1}) {
  const double n = norm(a);
  return n > 1e-300 ? scale(a, 1.0 / n) : fallback;
}
}  // namespace trech::vec
