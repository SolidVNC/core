// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "thinwire_screen.h"

#include "solidvnc/base/error.h"

namespace solidvnc::test {

void ThinwireScreen::onScreen(Size size) {
    if (size.area() > 100000) throw LimitError("The screen is too large for a test.");
    picture_.resize(size);
}

void ThinwireScreen::play(const ica::Bytes& data) {
    data_ = data;
    position_ = 0;
    while (position_ < data_.size()) {
        decoder_.step();
        decoder_.render(picture_);
    }
}

std::size_t ThinwireScreen::readSome(std::span<std::uint8_t> out) {
    if (position_ == data_.size()) return 0;
    out[0] = data_[position_++];
    return 1;
}

}  // namespace solidvnc::test
