// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>

#include "dynamic_channels.h"
#include "solidvnc/base/geometry.h"

namespace solidvnc::rdp {

/** Asks the server for a new size of the screen (MS-RDPEDISP). */
class DisplayChannel final : public DynamicChannel {
public:
    /**
     * Make the channel.
     * @param channels  The object that carries the messages.
     */
    explicit DisplayChannel(DynamicChannels& channels);

    /** Tell if the server can change the size now. Any thread can call this function. */
    bool ready() const noexcept { return ready_; }

    /**
     * Ask for a new size. Any thread can call this function. The server starts
     * the screen again if it accepts the size.
     * @param size  The size. The function changes it to the nearest one that is permitted.
     */
    void requestSize(Size size);

    void close() noexcept override { ready_ = false; }
    void useMessage(PduReader in) override;

private:
    std::atomic<bool> ready_{false};
};

}  // namespace solidvnc::rdp
