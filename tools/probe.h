// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The parts that the test clients for the protocols share.
#pragma once

#include <chrono>
#include <condition_variable>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "solidvnc/base/session.h"

namespace solidvnc {

/** The options that all of the test clients have. */
struct ProbeOptions {
    std::string address;    ///< The server.
    std::string picture;    ///< The file for the last picture.
    std::string type;       ///< Text for the keyboard.
    std::string clipboard;  ///< Text for the clipboard.
    std::string sound;      ///< The file for the sound samples.
    Size size;              ///< A new size for the remote screen.
    std::optional<Point> pointer;  ///< A position for the mouse pointer.
    bool click = false;            ///< Click the left mouse button at the position.
    int minimumKeyBits = 0;
    int quietMilliseconds = 1000;
    int maxSeconds = 30;
};

/** The help text for the options of ProbeOptions. */
extern const char kProbeHelp[];

/**
 * Read one option.
 * @param options  The destination.
 * @param letter   The letter of the option.
 * @param value    Its value.
 * @return False if the option or its value is not correct.
 */
bool readOption(ProbeOptions& options, char letter, const std::string& value);

/**
 * Read the command line.
 * @param count     The number of arguments.
 * @param values    The arguments.
 * @param options   The destination.
 * @param readOther Reads an option that is only for one protocol. It gets the
 *                  letter and the value, and returns false for an incorrect option.
 * @return False if the command line is not correct.
 */
template <class ReadOther>
bool readArguments(int count, char** values, ProbeOptions& options, ReadOther readOther) {
    for (int i = 1; i < count; ++i) {
        const std::string option = values[i];
        if (option.size() != 2 || option[0] != '-') {
            if (!options.address.empty()) return false;
            options.address = option;
        } else if (++i == count || !(readOption(options, option[1], values[i]) ||
                                     readOther(option[1], std::string(values[i])))) {
            return false;
        }
    }
    return !options.address.empty();
}

/**
 * Write a picture as a binary PPM file.
 * @param picture  The picture.
 * @param path     The file.
 */
void writePicture(const Framebuffer& picture, const std::string& path);

/** Prints the events, and keeps the last picture. */
class Probe final : public SessionListener {
public:
    bool onSecurity(const SecurityInfo& info) override;
    bool onIdentity(const ServerIdentity& identity) override;
    std::optional<Credentials> onCredentials(const CredentialRequest& request) override;
    void onNameChanged(const std::string& name) override;
    void onLayoutChanged(Size size, const std::vector<Monitor>& monitors) override;
    void onClipboard(const std::string& text) override;
    void onUpdate(const Framebuffer& picture, const std::vector<Rect>& damage) override;
    void onStateChanged(SessionState state) override;
    void onSound(const SoundFormat& format, std::span<const std::int16_t> samples) override;

    /**
     * Write the sound samples to a file, without a header.
     * @param path  The file.
     */
    void writeSound(const std::string& path) { sound_.open(path, std::ios::binary); }

    /**
     * Set the credentials for a sign-in when the environment has none.
     * @param credentials  The credentials.
     */
    void useCredentials(Credentials credentials) { credentials_ = std::move(credentials); }

    /**
     * Wait until there is a picture and the updates stop.
     * @param quiet  The time without an update.
     * @param limit  The maximum time.
     */
    void waitQuiet(std::chrono::milliseconds quiet, std::chrono::seconds limit);

    /** Get the number of updates. Use it after the end of the session. */
    int updates() const { return updates_; }

    /** Get the last picture. Use it after the end of the session. */
    const Framebuffer& picture() const { return picture_; }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    Framebuffer picture_;
    std::optional<Credentials> credentials_;  ///< For a sign-in without the environment variables.
    std::ofstream sound_;  ///< The file for the sound, if it is open.
    SoundFormat soundFormat_{0, 0};  ///< The format before.
    int updates_ = 0;
    bool ended_ = false;
};

/**
 * Operate a session: wait for the picture, send the data of the options, wait
 * again, and write the picture.
 * @param program  The name of the program, for messages.
 * @param session  The session. It did not start.
 * @param events   The listener of the session.
 * @param options  The options.
 * @return The exit code.
 */
int operate(const char* program, Session& session, Probe& events, const ProbeOptions& options);

}  // namespace solidvnc
