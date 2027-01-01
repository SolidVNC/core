// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "probe.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <thread>

#include "solidvnc/base/unicode.h"

namespace solidvnc {
namespace {

/**
 * Get the X11 key symbols of a UTF-8 text.
 * @param text  The text.
 */
std::vector<std::uint32_t> keysOf(const std::string& text) {
    std::vector<std::uint32_t> keys;
    for (const wchar_t c : utf8ToWide(text)) {
        const auto value = static_cast<std::uint32_t>(c);
        keys.push_back(c == L'\n' ? 0xFF0D : c == L'\t' ? 0xFF09 : value < 0x100 ? value : 0x01000000 + value);
    }
    return keys;
}

}  // namespace

void writePicture(const Framebuffer& picture, const std::string& path) {
    std::ofstream file(path, std::ios::binary);
    const Size size = picture.size();
    file << "P6\n" << size.width << ' ' << size.height << "\n255\n";
    const Pixel* end = picture.row(size.height);
    for (const Pixel* p = picture.row(0); p != end; ++p) {
        const char bytes[] = {static_cast<char>(*p >> 16), static_cast<char>(*p >> 8),
                              static_cast<char>(*p)};
        file.write(bytes, sizeof bytes);
    }
    if (!file) throw std::runtime_error("Cannot write the picture.");
}

const char kProbeHelp[] =
    "  -o FILE   write the last picture as a PPM file\n"
    "  -k TEXT   type this text\n"
    "  -c TEXT   send this clipboard text\n"
    "  -a FILE   play the sound: write its samples to this file\n"
    "  -s WxH    ask for this desktop size\n"
    "  -m X,Y    move the mouse pointer to this position\n"
    "  -l X,Y    click the left mouse button at this position\n"
    "  -q MS     stop after this time without a change (default 1000)\n"
    "  -t SEC    the maximum time (default 30)\n"
    "  -b BITS   the smallest encryption key to accept\n"
    "The sign-in uses the environment variables PROBE_USER and PROBE_PASSWORD.\n"
    "The program accepts all certificates. Use it for tests only.\n";

bool readOption(ProbeOptions& options, char letter, const std::string& value) {
    switch (letter) {
        case 'o': options.picture = value; return true;
        case 'k': options.type = value; return true;
        case 'a': options.sound = value; return true;
        case 'c': options.clipboard = value; return true;
        case 'q': options.quietMilliseconds = std::atoi(value.c_str()); return true;
        case 't': options.maxSeconds = std::atoi(value.c_str()); return true;
        case 'b': options.minimumKeyBits = std::atoi(value.c_str()); return true;
        case 's':
            return std::sscanf(value.c_str(), "%dx%d", &options.size.width,
                               &options.size.height) == 2;
        case 'm':
        case 'l':
            options.click = letter == 'l';
            options.pointer.emplace();
            return std::sscanf(value.c_str(), "%d,%d", &options.pointer->x,
                               &options.pointer->y) == 2;
        default: return false;
    }
}

bool Probe::onSecurity(const SecurityInfo& info) {
    std::printf("security: %s\n", info.name.c_str());
    return true;
}

bool Probe::onIdentity(const ServerIdentity& identity) {
    std::printf("certificate: %s\nfingerprint: %s\ncatchphrase: %s\n", identity.subject.c_str(),
                identity.fingerprint.c_str(), identity.catchphrase.c_str());
    return true;
}

std::optional<Credentials> Probe::onCredentials(const CredentialRequest& request) {
    std::printf("sign-in: %s\n", request.needsUserName ? "user name and password" : "password");
    const char* user = std::getenv("PROBE_USER");
    const char* password = std::getenv("PROBE_PASSWORD");
    if (password == nullptr) return credentials_;
    return Credentials{user != nullptr ? user : "", password};
}

void Probe::onNameChanged(const std::string& name) { std::printf("name: %s\n", name.c_str()); }

void Probe::onLayoutChanged(Size size, const std::vector<Monitor>& monitors) {
    std::printf("size: %dx%d, %zu screens\n", size.width, size.height, monitors.size());
}

void Probe::onClipboard(const std::string& text) { std::printf("clipboard: %s\n", text.c_str()); }

void Probe::onSound(const SoundFormat& format, std::span<const std::int16_t> samples) {
    if (format != soundFormat_) {
        std::printf("sound: %d Hz, %d channels\n", format.rate, format.channels);
        soundFormat_ = format;
    }
    sound_.write(reinterpret_cast<const char*>(samples.data()),
                 static_cast<std::streamsize>(samples.size_bytes()));
}

void Probe::onUpdate(const Framebuffer& picture, const std::vector<Rect>&) {
    const std::scoped_lock lock(mutex_);
    picture_ = picture;
    ++updates_;
    changed_.notify_all();
}

void Probe::onStateChanged(SessionState state) {
    if (state != SessionState::Ended) return;
    const std::scoped_lock lock(mutex_);
    ended_ = true;
    changed_.notify_all();
}

void Probe::waitQuiet(std::chrono::milliseconds quiet, std::chrono::seconds limit) {
    const auto end = std::chrono::steady_clock::now() + limit;
    std::unique_lock lock(mutex_);
    changed_.wait_until(lock, end, [&] { return updates_ > 0 || ended_; });
    while (!ended_ && std::chrono::steady_clock::now() < end) {
        const int before = updates_;
        if (!changed_.wait_for(lock, quiet, [&] { return updates_ != before || ended_; })) break;
    }
}

int operate(const char* program, Session& session, Probe& events, const ProbeOptions& options) {
    if (!options.sound.empty()) events.writeSound(options.sound);
    SessionResult result;
    std::thread thread([&] { result = session.run(); });

    const std::chrono::milliseconds quiet(options.quietMilliseconds);
    const std::chrono::seconds limit(options.maxSeconds);
    events.waitQuiet(quiet, limit);
    if (options.pointer) {
        session.sendPointer(*options.pointer, 0);
        if (options.click) {
            session.sendPointer(*options.pointer, kLeftButton);
            session.sendPointer(*options.pointer, 0);
            // The keys must not arrive before the server activates the window.
            events.waitQuiet(quiet, limit);
        }
    }
    if (options.size.width > 0) session.requestDesktopSize(options.size);
    if (!options.clipboard.empty()) session.sendClipboard(options.clipboard);
    for (const std::uint32_t key : keysOf(options.type)) {
        session.sendKey(key, true);
        session.sendKey(key, false);
    }
    events.waitQuiet(quiet, limit);
    session.stop();
    thread.join();

    std::printf("updates: %d\n", events.updates());
    if (result.reason != EndReason::Stopped) {
        std::fprintf(stderr, "%s: %s\n", program, result.message.c_str());
        return 1;
    }
    if (events.updates() == 0) {
        std::fprintf(stderr, "%s: The server sent no picture.\n", program);
        return 1;
    }
    if (!options.picture.empty()) writePicture(events.picture(), options.picture);
    return 0;
}

}  // namespace solidvnc
