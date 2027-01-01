// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A test server. It shows a picture from a file to VNC clients. Refer to
// docs/testing.md.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <list>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>

#include "solidvnc/base/tcp_listener.h"
#include "solidvnc/rfb/server_session.h"

using namespace solidvnc;

namespace {

/** The values of the command line. */
struct Arguments {
    Endpoint address{"127.0.0.1", 5900};
    std::string picture;
    std::string certificate;
    int moves = 0;
    int frames = 0;
    rfb::ServerOptions options;
};

/** Tell the user how to use the program, then stop. */
[[noreturn]] void usage() {
    std::fputs(
        "usage: vncdemo [options] PICTURE.ppm\n"
        "  -a HOST   listen on this address (default 127.0.0.1)\n"
        "  -p PORT   listen on this port (default 5900)\n"
        "  -c FILE   write the certificate to this file\n"
        "  -b BITS   the smallest encryption key to accept (default 128, 0: no encryption)\n"
        "  -v        also accept the old VNC password method\n"
        "  -n        also accept clients without a password\n"
        "  -m COUNT  move a square this number of times, then restore the picture\n"
        "  -f COUNT  play this number of frames of a video, then restore the picture\n"
        "The sign-in uses the environment variables VNC_USER and VNC_PASSWORD.\n",
        stderr);
    std::exit(2);
}

/**
 * Read the command line.
 * @param count   The number of arguments.
 * @param values  The arguments.
 */
Arguments parse(int count, char** values) {
    Arguments arguments;
    for (int i = 1; i < count; ++i) {
        const std::string option = values[i];
        const auto value = [&]() -> std::string {
            if (++i == count) usage();
            return values[i];
        };
        if (option == "-a") arguments.address.host = value();
        else if (option == "-p") arguments.address.port = static_cast<std::uint16_t>(std::stoi(value()));
        else if (option == "-c") arguments.certificate = value();
        else if (option == "-b") arguments.options.minimumKeyBits = std::stoi(value());
        else if (option == "-v") arguments.options.acceptVncPassword = true;
        else if (option == "-n") arguments.options.acceptNoPassword = true;
        else if (option == "-m") arguments.moves = std::stoi(value());
        else if (option == "-f") arguments.frames = std::stoi(value());
        else if (option[0] == '-' || !arguments.picture.empty()) usage();
        else arguments.picture = option;
    }
    if (arguments.picture.empty()) usage();
    return arguments;
}

/**
 * Read a binary PPM picture.
 * @param path  The path of the file.
 */
Framebuffer readPicture(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    std::string magic;
    Size size;
    int max = 0;
    file >> magic >> size.width >> size.height >> max;
    file.get();
    if (!file || magic != "P6" || max != 255 || size.width < 1 || size.height < 1) {
        throw std::runtime_error("Cannot read the picture " + path + ".");
    }
    Framebuffer picture;
    picture.resize(size);
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x) {
            unsigned char rgb[3];
            file.read(reinterpret_cast<char*>(rgb), 3);
            picture.row(y)[x] = Pixel{rgb[0]} << 16 | Pixel{rgb[1]} << 8 | rgb[2];
        }
    }
    if (!file) throw std::runtime_error("The picture " + path + " is not complete.");
    return picture;
}

/** Writes the size of each video that the server encodes. */
class VideoLog final : public video::VideoCodec {
public:
    /**
     * Make the log.
     * @param codec  The functions of the system.
     */
    explicit VideoLog(const video::VideoCodec& codec) : codec_(codec) {}

    std::unique_ptr<video::VideoEncoder> makeEncoder(const video::VideoFormat& format) const override {
        auto encoder = codec_.makeEncoder(format);
        std::printf("video: %dx%d%s\n", format.size.width, format.size.height, encoder ? "" : " failed");
        std::fflush(stdout);
        return encoder;
    }
    std::unique_ptr<video::VideoDecoder> makeDecoder(Size size) const override { return codec_.makeDecoder(size); }
    bool canDecode() const override { return codec_.canDecode(); }

private:
    const video::VideoCodec& codec_;
};

/** One client. It writes its events to the standard output. */
class Client final : public rfb::ServerListener {
public:
    /**
     * Start a session in a new thread.
     * @param stream       The connection.
     * @param screen       The picture.
     * @param credentials  The certificate.
     * @param options      The settings.
     */
    Client(std::unique_ptr<TcpStream> stream, rfb::ServerScreen& screen,
           const tls::Credentials& credentials, const rfb::ServerOptions& options)
        : screen_(screen), name_(stream->remote().host),
          session_(std::move(stream), screen, credentials, *this, options), thread_([this] {
              const SessionResult result = session_.run();
              print("end: " + result.message);
          }) {}
    ~Client() override {
        session_.stop();
        thread_.join();
    }

    /** Tell if the session ended. */
    bool ended() const { return session_.state() == SessionState::Ended; }

    rfb::Decision onSignIn(const rfb::SignInAttempt& attempt) override {
        print("security: " + attempt.security().name);
        if (attempt.method() == rfb::SignInMethod::NoPassword) return rfb::Decision::accept();
        const char* user = std::getenv("VNC_USER");
        const char* password = std::getenv("VNC_PASSWORD");
        const bool sameUser = attempt.method() != rfb::SignInMethod::UserName ||
                              (user != nullptr && attempt.userName() == user);
        return sameUser && password != nullptr && attempt.matches(password)
                   ? rfb::Decision::accept()
                   : rfb::Decision::refuse("The user name or the password is not correct.");
    }
    void onConnected(bool) override { print("connected"); }
    void onKey(std::uint32_t keysym, bool down) override {
        print("key: " + std::to_string(keysym) + (down ? " down" : " up"));
    }
    void onPointer(Point position, std::uint8_t buttons) override {
        print("pointer: " + std::to_string(position.x) + "," + std::to_string(position.y) +
              " buttons " + std::to_string(buttons));
    }
    void onClipboard(const std::string& text) override { print("clipboard: " + text); }
    bool onResizeRequest(const rfb::ScreenLayout& layout) override {
        print("size: " + std::to_string(layout.size.width) + "x" +
              std::to_string(layout.size.height));
        screen_.resize(layout.size, layout.monitors);
        return true;
    }

private:
    /**
     * Write one line.
     * @param text  The text.
     */
    void print(const std::string& text) const {
        std::printf("%s %s\n", name_.c_str(), text.c_str());
        std::fflush(stdout);
    }

    rfb::ServerScreen& screen_;
    std::string name_;
    rfb::ServerSession session_;
    std::thread thread_;
};

/**
 * Move a square over the picture, and then restore the picture.
 * @param screen   The screen.
 * @param picture  The picture.
 * @param count    The number of moves.
 */
void moveSquare(rfb::ServerScreen& screen, const Framebuffer& picture, int count) {
    const Size size = picture.size();
    const Rect all[] = {{0, 0, size.width, size.height}};
    for (int i = 0; i < count; ++i) {
        Framebuffer frame = picture;
        frame.fill(Rect{i * 7 % size.width, i * 3 % size.height, 40, 40}.intersect(all[0]),
                   0x2040C0);
        screen.update(frame, all);
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    screen.update(picture, all);
}

/**
 * Play a video in the center of the picture, and then restore the picture.
 * @param screen   The screen.
 * @param picture  The picture. The video shows its center, which moves.
 * @param count    The number of frames.
 */
void playVideo(rfb::ServerScreen& screen, const Framebuffer& picture, int count) {
    const Size size = picture.size();
    const Rect window{size.width / 4, size.height / 4, size.width / 2, size.height / 2};
    Framebuffer frame = picture;
    for (int i = 0; i < count; ++i) {
        for (int y = window.y; y < window.y + window.height; ++y) {
            std::copy_n(picture.row(y) + i * 2 % window.width, window.width, frame.row(y) + window.x);
        }
        screen.update(frame, std::span(&window, 1));
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }
    screen.update(picture, std::span(&window, 1));
}

}  // namespace

/**
 * Start the program. It operates until the user stops it.
 * @param count   The number of arguments.
 * @param values  The arguments.
 */
int main(int count, char** values) {
    try {
        Arguments arguments = parse(count, values);
        const Framebuffer picture = readPicture(arguments.picture);
        const tls::Credentials credentials = tls::Credentials::generate("localhost");
        if (!arguments.certificate.empty()) {
            std::ofstream(arguments.certificate) << credentials.certificatePem();
        }
        rfb::ServerScreen screen(picture.size(), "vncdemo");
        screen.setCursor({{8, 8}, {0, 0}, std::vector<Pixel>(64, 0xFFFFFFFF)});
        const Rect all[] = {{0, 0, picture.size().width, picture.size().height}};
        screen.update(picture, all);
        TcpListener listener(arguments.address);
        std::printf("port: %d\ncatchphrase: %s\n", listener.port(),
                    credentials.identity().catchphrase.c_str());
        std::fflush(stdout);

        std::optional<VideoLog> videoLog;
        const video::VideoCodec* codec = arguments.frames > 0 ? video::systemCodec() : nullptr;
        if (codec != nullptr) arguments.options.video = &videoLog.emplace(*codec);
        std::list<Client> clients;
        while (std::unique_ptr<TcpStream> stream = listener.accept()) {
            clients.remove_if([](const Client& client) { return client.ended(); });
            clients.emplace_back(std::move(stream), screen, credentials, arguments.options);
            if (screen.layout().size == picture.size()) {
                moveSquare(screen, picture, arguments.moves);
                playVideo(screen, picture, arguments.frames);
            }
        }
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "error: %s\n", error.what());
        return 1;
    }
}
