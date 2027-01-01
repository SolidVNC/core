// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// docs/thinwire.md describes the format.
#include "thinwire.h"

#include "color_thinwire.h"
#include "palette_thinwire.h"

namespace solidvnc::ica {

Thinwire::Thinwire(InputStream& channel, ThinwireListener& listener)
    : reader_(channel),
      palette_(std::make_unique<PaletteThinwire>(reader_, listener)),
      color_(std::make_unique<ColorThinwire>(reader_, listener)),
      active_(palette_.get()) {}

void Thinwire::step() {
    const int number = reader_.u8();
    // The commands that start a screen also select the generation.
    if (number == kPaletteScreen) active_ = palette_.get();
    if (number == kColorScreen) active_ = color_.get();
    active_->run(number);
}

}  // namespace solidvnc::ica
