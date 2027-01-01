// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "video_finder.h"

#include <utility>

namespace solidvnc::rfb {
namespace {

using namespace std::chrono_literals;

constexpr int kCell = DamageMap::kCell;
constexpr auto kLongestPause = 250ms;  ///< A longer time without a change ends a group of changes.
constexpr auto kShortestRun = 500ms;   ///< A cell moves after this time.
constexpr auto kSelectTime = 100ms;    ///< The time between two selections.
constexpr auto kEnd = 300ms;           ///< The video ends after this time without a change.
constexpr auto kLargerTime = 1100ms;   ///< A video becomes larger only after this time.
constexpr auto kSmallerTime = 2000ms;  ///< A video becomes smaller only after this time.
constexpr Size kSmallest{160, 120};

/**
 * Tell if a rectangle contains a different one.
 * @param outer  The large rectangle.
 * @param inner  The small rectangle.
 */
bool contains(const Rect& outer, const Rect& inner) { return outer.intersect(inner) == inner; }

/**
 * Get the number of pixels.
 * @param area  The rectangle.
 */
std::uint64_t pixels(const Rect& area) { return Size{area.width, area.height}.area(); }

}  // namespace

void VideoFinder::resize(Size size) {
    size_ = size;
    columns_ = (size.width + kCell - 1) / kCell;
    const int rows = (size.height + kCell - 1) / kCell;
    cells_.assign(static_cast<std::size_t>(columns_) * static_cast<std::size_t>(rows), Cell{});
    area_.reset();
}

void VideoFinder::add(std::span<const Rect> changes, Clock::time_point now, const PhotoTest& isPhoto) {
    for (const Rect& change : changes) {
        Cell& cell = cells_[static_cast<std::size_t>(change.y / kCell * columns_ + change.x / kCell)];
        if (cell.bounds.empty() || now - cell.last > kLongestPause) cell = {now, now, now, {}, {}, false};
        cell.last = now;
        if (now - cell.since >= kShortestRun) {
            cell.oldBounds = cell.bounds;
            cell.bounds = {};
            cell.since = now;
        }
        cell.bounds = join(cell.bounds, change);
        if (area_ && !area_->intersect(change).empty()) changed_ = now;
    }
    if (now - selected_ >= kSelectTime) select(now, isPhoto);
}

std::optional<Rect> VideoFinder::area(Clock::time_point now) const {
    return area_ && now - changed_ <= kEnd ? area_ : std::nullopt;
}

bool VideoFinder::moves(const Cell& cell, Clock::time_point now) {
    return !cell.bounds.empty() && now - cell.last <= kLongestPause && cell.last - cell.first >= kShortestRun;
}

VideoFinder::Group VideoFinder::largestGroup(Clock::time_point now, const PhotoTest& isPhoto) {
    Group largest;
    for (Cell& cell : cells_) cell.visited = false;
    for (std::size_t start = 0; start < cells_.size(); ++start) {
        Group group;
        const auto visit = [&](std::size_t index) {
            Cell& cell = cells_[index];
            if (cell.visited || !moves(cell, now)) return;
            cell.visited = true;
            stack_.push_back(index);
        };
        visit(start);
        while (!stack_.empty()) {
            const std::size_t index = stack_.back();
            stack_.pop_back();
            const Cell& cell = cells_[index];
            const Rect bounds = join(cell.oldBounds, cell.bounds);
            group.bounds = join(group.bounds, bounds);
            ++group.cells;
            if (isPhoto(bounds)) ++group.photos;
            const auto columns = static_cast<std::size_t>(columns_);
            const std::size_t column = index % columns;
            if (column > 0) visit(index - 1);
            if (column + 1 < columns) visit(index + 1);
            if (index >= columns) visit(index - columns);
            if (index + columns < cells_.size()) visit(index + columns);
        }
        if (group.cells > largest.cells) largest = group;
    }
    return largest;
}

Rect VideoFinder::align(const Rect& bounds) const {
    // The encoders need even numbers.
    const int left = bounds.x & ~1;
    const int top = bounds.y & ~1;
    const int right = std::min((bounds.x + bounds.width + 1) & ~1, size_.width & ~1);
    const int bottom = std::min((bounds.y + bounds.height + 1) & ~1, size_.height & ~1);
    return {left, top, right - left, bottom - top};
}

void VideoFinder::select(Clock::time_point now, const PhotoTest& isPhoto) {
    selected_ = now;
    if (!area(now)) area_.reset();
    const Group group = largestGroup(now, isPhoto);
    Rect found = align(group.bounds);
    if (area_) {
        if (group.cells == 0) return;
        if (!contains(*area_, found)) {
            // One change beside the video, for example of text, stays in the bounds of its cell for a second.
            if (!larger_) larger_ = now;
            if (now - *larger_ < kLargerTime) return;
        } else {
            larger_.reset();
            // A new area starts a new video, thus it must be much better than the old one.
            used_ = join(used_, found);
            if (now - usedSince_ < kSmallerTime) return;
            found = std::exchange(used_, Rect{});
            usedSince_ = now;
            if (pixels(found) * 10 >= pixels(*area_) * 9) return;
        }
    }
    const std::uint64_t cellsInArea = pixels(found) / (kCell * kCell);
    const bool video = found.width >= kSmallest.width && found.height >= kSmallest.height &&
                       group.photos * 3 >= group.cells &&
                       static_cast<std::uint64_t>(group.cells) * 2 >= cellsInArea;
    if (!video) return area_.reset();
    area_ = found;
    larger_.reset();
    changed_ = usedSince_ = now;
    used_ = {};
}

}  // namespace solidvnc::rfb
