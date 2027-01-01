// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Functions of the C library for numbers of the type double. The C library of
// clang-retro for the classic Mac OS reads the two halves of a double in the
// wrong sequence. Then, for example, the result of floor(2.75) is 0. These
// functions replace the wrong ones in all the code of a program.
//
// The test "The mathematical functions are correct" in tests/base examines
// them. Remove this file when the test passes without it.
#include <math.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <utility>

// The header defines some of the names as macros.
#undef fpclassify
#undef isfinite
#undef isinf
#undef isnan
#undef signbit

namespace {

constexpr std::uint64_t kSign = std::uint64_t{1} << 63;
constexpr int kFraction = 52;  ///< The bits of the fraction.
constexpr int kBias = 1023;    ///< The exponent of 1.
constexpr int kSpecial = 2047; ///< The exponent of infinity and of NaN.
constexpr double kWhole = 4503599627370496.0;  ///< From 2^52, each number is an integer.

std::uint64_t bitsOf(double value) { return std::bit_cast<std::uint64_t>(value); }
double fromBits(std::uint64_t bits) { return std::bit_cast<double>(bits); }

/** Get the exponent in the bits of a number, 0 to kSpecial. */
int exponentOf(double value) { return static_cast<int>(bitsOf(value) >> kFraction) & kSpecial; }

/** Get a number without its sign. */
double absolute(double value) { return fromBits(bitsOf(value) & ~kSign); }

/** Give a number the sign of a different number. */
double withSign(double value, double sign) { return fromBits((bitsOf(value) & ~kSign) | (bitsOf(sign) & kSign)); }

/** Tell if a number is infinity or NaN. */
bool isSpecial(double value) { return exponentOf(value) == kSpecial; }

/** Tell if a number is NaN. */
bool isNotNumber(double value) { return isSpecial(value) && bitsOf(value) << (64 - kFraction) != 0; }

/** Remove the fraction of a number. */
double withoutFraction(double value) {
    const int exponent = exponentOf(value) - kBias;
    if (exponent < 0) return withSign(0, value);
    if (exponent >= kFraction) return value;
    return fromBits(bitsOf(value) & ~((std::uint64_t{1} << (kFraction - exponent)) - 1));
}

/**
 * Multiply a number by a power of two.
 * @param value  The number.
 * @param power  The power.
 */
double scale(double value, int power) {
    power = std::clamp(power, -3000, 3000);
    while (power != 0) {
        const int step = std::clamp(power, 1 - kBias, kBias);
        value *= fromBits(static_cast<std::uint64_t>(step + kBias) << kFraction);
        power -= step;
    }
    return value;
}

/**
 * Divide a number into a part from 0.5 to 1 and a power of two.
 * @param value  The number.
 * @param power  It gets the power.
 */
double split(double value, int& power) {
    power = 0;
    if (value == 0 || isSpecial(value)) return value;
    if (exponentOf(value) == 0) {  // A very small number.
        const double part = split(value * 18014398509481984.0, power);
        power -= 54;
        return part;
    }
    power = exponentOf(value) - kBias + 1;
    return fromBits((bitsOf(value) & ~(std::uint64_t{kSpecial} << kFraction)) |
                    static_cast<std::uint64_t>(kBias - 1) << kFraction);
}

/** Calculate a square root with the method of Newton. */
double root(double value) {
    if (value == 0 || isNotNumber(value)) return value;
    if (value < 0) return fromBits(static_cast<std::uint64_t>(2 * kSpecial + 1) << (kFraction - 1));
    if (isSpecial(value)) return value;
    int power = 0;
    double part = split(value, power);
    if (power % 2 != 0) {
        part *= 2;
        --power;
    }
    // part is from 0.5 to 2. The line is not more than 4% wrong, thus four steps are sufficient.
    double result = 0.42 + 0.59 * part;
    for (int step = 0; step < 5; ++step) result = 0.5 * (result + part / result);
    return scale(result, power / 2);
}

/** Round a number to the nearest integer, and a number in the middle to the even one. */
double nearest(double value) {
    const double size = absolute(value);
    if (!(size < kWhole)) return value;
    volatile double sum = size + kWhole;  // The sum has no space for a fraction.
    return withSign(sum - kWhole, value);
}

/** Round a number to the nearest integer, and a number in the middle away from 0. */
double nearestAway(double value) {
    const double whole = withoutFraction(value);
    return absolute(value - whole) >= 0.5 ? whole + withSign(1, value) : withSign(whole, value);
}

/** Calculate the rest of a division. The result has the sign of the first number. */
double rest(double value, double divisor) {
    double left = absolute(value);
    const double size = absolute(divisor);
    if (size == 0 || isSpecial(value) || isNotNumber(divisor)) return fromBits(0x7FF8000000000000u);
    if (isSpecial(divisor)) return value;
    int high = 0, low = 0;
    split(size, low);
    while (left >= size) {
        split(left, high);
        const double part = scale(size, high - low);
        left -= part <= left ? part : scale(size, high - low - 1);
    }
    return withSign(left, value);
}

}  // namespace

extern "C" {

double fabs(double value) { return absolute(value); }
double copysign(double value, double sign) { return withSign(value, sign); }
double trunc(double value) { return withoutFraction(value); }
double rint(double value) { return nearest(value); }
double nearbyint(double value) { return nearest(value); }
double round(double value) { return nearestAway(value); }
double sqrt(double value) { return root(value); }
double scalbn(double value, int power) { return scale(value, power); }
double scalbln(double value, long power) { return scale(value, static_cast<int>(std::clamp(power, -3000L, 3000L))); }
double ldexp(double value, int power) { return scale(value, power); }
double frexp(double value, int* power) { return split(value, *power); }
double fmod(double value, double divisor) { return rest(value, divisor); }
long lrint(double value) { return static_cast<long>(nearest(value)); }
long long llrint(double value) { return static_cast<long long>(nearest(value)); }
long lround(double value) { return static_cast<long>(nearestAway(value)); }
long long llround(double value) { return static_cast<long long>(nearestAway(value)); }

double floor(double value) {
    const double whole = withoutFraction(value);
    return whole > value ? whole - 1 : whole;
}

double ceil(double value) { return -floor(-value); }

double modf(double value, double* whole) {
    *whole = withoutFraction(value);
    return withSign(isSpecial(value) && !isNotNumber(value) ? 0 : value - *whole, value);
}

double hypot(double x, double y) {
    double large = absolute(x), small = absolute(y);
    if (large < small) std::swap(large, small);
    if (large == 0 || isSpecial(large)) return large;
    const double part = small / large;
    return large * root(1 + part * part);
}

int ilogb(double value) {
    if (isSpecial(value)) return isNotNumber(value) ? FP_ILOGBNAN : 0x7FFFFFFF;
    if (value == 0) return FP_ILOGB0;
    int power = 0;
    split(value, power);
    return power - 1;
}

double logb(double value) {
    if (isSpecial(value)) return value * value;
    return value == 0 ? -HUGE_VAL : ilogb(value);
}

int __fpclassifyd(double value) {
    if (isSpecial(value)) return isNotNumber(value) ? FP_NAN : FP_INFINITE;
    if (exponentOf(value) != 0) return FP_NORMAL;
    return value == 0 ? FP_ZERO : FP_SUBNORMAL;
}

int __isnand(double value) { return isNotNumber(value); }
int __isinfd(double value) { return isSpecial(value) && !isNotNumber(value); }
int __finite(double value) { return !isSpecial(value); }
int __signbitd(double value) { return (bitsOf(value) & kSign) != 0; }

/**
 * Replaces strtod(), which reports an error for each number in this C library.
 * Then the streams of C++ cannot read a number. sscanf() does not have the error.
 * @param text  The text.
 * @param end   It gets the position after the number. It can be null.
 * @return The number, or 0.
 */
double strtod(const char* text, char** end) {
    double value = 0;
    int size = 0;
    if (std::sscanf(text, "%lf%n", &value, &size) != 1) size = 0;
    if (end != nullptr) *end = const_cast<char*>(text) + size;
    return size != 0 ? value : 0;
}

#if __LDBL_MANT_DIG__ == __DBL_MANT_DIG__
// The type long double is the same as double.
long double fabsl(long double value) { return fabs(value); }
long double floorl(long double value) { return floor(value); }
long double ceill(long double value) { return ceil(value); }
long double truncl(long double value) { return trunc(value); }
long double roundl(long double value) { return round(value); }
long double rintl(long double value) { return rint(value); }
long double sqrtl(long double value) { return sqrt(value); }
long double frexpl(long double value, int* power) { return frexp(value, power); }
long double ldexpl(long double value, int power) { return ldexp(value, power); }
long double scalbnl(long double value, int power) { return scalbn(value, power); }
long double strtold(const char* text, char** end) { return strtod(text, end); }
int __fpclassifyl(long double value) { return __fpclassifyd(value); }
int __isnanl(long double value) { return __isnand(value); }
int __isinfl(long double value) { return __isinfd(value); }
int __finitel(long double value) { return __finite(value); }
int __signbitl(long double value) { return __signbitd(value); }
#endif

}  // extern "C"
