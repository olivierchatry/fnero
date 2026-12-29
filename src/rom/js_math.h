#pragma once
// JavaScript Number semantics: the golden runs of the simulation were recorded in V8, and it must match them
// bit for bit. Shared by rom/ and engine/.
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <limits>

namespace fnero {

// ECMAScript ToInt32, applied by every JS bitwise operator to a number.
inline int32_t toInt32(double v) {
  if (!std::isfinite(v)) return 0;
  const double t = std::trunc(v);
  if (t >= -2147483648.0 && t <= 2147483647.0) return static_cast<int32_t>(t);
  double m = std::fmod(t, 4294967296.0);
  if (m < 0) m += 4294967296.0;
  return static_cast<int32_t>(static_cast<uint32_t>(m));
}

// Math.round, as V8 computes it (ties toward +Infinity, keeps -0).
inline double jsRound(double x) {
  if (!std::isfinite(x)) return x;
  const double c = std::ceil(x);
  return c - 0.5 <= x ? c : c - 1;
}

// Math.sign (keeps ±0 and NaN).
inline double jsSign(double x) { return x > 0 ? 1.0 : x < 0 ? -1.0 : x; }

// Math.hypot(a, b) exactly as V8 computes it (builtins/math.tq MathHypot): scale by the
// larger magnitude, Kahan-sum the squares, then sqrt(sum) * max. It is not libm: Apple's
// std::hypot differs in the last ulp for about a third of inputs, which shifted hull
// contact separations and broke the match with the golden runs. Needs -ffp-contract=off.
inline double jsHypot(double a, double b) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
  if (std::isnan(a) || std::isnan(b)) {
    if (std::isinf(a) || std::isinf(b)) return std::numeric_limits<double>::infinity();
    return std::numeric_limits<double>::quiet_NaN();
  }
  const double absA = std::abs(a), absB = std::abs(b);
  const double max = absA > absB ? absA : absB;
  if (max == std::numeric_limits<double>::infinity()) return max;
  if (max == 0) return 0;
  double sum = 0, compensation = 0;
  for (const double value : {absA, absB}) {
    const double n = value / max;
    const double summand = n * n - compensation;
    const double preliminary = sum + summand;
    compensation = (preliminary - sum) - summand;
    sum = preliminary;
  }
  return std::sqrt(sum) * max;
}

// Math.sin, Math.cos and Math.atan2 exactly as V8 computes them (fdlibm, see js_math.cpp).
// Use these everywhere in the simulation; rendering keeps std:: math.
double jsSin(double x);
double jsCos(double x);
double jsAtan2(double y, double x);

}  // namespace fnero
