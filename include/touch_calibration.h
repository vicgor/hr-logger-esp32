#pragma once
#include <algorithm>
#include <cmath>
#include "xpt2046.h"

namespace xpt2046 {
// Landscape ILI9341. Fit and validation use different locations.
constexpr int kWidth = 320, kHeight = 240;
constexpr Point kFit[] = {{44, 44}, {275, 44}, {44, 195}};
constexpr int kFitCount = 3, kChecks = 9, kTolerancePx = 5;

inline bool check_target(int index, Point& target) {
  if (index < 0 || index >= kChecks) return false;
  constexpr int xs[] = {24, 160, 295};
  constexpr int ys[] = {24, 120, 215};
  target = {xs[index % 3], ys[index / 3]};
  return true;
}

struct Pixel {
  double x, y;
  Point rounded() const { return {int(std::lround(x)), int(std::lround(y))}; }
};

inline bool within_tolerance(Pixel p, Point target) {
  const double dx = p.x - target.x, dy = p.y - target.y;
  return dx * dx + dy * dy <= kTolerancePx * kTolerancePx;
}

class Calibration {
 public:
  bool fit(const Point (&raw)[kFitCount]) {
    origin_ = raw[0];
    horizontal_ = offset(raw[1]);
    vertical_ = offset(raw[2]);
    determinant_ = cross(horizontal_, vertical_);
    return valid();
  }

  bool map(Point raw, Pixel& result) const {
    if (!valid()) return false;
    const auto d = offset(raw);
    result = {kFit[0].x + double(cross(d, vertical_)) * (kFit[1].x - kFit[0].x) / determinant_,
              kFit[0].y + double(cross(horizontal_, d)) * (kFit[2].y - kFit[0].y) / determinant_};
    return true;
  }

 private:
  Point origin_{}, horizontal_{}, vertical_{};
  int determinant_ = 0;
  bool valid() const { return std::abs(determinant_) >= 1000000; }
  Point offset(Point p) const { return {p.x - origin_.x, p.y - origin_.y}; }
  static int cross(Point a, Point b) { return a.x * b.y - a.y * b.x; }
};

constexpr int kWindow = 5;
constexpr int kMaxDeviation = 40;  // Raw ADC counts per axis, verify on the panel.

inline bool stable_median(const Point (&points)[kWindow], Point& result) {
  int xs[kWindow], ys[kWindow];
  for (int i = 0; i < kWindow; ++i) {
    xs[i] = points[i].x;
    ys[i] = points[i].y;
  }
  std::sort(xs, xs + kWindow);
  std::sort(ys, ys + kWindow);
  result = {xs[kWindow / 2], ys[kWindow / 2]};
  int inliers = 0;
  for (auto p : points) {
    if (std::abs(p.x - result.x) <= kMaxDeviation &&
        std::abs(p.y - result.y) <= kMaxDeviation) ++inliers;
  }
  return inliers >= kWindow - 1;
}
}  // namespace xpt2046
