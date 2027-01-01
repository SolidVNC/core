// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/rfb/server_screen.h"

#include <algorithm>
#include <array>
#include <stdexcept>

#include "messages.h"
#include "video_finder.h"

namespace solidvnc::rfb {
namespace {

constexpr int kCell = 64;
constexpr Pixel kColors = 0x00FFFFFF;

/**
 * Complete and check a layout.
 * @param size      The size of the picture.
 * @param monitors  The screens.
 */
std::vector<Monitor> checkLayout(Size size, std::vector<Monitor> monitors) {
    if (size.width < 1 || size.height < 1 || size.width > ServerScreen::kMaxSide ||
        size.height > ServerScreen::kMaxSide) {
        throw std::invalid_argument("The size of the screen is not correct.");
    }
    if (monitors.empty()) monitors.push_back({0, {0, 0, size.width, size.height}, 0});
    if (monitors.size() > 255) throw std::invalid_argument("There are too many screens.");
    return monitors;
}

}  // namespace

ServerScreen::ServerScreen(Size size, std::string name, std::vector<Monitor> monitors, Clock clock)
    : monitors_(checkLayout(size, std::move(monitors))),
      name_(std::move(name)),
      video_(std::make_unique<VideoFinder>()),
      clock_(std::move(clock)) {
    picture_.resize(size);
    video_->resize(size);
}

ServerScreen::~ServerScreen() = default;

void ServerScreen::update(const Pixel* pixels, std::ptrdiff_t stride,
                          std::span<const Rect> damage) {
    std::vector<Rect> changed;
    for (const Rect& area : damage) {
        for (int y = area.y - area.y % kCell; y < area.y + area.height; y += kCell) {
            // A short lock for each row of cells lets the sessions continue.
            const std::scoped_lock lock(mutex_);
            const Size size = picture_.size();
            const Rect row = area.intersect({0, y, size.width, std::min(kCell, size.height - y)});
            if (row.empty()) continue;
            for (int x = row.x - row.x % kCell; x < row.x + row.width; x += kCell) {
                const Rect cell =
                    copyChanged(pixels, stride, row.intersect({x, y, kCell, kCell}));
                if (!cell.empty()) changed.push_back(cell);
            }
        }
    }
    if (changed.empty()) return;
    {
        const std::scoped_lock lock(mutex_);
        video_->add(changed, clock_(), [this](const Rect& area) { return isPhoto(area); });
    }
    notify(Change::Picture, changed);
}

void ServerScreen::update(const Framebuffer& picture, std::span<const Rect> damage) {
    if (picture.size() != layout().size) {
        throw std::invalid_argument("The picture does not have the size of the screen.");
    }
    update(picture.row(0), picture.size().width, damage);
}

Rect ServerScreen::copyChanged(const Pixel* pixels, std::ptrdiff_t stride, const Rect& area) {
    int first = area.height;
    int last = -1;
    Pixel columns[kCell] = {};  // The bits that changed in each column.
    for (int y = 0; y < area.height; ++y) {
        const Pixel* const from = pixels + (area.y + y) * stride + area.x;
        Pixel* const to = picture_.row(area.y + y) + area.x;
        Pixel different = 0;
        for (int x = 0; x < area.width; ++x) {
            const Pixel color = from[x] & kColors;
            const Pixel bits = color ^ to[x];
            columns[x] |= bits;
            different |= bits;
            to[x] = color;
        }
        if (different != 0) {
            first = std::min(first, y);
            last = y;
        }
    }
    if (last < 0) return {};
    int left = 0;
    int right = area.width;
    while (columns[left] == 0) ++left;
    while (columns[right - 1] == 0) --right;
    return {area.x + left, area.y + first, right - left, last - first + 1};
}

bool ServerScreen::isPhoto(const Rect& area) const {
    constexpr int kSide = 8;
    constexpr std::ptrdiff_t kManyColors = 24;
    std::array<Pixel, kSide * kSide> colors;
    for (int i = 0; i < kSide * kSide; ++i) {
        const int x = area.x + area.width * (i % kSide) / kSide;
        const int y = area.y + area.height * (i / kSide) / kSide;
        colors[static_cast<std::size_t>(i)] = picture_.row(y)[x];
    }
    std::ranges::sort(colors);
    return std::unique(colors.begin(), colors.end()) - colors.begin() >= kManyColors;
}

std::optional<Rect> ServerScreen::videoArea() const {
    const std::scoped_lock lock(mutex_);
    return video_->area(clock_());
}

void ServerScreen::resize(Size size, std::vector<Monitor> monitors) {
    monitors = checkLayout(size, std::move(monitors));
    {
        const std::scoped_lock lock(mutex_);
        picture_.resize(size);
        video_->resize(size);
        monitors_ = std::move(monitors);
    }
    notify(Change::Layout);
}

void ServerScreen::setCursor(CursorImage cursor) {
    const Size size = cursor.size;
    if (size.width < 0 || size.height < 0 || size.width > kMaxCursorSide ||
        size.height > kMaxCursorSide || cursor.pixels.size() != size.area()) {
        throw std::invalid_argument("The shape of the mouse pointer is not correct.");
    }
    {
        const std::scoped_lock lock(mutex_);
        cursor_ = std::make_shared<const CursorImage>(std::move(cursor));
    }
    notify(Change::Cursor);
}

void ServerScreen::setName(std::string name) {
    {
        const std::scoped_lock lock(mutex_);
        name_ = std::move(name);
    }
    notify(Change::Name);
}

ScreenLayout ServerScreen::layout() const {
    const std::scoped_lock lock(mutex_);
    return {picture_.size(), monitors_};
}

std::shared_ptr<const CursorImage> ServerScreen::cursor() const {
    const std::scoped_lock lock(mutex_);
    return cursor_;
}

std::string ServerScreen::name() const {
    const std::scoped_lock lock(mutex_);
    return name_;
}

void ServerScreen::copy(const Rect& area, std::span<Pixel> out) const {
    const std::scoped_lock lock(mutex_);
    const Size size = picture_.size();
    const Rect inside = area.intersect({0, 0, size.width, size.height});
    if (inside != area) std::fill(out.begin(), out.end(), Pixel{0});
    for (int y = inside.y; y < inside.y + inside.height && inside.width > 0; ++y) {
        const auto position = static_cast<std::ptrdiff_t>(y - area.y) * area.width;
        std::copy_n(picture_.row(y) + inside.x, inside.width,
                    out.begin() + position + inside.x - area.x);
    }
}

void ServerScreen::subscribe(Observer& observer) {
    const std::scoped_lock lock(observersMutex_);
    observers_.push_back(&observer);
}

void ServerScreen::unsubscribe(Observer& observer) {
    const std::scoped_lock lock(observersMutex_);
    std::erase(observers_, &observer);
}

void ServerScreen::notify(Change change, std::span<const Rect> damage) {
    const std::scoped_lock lock(observersMutex_);
    for (Observer* observer : observers_) observer->onScreenChanged(change, damage);
}

}  // namespace solidvnc::rfb
