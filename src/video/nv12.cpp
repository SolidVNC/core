// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "nv12.h"

#include <algorithm>

namespace solidvnc::video {
namespace {

constexpr int kBits = 14;  ///< The factors are integers with this number of fraction bits.
constexpr int kHalf = 1 << (kBits - 1);

/** The factors of a rule. */
struct Factors {
    /**
     * Calculate the factors.
     * @param colors  The rule.
     */
    explicit Factors(ColorRule colors) {
        const double red = colors.matrix == ColorMatrix::Bt709 ? 0.2126 : 0.299;
        const double blue = colors.matrix == ColorMatrix::Bt709 ? 0.0722 : 0.114;
        const double green = 1 - red - blue;
        const double lumaRange = colors.fullRange ? 1 : 219.0 / 255;
        const double chromaRange = colors.fullRange ? 1 : 224.0 / 255;
        black = colors.fullRange ? 0 : 16;

        lumaRed = whole(red * lumaRange);
        lumaBlue = whole(blue * lumaRange);
        lumaGreen = whole(lumaRange) - lumaRed - lumaBlue;
        const double blueScale = chromaRange / (2 * (1 - blue));
        const double redScale = chromaRange / (2 * (1 - red));
        uRed = whole(-red * blueScale);
        uBlue = whole((1 - blue) * blueScale);
        uGreen = -uRed - uBlue;  // A gray pixel has no color.
        vRed = whole((1 - red) * redScale);
        vBlue = whole(-blue * redScale);
        vGreen = -vRed - vBlue;

        light = whole(1 / lumaRange);
        redFromV = whole(1 / redScale);
        blueFromU = whole(1 / blueScale);
        greenFromU = whole(-blue / green / blueScale);
        greenFromV = whole(-red / green / redScale);
    }

    /**
     * Change a factor to an integer.
     * @param factor  The factor.
     */
    static int whole(double factor) {
        return static_cast<int>(factor * (1 << kBits) + (factor < 0 ? -0.5 : 0.5));
    }

    int black;
    int lumaRed, lumaGreen, lumaBlue;
    int uRed, uGreen, uBlue;
    int vRed, vGreen, vBlue;
    int light, redFromV, blueFromU, greenFromU, greenFromV;
};

/**
 * Get one color of a pixel.
 * @param pixel  The pixel.
 * @param shift  The position: 16 for red, 8 for green, 0 for blue.
 */
int part(Pixel pixel, int shift) { return static_cast<int>(pixel >> shift & 255); }

/**
 * Remove the fraction, and put the value in the range of a byte.
 * @param value  The value.
 */
Pixel toByte(int value) { return static_cast<Pixel>(std::clamp((value + kHalf) >> kBits, 0, 255)); }

}  // namespace

// The compilers use vector instructions for the loops. Keep them simple.

void toNv12(const Pixel* pixels, std::ptrdiff_t stride, Size size, ColorRule colors, const Nv12<std::uint8_t>& out) {
    const Factors f(colors);
    const int lumaStart = (f.black << kBits) + kHalf;
    for (int y = 0; y < size.height; ++y) {
        const Pixel* const row = pixels + y * stride;
        std::uint8_t* const to = out.luma + y * out.stride;
        for (int x = 0; x < size.width; ++x) {
            const int value = part(row[x], 16) * f.lumaRed + part(row[x], 8) * f.lumaGreen + part(row[x], 0) * f.lumaBlue;
            to[x] = static_cast<std::uint8_t>((value + lumaStart) >> kBits);
        }
    }
    // The color values are the mean of 4 pixels, thus there are 2 more fraction bits.
    constexpr int kSumBits = kBits + 2;
    constexpr int kGray = (128 << kSumBits) + (1 << (kSumBits - 1));
    for (int y = 0; y < size.height; y += 2) {
        const Pixel* const row = pixels + y * stride;
        const Pixel* const next = row + stride;
        std::uint8_t* const to = out.chroma + y / 2 * out.chromaStride;
        for (int x = 0; x < size.width / 2; ++x) {
            const Pixel a = row[2 * x], b = row[2 * x + 1], c = next[2 * x], d = next[2 * x + 1];
            const int red = part(a, 16) + part(b, 16) + part(c, 16) + part(d, 16);
            const int green = part(a, 8) + part(b, 8) + part(c, 8) + part(d, 8);
            const int blue = part(a, 0) + part(b, 0) + part(c, 0) + part(d, 0);
            const int u = (red * f.uRed + green * f.uGreen + blue * f.uBlue + kGray) >> kSumBits;
            const int v = (red * f.vRed + green * f.vGreen + blue * f.vBlue + kGray) >> kSumBits;
            to[2 * x] = static_cast<std::uint8_t>(std::min(u, 255));
            to[2 * x + 1] = static_cast<std::uint8_t>(std::min(v, 255));
        }
    }
}

void fromNv12(const Nv12<const std::uint8_t>& in, ColorRule colors, Pixel* pixels, std::ptrdiff_t stride, Size size) {
    const Factors f(colors);
    for (int y = 0; y < size.height; ++y) {
        const std::uint8_t* const luma = in.luma + y * in.stride;
        const std::uint8_t* const chroma = in.chroma + y / 2 * in.chromaStride;
        Pixel* const to = pixels + y * stride;
        for (int x = 0; x < size.width; ++x) {
            const int light = (luma[x] - f.black) * f.light;
            const int u = chroma[x / 2 * 2] - 128;
            const int v = chroma[x / 2 * 2 + 1] - 128;
            to[x] = toByte(light + v * f.redFromV) << 16 |
                    toByte(light + u * f.greenFromU + v * f.greenFromV) << 8 | toByte(light + u * f.blueFromU);
        }
    }
}

}  // namespace solidvnc::video
