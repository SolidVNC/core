// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <cmath>
#include <limits>
#include <sstream>

// An old C library can have wrong functions. Refer to src/base/classic_math.cpp.
TEST_CASE("The mathematical functions are correct") {
    // The compiler must not calculate the results.
    volatile double number = 2.75, exponent = 2.75, negative = -7.5, large = 1e10, small = 0.3;
    CHECK(std::floor(number) == 2);
    CHECK(std::floor(negative) == -8);
    CHECK(std::ceil(number) == 3);
    CHECK(std::ceil(negative) == -7);
    CHECK(std::trunc(negative) == -7);
    CHECK(std::round(negative) == -8);
    CHECK(std::rint(negative) == -8);
    CHECK(std::floor(large) == 1e10);
    CHECK(std::fabs(negative) == 7.5);
    CHECK(std::lrint(number) == 3);
    CHECK(std::lround(negative) == -8);
    CHECK(std::sqrt(large) == 1e5);
    CHECK(std::sqrt(small) == doctest::Approx(0.547722557505166).epsilon(1e-14));
    CHECK(std::hypot(number, negative) == doctest::Approx(7.98827265).epsilon(1e-8));
    CHECK(std::fmod(negative, number) == -2);
    CHECK(std::ldexp(number, 10) == 2816);
    CHECK(std::pow(number, exponent) == doctest::Approx(16.1497167).epsilon(1e-8));
    CHECK(std::log(small) == doctest::Approx(-1.2039728).epsilon(1e-6));
    CHECK(std::atan2(negative, number) == doctest::Approx(-1.2193515).epsilon(1e-6));
    int power = 0;
    CHECK(std::frexp(negative, &power) == -0.9375);
    CHECK(power == 3);
    double whole = 0;
    CHECK(std::modf(negative, &whole) == -0.5);
    CHECK(whole == -7);
    volatile double infinity = std::numeric_limits<double>::infinity(), same = infinity;
    CHECK(std::isinf(infinity));
    CHECK(std::isnan(infinity - same));
    CHECK(std::isfinite(number));
    CHECK(std::signbit(negative));
}

TEST_CASE("A stream reads a number") {
    std::istringstream text("-2.5e2");
    double value = 0;
    CHECK(static_cast<bool>(text >> value));
    CHECK(value == -250);
}
