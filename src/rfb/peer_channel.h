// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "file_table.h"
#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/feature.h"
#include "solidvnc/base/peer_listener.h"
#include "solidvnc/base/printing.h"
#include "solidvnc/base/wake.h"
#include "sound_messages.h"

namespace solidvnc::rfb {

/** The features that use the channel. */
inline constexpr Feature kPeerFeatures =
    Feature::Chat | Feature::FilesToServer | Feature::FilesToClient | Feature::Sound |
    Feature::Printing | Feature::Recording;

/**
 * One side of the channel between two SolidVNC computers. The two sides use
 * the same class. docs/peer-channel.md has the format of the messages.
 *
 * The object does not send. It keeps the messages, and the session gets them
 * with take(). start(), read() and close() are only for the thread of the
 * session, which then looks for messages. All threads can use the other
 * functions, which call the function of the session that sends.
 */
class PeerChannel final : private FileOutput {
public:
    /**
     * Make a side of the channel. It is closed until start() or read().
     * @param side       This side.
     * @param permitted  The features that this side permits.
     * @param listener   Receives the events. It must exist longer than the channel.
     * @param send       Sends the messages that wait, or starts a thread that does.
     * @param bitRate    The bits for the sound in each second, or 0 for no compression.
     */
    PeerChannel(PeerSide side, Feature permitted, PeerListener& listener,
                std::function<void()> send, int bitRate = kDefaultSoundBitRate)
        : side_(side), listener_(listener), send_(std::move(send)), files_(side, *this, listener),
          permitted_(permitted & kPeerFeatures), sound_(bitRate) {}

    /** Tell the other side which features this side permits. Later calls do nothing. */
    void start();

    /**
     * Change the features that this side permits.
     * @param permitted  The features.
     */
    void permit(Feature permitted);

    /** Get the features that the two sides permit now. */
    Feature features() const noexcept override { return inUse_; }

    /** Get the file transfers. */
    PeerFiles& files() noexcept { return files_; }

    /** Stop all functions at the end of the session. */
    void close();

    /**
     * Send a chat message.
     * @param text    The UTF-8 text.
     * @param sender  The name of the person who wrote it, or an empty text.
     * @return False if the text is empty or too long, or if chat is not in use.
     */
    bool sendChat(std::string_view text, std::string_view sender);

    /**
     * Tell the other side about a recording.
     * @param on  True if this side records.
     */
    RecordingNotice announceRecording(bool on);

    /**
     * Set the printer of the client. The server gets it while printing is in use.
     * @param printer  The printer.
     */
    void setPrinter(Printer printer);

    /**
     * Tell the client the network cards that can start the server.
     * @param cards  The cards, or an empty list if the server cannot wake. Only the first kMaxNetworkCards are used.
     */
    void setNetworkCards(std::vector<NetworkCard> cards);

    /**
     * Send sound from the server to the client.
     * @param format   The format.
     * @param samples  The samples.
     * @return False if the sound is not correct or not in use.
     */
    bool sendSound(const SoundFormat& format, std::span<const std::int16_t> samples);

    /**
     * Read one message and use it.
     * @param reader  The data after the type of the VNC message.
     */
    void read(ByteReader& reader);

    /** Tell if there is a message to send. */
    bool hasOutput() const;

    /**
     * Get the next message to send. The parts of files come last.
     * @param out  The destination.
     * @return False if there is no message.
     */
    bool take(ByteWriter& out);

    /**
     * Get the next message that is not a part of a file.
     * @param out  The destination.
     * @return False if there is no message.
     */
    bool takeMessage(ByteWriter& out);

private:
    /** The parts of the channel. */
    enum class Part : std::uint8_t { Control = 0, Chat = 1, Files = 2, Sound = 3, Print = 4 };

    /** A part of a file that waits. */
    struct FilePart {
        FileId id;
        ByteWriter message;
    };

    bool canPrint(PrintFormat format) const override;
    void sendFileMessage(const ByteWriter& message) override;
    void sendFilePart(FileId id, const ByteWriter& message) override;
    void removeFileParts(FileId id) override;
    void sendNow() override { send_(); }

    /**
     * Make a message of the channel.
     * @param part  The part of the channel.
     * @param data  The data.
     */
    static ByteWriter makeMessage(Part part, const ByteWriter& data);

    /**
     * Add a message to the list. The caller has the lock.
     * @param part  The part of the channel.
     * @param data  The data.
     */
    void put(Part part, const ByteWriter& data);

    /**
     * Find the features that the two sides permit. The caller has the lock.
     * @return True if they changed.
     */
    bool updateFeatures();

    /** Add the Features message to the list. The caller has the lock. */
    void putFeatures();

    /** Add the Recording message to the list. The caller has the lock. */
    void putRecording();

    /** Add the Printer message to the list. The caller has the lock. */
    void putPrinter();

    /** Add the Network cards message to the list. The caller has the lock. */
    void putNetworkCards();

    /**
     * Use a Network cards message.
     * @param data  The data after the type.
     */
    void readNetworkCards(std::span<const std::uint8_t> data);

    /**
     * Use a Features message.
     * @param data  The data after the type.
     */
    void readFeatures(std::span<const std::uint8_t> data);

    /**
     * Use a Recording message.
     * @param data  The data after the type.
     */
    void readRecording(std::span<const std::uint8_t> data);

    /**
     * Use a Printer message.
     * @param data  The data after the type.
     */
    void readPrinter(std::span<const std::uint8_t> data);

    /**
     * Use a chat message.
     * @param data  The data after the type.
     */
    void readChat(std::span<const std::uint8_t> data);

    const PeerSide side_;
    PeerListener& listener_;
    const std::function<void()> send_;
    FileTable files_;  ///< It has its own lock. Do not call it with the lock of this object.
    std::atomic<Feature> inUse_{Feature::None};
    mutable std::mutex mutex_;  ///< Protects the values below.
    Feature permitted_;
    Feature other_ = Feature::None;  ///< The features that the other side permits.
    bool started_ = false;    ///< The other side has the channel.
    bool recording_ = false;  ///< This side records.
    Printer printer_;         ///< The printer of the client, on the two sides.
    std::optional<std::vector<NetworkCard>> cards_;  ///< The network cards of the server, or nothing before they are known.
    std::deque<ByteWriter> output_;
    SoundSender sound_;
    std::deque<FilePart> parts_;
    SoundReader soundReader_;      ///< For the thread of the session only.
    bool otherRecording_ = false;  ///< For the thread of the session only.
};

}  // namespace solidvnc::rfb
