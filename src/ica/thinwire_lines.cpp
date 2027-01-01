// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The commands that draw lines and curves. docs/thinwire.md describes them.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <span>

#include "solidvnc/base/error.h"
#include "thinwire.h"

namespace solidvnc::ica {
namespace {

/** Points have 16 steps in each pixel. */
constexpr int kPixel = 16;

/** The flags of a drawing command. */
enum PathFlag : int {
    kClipMask = 0x03,
    kClipRectangle = 0x01,
    kClipRuns = 0x02,  ///< The server sends the visible parts of each line.
    kStyleShift = 2,
    kGapFirst = 0x20,
    kSamePen = 0x40,
};

/** The flags of a figure. */
enum FigureFlag : int {
    kLastFigure = 0x01,
    kFromLast = 0x02,   ///< The figure starts at the end of the last one.
    kCurve = 0x04,
    kClose = 0x08,      ///< Draw a line to the start point.
    kStarts = 0x10,    ///< The start point is where kClose goes to.
    kShapeMask = 0xE0,
    kHorizontal = 0x20,
    kVertical = 0x40,
    kOneLine = 0x60,
    kEllipse = 0x80,
    kEnd = 0xE0,
};

/**
 * Divide, and round to the lower number.
 * @param value    The value.
 * @param divisor  The divisor. It must be larger than 0.
 */
constexpr std::int64_t floorDivide(std::int64_t value, std::int64_t divisor) {
    const std::int64_t result = value / divisor;
    return value % divisor < 0 ? result - 1 : result;
}

/**
 * Divide, and round to the higher number.
 * @param value    The value.
 * @param divisor  The divisor. It must be larger than 0.
 */
constexpr std::int64_t ceilDivide(std::int64_t value, std::int64_t divisor) {
    return -floorDivide(-value, divisor);
}

/** The dashes of a line. They continue around the corners. */
class DashPattern {
public:
    /** Draw a line without gaps. */
    DashPattern() = default;

    /**
     * Make a pattern.
     * @param runs      The lengths of the dashes and the gaps, in pixels.
     * @param gapFirst  True if the first length is a gap.
     */
    DashPattern(std::vector<int> runs, bool gapFirst) : runs_(std::move(runs)) {
        if (std::all_of(runs_.begin(), runs_.end(), [](int run) { return run == 0; })) {
            runs_.clear();
            return;
        }
        // The pattern can repeat only after a dash and a gap.
        if (runs_.size() % 2 != 0) runs_.insert(runs_.end(), runs_.begin(), runs_.end());
        if (gapFirst) runs_.insert(runs_.begin(), 0);
        if (gapFirst) runs_.push_back(0);
        restart(0);
    }

    /** Tell if the line has no gaps. */
    bool solid() const { return runs_.empty(); }

    /**
     * Go to a position of the pattern.
     * @param position  The number of pixels from the start.
     */
    void restart(int position) {
        if (solid()) return;
        index_ = 0;
        left_ = runs_.front();
        skipEmpty();
        while (position-- > 0) next();
    }

    /**
     * Go to the next pixel.
     * @return True if the current pixel is a part of a dash.
     */
    bool next() {
        if (solid()) return true;
        const bool dash = index_ % 2 == 0;
        --left_;
        skipEmpty();
        return dash;
    }

private:
    /** Go to the next run that has pixels. */
    void skipEmpty() {
        while (left_ == 0) {
            index_ = (index_ + 1) % runs_.size();
            left_ = runs_[index_];
        }
    }

    std::vector<int> runs_;  ///< The even ones are dashes.
    std::size_t index_ = 0;
    int left_ = 0;
};

/** A part of a line that is visible, as the numbers of its first and last pixel. */
struct Run {
    int first = 0;
    int last = 0;
};

/** Draws lines and curves with a width of one pixel. */
class LineCommands final : public CommandGroup {
public:
    bool run(int number, Workspace& work) override {
        constexpr int kPath = 0x80;
        constexpr int kSimpleLine = 0x81;
        if (number != kPath && number != kSimpleLine) return false;
        const bool simple = number == kSimpleLine;
        const int flags = simple ? int{kSamePen} : work.reader.u8();
        readPen(work, flags);
        while (!readFigure(work, flags, simple)) {
        }
        return true;
    }

private:
    /**
     * Read the color, the style and the clip area.
     * @param work   The shared data.
     * @param flags  The flags of the command.
     */
    void readPen(Workspace& work, int flags) {
        enum { kSolid = 0, kAlternate = 1, kMask = 6, kLengths = 7 };
        WireReader& reader = work.reader;
        if (!(flags & kSamePen)) {
            int mix = reader.u8();
            color_ = static_cast<std::uint8_t>(work.deep() ? reader.u8() : mix >> 4);
            // The operation of Windows for the pen and the screen, from 1 to 16.
            mix = ((mix & 0xF) + 15) % 16;
            op_ = RasterOp(static_cast<std::uint8_t>((mix >> 2) * 0x50 | (mix & 3) * 0x05));
        }
        const int style = flags >> kStyleShift & 7;
        constexpr int kMasks[] = {0, 0, 0xCC, 0xAA, 0xE4, 0xEA};
        const int mask = style == kMask ? reader.u8() : style < kMask ? kMasks[style] : 0;
        int position = 0;
        if (style != kSolid && (flags & kClipMask) != kClipRuns) position = reader.u8();
        const bool gapFirst = (flags & kGapFirst) != 0;
        if (style == kAlternate) {
            dashes_ = DashPattern({1, 1}, false);
        } else if (style == kLengths) {
            std::vector<int> runs(reader.u8());
            for (int& run : runs) run = reader.u16() * kDashUnit;
            dashes_ = DashPattern(std::move(runs), gapFirst);
        } else if (style != kSolid) {
            dashes_ = DashPattern(maskRuns(mask), gapFirst);
        } else {
            dashes_ = {};
        }
        dashes_.restart(position);
        clip_ = {0, 0, work.canvas.size().width, work.canvas.size().height};
        if ((flags & kClipMask) == kClipRectangle) clip_ = readClipRectangle(reader);
    }

    /**
     * Get the lengths of the dashes from a mask.
     * @param mask  Eight bits for the dashes and the gaps.
     */
    static std::vector<int> maskRuns(int mask) {
        std::vector<int> runs{kDashUnit};
        for (int bit = 1; bit < 8; ++bit) {
            if ((mask >> bit & 1) == (mask >> (bit - 1) & 1)) {
                runs.back() += kDashUnit;
            } else {
                runs.push_back(kDashUnit);
            }
        }
        return runs;
    }

    /**
     * Read a clip rectangle.
     * @param reader  The source.
     */
    static Rect readClipRectangle(WireReader& reader) {
        constexpr int kBytes[] = {1, 1, 2, 3, 1, 2, 2, 2};
        constexpr int kWidthBits[] = {3, 5, 11, 11, 4, 10, 6, 8};
        const std::uint32_t position = reader.u24();
        const auto type = position & 7;
        const std::uint32_t size = reader.number(kBytes[type]);
        const int bits = kWidthBits[type];
        return {static_cast<int>(position >> 3 & 0x7FF), static_cast<int>(position >> 14 & 0x3FF),
                static_cast<int>(size & ((1U << bits) - 1)) + 1,
                static_cast<int>(size >> bits & 0x3FF) + 1};
    }

    /** A point, and the flag for the last point of a figure. */
    struct PathPoint {
        Point point;
        bool last = false;
    };

    /**
     * Keep the 16 bits of a coordinate that the format has.
     * @param value  The coordinate.
     */
    static int coordinate(std::uint32_t value) { return static_cast<std::int16_t>(value); }

    /**
     * Read a point.
     * @param reader  The source.
     */
    static PathPoint readPoint(WireReader& reader) {
        std::uint32_t value = reader.u24();
        PathPoint result;
        result.last = (value & 4) != 0;
        switch (value & 3) {
            case 0:  // Steps, without a sign.
                value |= std::uint32_t{reader.u8()} << 24;
                result.point = {static_cast<int>(value >> 3 & 0x7FFF),
                                static_cast<int>(value >> 18)};
                break;
            case 1: {  // All of the bits. Two of the bytes have no function.
                const std::uint32_t y = reader.u32() >> 16;
                result.point = {coordinate(value >> 8), coordinate(y)};
                break;
            }
            case 2:
                result.point = pixelPoint(value);
                break;
            default:  // Pixels with a sign.
                value |= std::uint32_t{reader.u8()} << 24;
                result.point = {
                    coordinate(static_cast<std::uint32_t>(signedBits(value, 3, 15) * kPixel)),
                    coordinate(static_cast<std::uint32_t>(signedBits(value, 18, 14) * kPixel))};
                break;
        }
        return result;
    }

    /**
     * Get a point from the format that has pixels without a sign.
     * @param value  The data.
     */
    static Point pixelPoint(std::uint32_t value) {
        return {static_cast<int>(value >> 3 & 0x7FF) * kPixel,
                static_cast<int>(value >> 14 & 0x3FF) * kPixel};
    }

    /**
     * Read a figure and draw it.
     * @param work    The shared data.
     * @param flags   The flags of the command.
     * @param simple  True for the short format, which has only one line.
     * @return True if it was the last figure.
     */
    bool readFigure(Workspace& work, int flags, bool simple) {
        WireReader& reader = work.reader;
        if (simple) {
            Point start;
            const Point end = readSimpleLine(reader, start);
            drawLine(work, start, end, {});
            last_ = end;
            return true;
        }
        const int figure = reader.u8();
        const int shape = figure & kShapeMask;
        if (shape == kEnd) return true;
        const bool hasRuns = (flags & kClipMask) == kClipRuns;
        if (!dashes_.solid() && hasRuns) dashes_.restart(reader.u8());

        const Point start = figure & kFromLast ? last_ : readPoint(reader).point;
        std::vector<Point> points{start};
        if (shape == kHorizontal) {
            points.push_back({coordinate(reader.u16()), start.y});
        } else if (shape == kVertical) {
            points.push_back({start.x, coordinate(reader.u16())});
        } else {
            constexpr std::size_t kMaxPoints = 1 << 16;
            bool more = true;
            while (more) {
                const PathPoint next = readPoint(reader);
                points.push_back(next.point);
                more = !next.last && shape != kOneLine && !hasRuns;
                if (points.size() > kMaxPoints) {
                    throw LimitError("The server sent a line with too many points.");
                }
            }
        }
        std::vector<Run> runs;
        if (hasRuns) runs = readRuns(reader);
        last_ = points.back();
        if (figure & kStarts) figureStart_ = start;
        if (shape == kEllipse) points = ellipseCurves(points);
        if (figure & kCurve) points = flatten(points);
        for (std::size_t i = 1; i < points.size(); ++i) {
            drawLine(work, points[i - 1], points[i], runs);
        }
        if (figure & kClose && last_ != figureStart_) drawLine(work, last_, figureStart_, {});
        return (figure & kLastFigure) != 0;
    }

    /**
     * Read a line in the short format.
     * @param reader  The source.
     * @param start   Receives the start point.
     * @return The end point.
     */
    Point readSimpleLine(WireReader& reader, Point& start) const {
        enum { kToRight = 1, kDown = 2 };
        std::uint32_t value = reader.u16();
        const int shape = static_cast<int>(value >> 1 & 3);
        if (value & 1) {
            start = last_;
        } else {
            start = pixelPoint(value | std::uint32_t{reader.u8()} << 16);
            value = reader.u16();
        }
        const int distance = coordinate((value >> 3) * kPixel);
        if (shape == kToRight) return {distance, start.y};
        if (shape == kDown) return {start.x, distance};
        return pixelPoint(value | std::uint32_t{reader.u8()} << 16);
    }

    /**
     * Read the visible parts of a line.
     * @param reader  The source.
     */
    static std::vector<Run> readRuns(WireReader& reader) {
        constexpr std::size_t kMaxRuns = 1 << 16;
        std::vector<Run> runs;
        std::uint32_t value = 0;
        do {
            value = reader.u32();
            runs.push_back({static_cast<int>(value >> 1 & 0x7FFF), static_cast<int>(value >> 17)});
            if (runs.size() > kMaxRuns) {
                throw LimitError("The server sent a line with too many parts.");
            }
        } while (!(value & 1));
        return runs;
    }

    /**
     * Make the four curves of an ellipse.
     * @param input  Two opposite corners and a control point. The control
     *               point gives the distance of the curve from the corners.
     */
    static std::vector<Point> ellipseCurves(const std::vector<Point>& input) {
        if (input.size() != 3) throw ProtocolError("The server sent an incorrect ellipse.");
        const Point a = input[0];
        const Point b = input[1];
        const Point control = input[2];
        const int dx = b.x - control.x;
        const int dy = a.y - control.y;
        const Point middle{(a.x + b.x) / 2, (a.y + b.y) / 2};
        return {{b.x, middle.y}, {b.x, control.y},  {control.x, a.y}, {middle.x, a.y},
                {a.x + dx, a.y}, {a.x, a.y - dy},   {a.x, middle.y},  {a.x, b.y + dy},
                {a.x + dx, b.y}, {middle.x, b.y},   {b.x - dx, b.y},  {b.x, b.y + dy},
                {b.x, middle.y}};
    }

    /**
     * Change curves to short lines.
     * @param points  The start point, and then three points for each curve.
     */
    static std::vector<Point> flatten(const std::vector<Point>& points) {
        constexpr int kMaxLines = 64;
        std::vector<Point> result{points.front()};
        for (std::size_t i = 3; i < points.size(); i += 3) {
            const Point* p = &points[i - 3];
            int length = 0;
            for (int k = 0; k < 3; ++k) {
                length += std::abs(p[k + 1].x - p[k].x) + std::abs(p[k + 1].y - p[k].y);
            }
            const int lines = std::min(length / (4 * kPixel) + 2, kMaxLines);
            for (int step = 1; step <= lines; ++step) {
                const double t = static_cast<double>(step) / lines;
                const double u = 1 - t;
                const double weights[] = {u * u * u, 3 * u * u * t, 3 * u * t * t, t * t * t};
                double x = 0;
                double y = 0;
                for (int k = 0; k < 4; ++k) {
                    x += weights[k] * p[k].x;
                    y += weights[k] * p[k].y;
                }
                result.push_back({static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y))});
            }
        }
        return result;
    }

    /**
     * Draw a line. The pixel at its end is not a part of it.
     * @param work   The shared data.
     * @param start  The start point.
     * @param end    The end point.
     * @param runs   The visible parts. If there are none, the full line is visible.
     */
    void drawLine(Workspace& work, Point start, Point end, std::span<const Run> runs) {
        // "Major" is the axis with one pixel for each step.
        const bool steep = std::abs(end.y - start.y) > std::abs(end.x - start.x);
        const int major0 = steep ? start.y : start.x;
        const int major1 = steep ? end.y : end.x;
        const int minor0 = steep ? start.x : start.y;
        const int minor1 = steep ? end.x : end.y;
        if (major0 == major1) return;
        const int direction = major1 > major0 ? 1 : -1;
        const int length = std::abs(major1 - major0);
        const auto pixelOf = [&](int value) {
            return static_cast<int>(direction > 0 ? ceilDivide(value, kPixel)
                                                  : floorDivide(value, kPixel));
        };
        const int first = pixelOf(major0);
        const int count = (pixelOf(major1) - first) * direction;
        const std::int64_t slope = std::int64_t{minor1 - minor0} * direction;
        const auto minorOf = [&](int major) {
            // Round to the nearest pixel. Use the lower one if the distances are the same.
            const std::int64_t value =
                std::int64_t{minor0} * length + slope * (std::int64_t{major} * kPixel - major0);
            return static_cast<int>(
                ceilDivide(2 * value - std::int64_t{kPixel} * length, std::int64_t{2} * kPixel * length));
        };
        const auto pointOf = [&](int major, int minor) {
            return steep ? Point{minor, major} : Point{major, minor};
        };
        if (count <= 0) return;

        if (minor0 == minor1 && dashes_.solid() && runs.empty()) {
            // Most of the lines of a window are horizontal or vertical.
            const int low = direction > 0 ? first : first - count + 1;
            const Point corner = pointOf(low, minorOf(low));
            const Brush brush = Brush::solid(color_);
            const Rect line{corner.x, corner.y, steep ? 1 : count, steep ? count : 1};
            work.canvas.draw(line.intersect(clip_), op_, &brush);
            return;
        }
        for (int i = 0; i < count; ++i) {
            const int major = first + i * direction;
            const bool dash = dashes_.next();
            while (!runs.empty() && runs.size() > 1 && i > runs.front().last) runs = runs.subspan(1);
            if (!runs.empty() && (i < runs.front().first || i > runs.front().last)) continue;
            const Point point = pointOf(major, minorOf(major));
            if (!dash || Rect{point.x, point.y, 1, 1}.intersect(clip_).empty()) continue;
            work.canvas.plot(point, op_, color_);
        }
        const Point a = pointOf(first, minorOf(first));
        const int end1 = first + (count - 1) * direction;
        const Point b = pointOf(end1, minorOf(end1));
        const Rect all{std::min(a.x, b.x), std::min(a.y, b.y), std::abs(a.x - b.x) + 1,
                       std::abs(a.y - b.y) + 1};
        work.canvas.damage(all.intersect(clip_));
    }

    static constexpr int kDashUnit = 3;  ///< The number of pixels for each unit of a dash.

    std::uint8_t color_ = 0;
    RasterOp op_ = kCopyPattern;
    DashPattern dashes_;
    Rect clip_;
    Point last_;         ///< The end of the last figure.
    Point figureStart_;  ///< The start of the figure, for the line that closes it.
};

}  // namespace

std::unique_ptr<CommandGroup> makeLineCommands() { return std::make_unique<LineCommands>(); }

}  // namespace solidvnc::ica
