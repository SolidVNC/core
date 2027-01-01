// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "display_channel.h"

#include "../screen_limits.h"

namespace solidvnc::rdp {
namespace {

constexpr std::uint32_t kLayout = 2;
constexpr std::uint32_t kFunctions = 5;

}  // namespace

DisplayChannel::DisplayChannel(DynamicChannels& channels)
    : DynamicChannel(channels, "Microsoft::Windows::RDS::DisplayControl") {}

void DisplayChannel::useMessage(PduReader in) {
    if (in.u32() == kFunctions) ready_ = true;
}

void DisplayChannel::requestSize(Size size) {
    constexpr std::uint32_t kHeaderSize = 8;
    constexpr std::uint32_t kScreenSize = 40;
    constexpr std::uint32_t kPrimary = 1;
    constexpr std::uint32_t kNormalScale = 100;  ///< In percent.
    if (!ready_) return;
    const Size used = permittedDesktop(size);
    PduWriter out;
    out.le32(kLayout).le32(kHeaderSize + 8 + kScreenSize);
    out.le32(kScreenSize).le32(1);  // One screen.
    out.le32(kPrimary).le32(0).le32(0);
    out.le32(static_cast<std::uint32_t>(used.width)).le32(static_cast<std::uint32_t>(used.height));
    // We do not tell the size in millimeters, and the screen is not turned.
    out.le32(0).le32(0).le32(0).le32(kNormalScale).le32(kNormalScale);
    send(out.data());
}

}  // namespace solidvnc::rdp
