// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A test client. It connects to a VNC server, waits until the picture is
// stable, then writes the picture to a file. Refer to docs/testing.md.
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>

#include "solidvnc/base/recording.h"
#include "solidvnc/base/tcp_stream.h"
#include "solidvnc/rfb/client_session.h"
#include "solidvnc/rfb/encodings.h"

using namespace solidvnc;

namespace {

/** The values of the command line. */
struct Arguments {
    std::string address;
    std::string picture;
    std::string recording;
    std::string type;
    std::string clipboard;
    Size size;
    std::optional<Point> pointer;
    int quietMilliseconds = 1000;
    int maxSeconds = 30;
    rfb::ClientOptions options;
};

/** Tell the user how to use the program, then stop. */
[[noreturn]] void usage() {
    std::fputs(
        "usage: vncprobe [options] HOST[:DISPLAY]\n"
        "  -o FILE   write the last picture as a PPM file\n"
        "  -r FILE   write a recording of the session\n"
        "  -e NAME   use only this encoding (raw, copyrect, rre, hextile, zlib, tight,\n"
        "            trle, zrle). Repeat the option for more encodings.\n"
        "  -k TEXT   type this ASCII text\n"
        "  -c TEXT   send this clipboard text\n"
        "  -s WxH    ask for this desktop size\n"
        "  -m X,Y    move the mouse pointer to this position\n"
        "  -q MS     stop after this time without a change (default 1000)\n"
        "  -t SEC    the maximum time (default 30)\n"
        "  -b BITS   the smallest encryption key to accept (default 0: no encryption)\n"
        "The sign-in uses the environment variables VNC_USER and VNC_PASSWORD.\n"
        "The program accepts all certificates. Use it for tests only.\n",
        stderr);
    std::exit(2);
}

/**
 * Get the number of an encoding.
 * @param name  The name.
 */
std::int32_t encodingNumber(const std::string& name) {
    namespace enc = rfb::encoding;
    static const std::map<std::string, std::int32_t> numbers{
        {"raw", enc::kRaw},   {"copyrect", enc::kCopyRect}, {"rre", enc::kRre},
        {"hextile", enc::kHextile}, {"zlib", enc::kZlib},   {"tight", enc::kTight},
        {"trle", enc::kTrle}, {"zrle", enc::kZrle}};
    const auto found = numbers.find(name);
    if (found == numbers.end()) usage();
    return found->second;
}

/**
 * Read the command line.
 * @param count   The number of arguments.
 * @param values  The arguments.
 */
Arguments readArguments(int count, char** values) {
    Arguments result;
    for (int i = 1; i < count; ++i) {
        const std::string option = values[i];
        if (option.size() != 2 || option[0] != '-') {
            if (!result.address.empty()) usage();
            result.address = option;
            continue;
        }
        if (++i == count) usage();
        const std::string value = values[i];
        switch (option[1]) {
            case 'o': result.picture = value; break;
            case 'r': result.recording = value; break;
            case 'e': result.options.encodings.push_back(encodingNumber(value)); break;
            case 'b': result.options.minimumKeyBits = std::atoi(value.c_str()); break;
            case 'k': result.type = value; break;
            case 'c': result.clipboard = value; break;
            case 'q': result.quietMilliseconds = std::atoi(value.c_str()); break;
            case 't': result.maxSeconds = std::atoi(value.c_str()); break;
            case 's':
                if (std::sscanf(value.c_str(), "%dx%d", &result.size.width,
                                &result.size.height) != 2) {
                    usage();
                }
                break;
            case 'm': {
                Point position;
                if (std::sscanf(value.c_str(), "%d,%d", &position.x, &position.y) != 2) usage();
                result.pointer = position;
                break;
            }
            default: usage();
        }
    }
    if (result.address.empty()) usage();
    return result;
}

/** Prints the events, and keeps the last picture. */
class Probe final : public SessionListener {
public:
    bool onSecurity(const SecurityInfo& info) override {
        std::printf("security: %s\n", info.name.c_str());
        return true;
    }

    bool onIdentity(const ServerIdentity& identity) override {
        std::printf("certificate: %s\nfingerprint: %s\ncatchphrase: %s\n",
                    identity.subject.c_str(), identity.fingerprint.c_str(),
                    identity.catchphrase.c_str());
        return true;
    }

    std::optional<Credentials> onCredentials(const CredentialRequest&) override {
        const char* user = std::getenv("VNC_USER");
        const char* password = std::getenv("VNC_PASSWORD");
        if (password == nullptr) return std::nullopt;
        return Credentials{user != nullptr ? user : "", password};
    }

    void onNameChanged(const std::string& name) override {
        std::printf("name: %s\n", name.c_str());
    }

    void onLayoutChanged(Size size, const std::vector<Monitor>& monitors) override {
        std::printf("size: %dx%d, %zu screens\n", size.width, size.height, monitors.size());
    }

    void onClipboard(const std::string& text) override {
        std::printf("clipboard: %s\n", text.c_str());
    }

    void onUpdate(const Framebuffer& picture, const std::vector<Rect>&) override {
        const std::scoped_lock lock(mutex_);
        picture_ = picture;
        ++updates_;
        changed_.notify_all();
    }

    void onStateChanged(SessionState state) override {
        if (state != SessionState::Ended) return;
        const std::scoped_lock lock(mutex_);
        ended_ = true;
        changed_.notify_all();
    }

    /**
     * Wait until there is a picture and the updates stop.
     * @param quiet  The time without an update.
     * @param limit  The maximum time.
     */
    void waitQuiet(std::chrono::milliseconds quiet, std::chrono::seconds limit) {
        const auto end = std::chrono::steady_clock::now() + limit;
        std::unique_lock lock(mutex_);
        changed_.wait_until(lock, end, [&] { return updates_ > 0 || ended_; });
        while (!ended_ && std::chrono::steady_clock::now() < end) {
            const int before = updates_;
            if (!changed_.wait_for(lock, quiet, [&] { return updates_ != before || ended_; })) {
                break;
            }
        }
    }

    /** Get the number of updates. Use it after the end of the session. */
    int updates() const { return updates_; }

    /** Get the last picture. Use it after the end of the session. */
    const Framebuffer& picture() const { return picture_; }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    Framebuffer picture_;
    int updates_ = 0;
    bool ended_ = false;
};

/**
 * Write a picture as a binary PPM file.
 * @param picture  The picture.
 * @param path     The file.
 */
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

/**
 * Operate the program.
 * @param arguments  The values of the command line.
 * @return The exit code.
 */
int probe(Arguments arguments) {
    std::ofstream recording;
    std::unique_ptr<Stream> stream = TcpStream::connect(parseEndpoint(arguments.address));
    if (!arguments.recording.empty()) {
        recording.open(arguments.recording, std::ios::binary);
        stream = std::make_unique<RecordingStream>(std::move(stream), recording);
    }
    std::printf("encodings:%s", arguments.options.encodings.empty() ? " default" : "");
    for (const std::int32_t number : arguments.options.encodings) std::printf(" %ld", static_cast<long>(number));
    std::printf("\n");
    Probe events;
    rfb::ClientSession session(std::move(stream), events, std::move(arguments.options));
    SessionResult result;
    std::thread thread([&] { result = session.run(); });

    const std::chrono::milliseconds quiet(arguments.quietMilliseconds);
    const std::chrono::seconds limit(arguments.maxSeconds);
    events.waitQuiet(quiet, limit);
    if (arguments.pointer) session.sendPointer(*arguments.pointer, 0);
    if (arguments.size.width > 0) session.requestDesktopSize(arguments.size);
    if (!arguments.clipboard.empty()) session.sendClipboard(arguments.clipboard);
    for (const char c : arguments.type) {
        const std::uint32_t key = c == '\n' ? 0xFF0D : static_cast<std::uint8_t>(c);
        session.sendKey(key, true);
        session.sendKey(key, false);
    }
    events.waitQuiet(quiet, limit);
    session.stop();
    thread.join();

    std::printf("updates: %d\n", events.updates());
    if (result.reason != EndReason::Stopped) {
        std::fprintf(stderr, "vncprobe: %s\n", result.message.c_str());
        return 1;
    }
    if (events.updates() == 0) {
        std::fputs("vncprobe: The server sent no picture.\n", stderr);
        return 1;
    }
    if (!arguments.picture.empty()) writePicture(events.picture(), arguments.picture);
    return 0;
}

}  // namespace

/**
 * Start the program.
 * @param count   The number of arguments.
 * @param values  The arguments.
 */
int main(int count, char** values) {
    try {
        return probe(readArguments(count, values));
    } catch (const std::exception& error) {
        std::fprintf(stderr, "vncprobe: %s\n", error.what());
        return 1;
    }
}
