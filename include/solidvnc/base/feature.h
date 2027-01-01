// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstddef>
#include <cstdint>

namespace solidvnc {

/** The optional functions of a session. Join the values with the | operator. */
enum class Feature : std::uint32_t {
    None = 0,
    Clipboard = 1U << 0,      ///< The session can send and receive text.
    DesktopResize = 1U << 1,  ///< The client can change the size of the remote screen.

    // The functions between two SolidVNC computers.
    Chat = 1U << 2,           ///< The two sides can send chat messages.
    FilesToServer = 1U << 3,  ///< The client can offer files to the server.
    FilesToClient = 1U << 4,  ///< The server can offer files to the client.
    Sound = 1U << 5,          ///< The client gets the sound of the server.
    Printing = 1U << 6,       ///< The server can send print jobs to the client.
    Recording = 1U << 7,      ///< The client can record the session.
};

/** The result of a function that tells the other people about a recording. */
enum class RecordingNotice {
    Told,          ///< The session sends the message now, or sent it before.
    NotPermitted,  ///< The server does not permit the client to record. Do not record.
    CannotTell,    ///< The other side is not SolidVNC, or there is no encryption. Ask the
                   ///< user to tell the other people, or do not record.
};

/** The longest chat message, in bytes of UTF-8 text. */
inline constexpr std::size_t kMaxChat = 16 * 1024;

/**
 * Join two feature sets.
 * @param a  The first set.
 * @param b  The second set.
 */
constexpr Feature operator|(Feature a, Feature b) {
    return static_cast<Feature>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

/**
 * Get the features that are in two sets.
 * @param a  The first set.
 * @param b  The second set.
 */
constexpr Feature operator&(Feature a, Feature b) {
    return static_cast<Feature>(static_cast<std::uint32_t>(a) & static_cast<std::uint32_t>(b));
}

/**
 * Tell if a set contains a feature.
 * @param set      The set.
 * @param feature  The feature.
 */
constexpr bool has(Feature set, Feature feature) { return (set & feature) != Feature::None; }

}  // namespace solidvnc
