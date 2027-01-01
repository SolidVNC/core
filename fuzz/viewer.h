// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "solidvnc/base/recording.h"
#include "solidvnc/base/session.h"

namespace solidvnc {

/** Reads all of the values that a viewer uses. */
class Viewer final : public SessionListener {
public:
    bool onIdentity(const ServerIdentity&) override { return true; }

    std::optional<Credentials> onCredentials(const CredentialRequest&) override {
        return Credentials{"user", "password"};
    }

    void onUpdate(const Framebuffer& picture, const std::vector<Rect>& damage) override {
        for (const Rect& area : damage) {
            // A viewer copies these pixels, thus the area must be correct.
            if (!area.fitsIn(picture.size()) || area.empty()) __builtin_trap();
            sum = sum + picture.row(area.y + area.height - 1)[area.x + area.width - 1];
        }
    }

    volatile Pixel sum = 0;
};

/**
 * Operate a client session with the data of a server.
 * @param data     The data.
 * @param size     The number of bytes.
 * @param options  The settings of the session.
 */
template <class Session, class Options>
void fuzzClient(const std::uint8_t* data, std::size_t size, Options options) {
    Viewer viewer;
    Session session(std::make_unique<ReplayStream>(std::vector<std::uint8_t>(data, data + size)),
                    viewer, std::move(options));
    // Only an error in the client gives this result.
    if (session.run().reason == EndReason::InternalError) __builtin_trap();
}

}  // namespace solidvnc
