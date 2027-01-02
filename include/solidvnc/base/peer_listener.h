// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "solidvnc/base/peer_files.h"
#include "solidvnc/base/printing.h"
#include "solidvnc/base/sound.h"
#include "solidvnc/base/wake.h"

namespace solidvnc {

/**
 * Receives the events of the functions between two SolidVNC computers. The
 * listeners of the client and of the server have this class as a base.
 */
class PeerListener {
public:
    virtual ~PeerListener() = default;

    /**
     * The other computer started, permitted or stopped one of the functions.
     * Call features() of the session to get the functions that are in use now.
     */
    virtual void onFeaturesChanged() {}

    /**
     * A chat message came from the other computer.
     * @param text    The UTF-8 text. It can have more than one line.
     * @param sender  The UTF-8 name of the person who wrote it. It is empty if
     *                this is the person of the connection. Only a server can
     *                give a name, for the messages of its other clients.
     */
    virtual void onChat(const std::string& text, const std::string& sender) {
        static_cast<void>(text);
        static_cast<void>(sender);
    }

    /**
     * The remote computer plays sound. Only a client gets this event, and an
     * RDP session also has it. Put the samples in a buffer and return immediately,
     * because the picture waits. The format can change at each call.
     * @param format   The format.
     * @param samples  The samples. They are not valid after the call.
     */
    virtual void onSound(const SoundFormat& format, std::span<const std::int16_t> samples) {
        static_cast<void>(format);
        static_cast<void>(samples);
    }

    /**
     * The other computer started or ended a recording of this session. Show it
     * to the user for all of the time.
     * @param on  True if it records now.
     */
    virtual void onRecordingChanged(bool on) { static_cast<void>(on); }

    /**
     * The client has a different printer now. Only a server gets this event.
     * @param printer  The printer. Its name is empty if there is none.
     */
    virtual void onPrinterChanged(const Printer& printer) { static_cast<void>(printer); }

    /**
     * The server told its network cards. Only a client gets this event. Keep
     * the cards with the address of the computer, to start it with
     * wakeComputer() when it sleeps.
     * @param cards  The cards. The list is empty if the computer cannot wake.
     */
    virtual void onNetworkCards(const std::vector<NetworkCard>& cards) { static_cast<void>(cards); }

    // The events of the file transfers. Do not wait for the disk or for a person
    // in these functions, because the picture waits. An event can also come
    // immediately after a different thread stopped the transfer.

    /**
     * The other side offers a file. Call accept() or stop() now or later.
     * @param id    The transfer.
     * @param info  The properties. The name is safe. FileInfo::print tells if
     *              this is a print job.
     */
    virtual void onFileOffered(FileId id, const FileInfo& info) {
        static_cast<void>(id);
        static_cast<void>(info);
    }

    /**
     * The other side wants a file that this side offered.
     * @param id        The transfer.
     * @param position  The first byte to send.
     */
    virtual void onFileAccepted(FileId id, std::uint64_t position) {
        static_cast<void>(id);
        static_cast<void>(position);
    }

    /**
     * A part of a file came. Put it in a list for the thread that writes the file.
     * @param id    The transfer.
     * @param data  The next bytes. They are not valid after the call.
     */
    virtual void onFileData(FileId id, std::span<const std::uint8_t> data) {
        static_cast<void>(id);
        static_cast<void>(data);
    }

    /**
     * The other side has more of a file on its disk. There is room for more data.
     * @param id        The transfer.
     * @param position  The position in the file after the data on the disk.
     */
    virtual void onFileConfirmed(FileId id, std::uint64_t position) {
        static_cast<void>(id);
        static_cast<void>(position);
    }

    /**
     * All of the data of a file came. Call saved() when the file is on the disk.
     * @param id  The transfer.
     */
    virtual void onFileEnded(FileId id) { static_cast<void>(id); }

    /**
     * The other side has the complete file. This is the end of the transfer.
     * @param id  The transfer.
     */
    virtual void onFileSaved(FileId id) { static_cast<void>(id); }

    /**
     * The other side stopped a transfer, or does not permit files now.
     * @param id      The transfer.
     * @param reason  The cause.
     */
    virtual void onFileStopped(FileId id, FileStop reason) {
        static_cast<void>(id);
        static_cast<void>(reason);
    }
};

}  // namespace solidvnc
