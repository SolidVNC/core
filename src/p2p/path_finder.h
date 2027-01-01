// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <deque>
#include <functional>
#include <list>
#include <memory>
#include <optional>

#include "offer.h"
#include "stun.h"

namespace solidvnc::p2p {

/** A packet for the network. */
struct Datagram {
    Address to;  ///< Its address family selects the socket.
    Bytes data;
};

/** A relay server with its numeric address. */
struct RelayServer {
    Address address;
    std::string user;
    std::string password;
};

/** The settings of a PathFinder. */
struct PathSettings {
    std::vector<Address> local;      ///< The addresses of this computer, with the ports of its sockets.
    std::vector<Address> stun;       ///< The servers that tell the public address.
    std::vector<RelayServer> relays;
    bool relayOnly = false;          ///< Do not tell the other computer the addresses of this one.
};

/** Sends requests again until an answer comes. */
class RequestQueue {
public:
    /** Gets the answer, or null if there was none. */
    using Done = std::function<void(const StunMessage*, Time)>;

    /**
     * Add a request. It starts at the next call of next().
     * @param id        The number of the request.
     * @param datagram  The packet.
     * @param tries     The number of times to send it.
     * @param done      Gets the answer.
     */
    void add(const TransactionId& id, Datagram datagram, int tries, Done done);

    /**
     * Use an answer.
     * @param answer  The message.
     * @param now     The time.
     * @return False if there is no such request.
     */
    bool answer(const StunMessage& answer, Time now);

    /**
     * Send a request again immediately.
     * @param id  The number of the request.
     */
    void hurry(const TransactionId& id);

    /**
     * Get the packets to send, and end the requests without an answer.
     * @param out  Receives the packets.
     * @param now  The time.
     */
    void next(std::deque<Datagram>& out, Time now);

    /** Get the time for the next call of next(). */
    Time nextTime() const;

private:
    struct Item {
        TransactionId id;
        Datagram datagram;
        int tries;
        Duration wait;
        Time time;
        Done done;
    };

    std::list<Item> items_;
};

/** An address on a relay server (TURN, RFC 8656). */
class Relay {
public:
    /**
     * Ask for an address.
     * @param server    The server.
     * @param requests  Sends the requests. It must exist longer than the object.
     */
    Relay(RelayServer server, RequestQueue& requests);

    const Address& server() const noexcept { return server_.address; }

    /** Tell if the server gave its answer, or did not answer. */
    bool ready() const noexcept { return ready_; }

    /** Get the address on the server. It is empty until the server gives it, and after a failure. */
    const std::optional<Address>& address() const noexcept { return address_; }

    /** Get the public address of this computer that the server sees. */
    const std::optional<Address>& mapped() const noexcept { return mapped_; }

    /** Get the reason of a failure. */
    const std::string& error() const noexcept { return error_; }

    /**
     * Permit a computer to use the address.
     * @param peer  The address of the computer.
     */
    void permit(const Address& peer);

    /**
     * Make the packet for the server that sends data to a different computer.
     * @param peer  The address of the computer. permit() must come before.
     * @param data  The data.
     */
    Datagram wrap(const Address& peer, ByteView data) const;

    /**
     * Get the data in a packet of the server.
     * @param packet  The packet.
     * @param peer    Receives the address of the other computer.
     * @return The data, or nothing if the packet is for the relay itself.
     */
    std::optional<Bytes> unwrap(ByteView packet, Address& peer) const;

    /**
     * Renew the address and the permissions when it is time.
     * @param now  The time.
     */
    void renew(Time now);

    /** Get the time for the next call of renew(). */
    Time nextTime() const noexcept { return renewTime_; }

    /** Tell the server that the address is not necessary any more. */
    Datagram close() const;

private:
    /**
     * Send a request with the password.
     * @param method  The method.
     * @param fill    Adds the attributes.
     * @param done    Gets a correct answer, or an answer with an error, or null.
     * @param again   True if the server already refused the number in the request one time.
     */
    void request(StunMethod method, std::function<void(StunMessage&)> fill, RequestQueue::Done done, bool again = false);

    /** Ask for the address. */
    void allocate();

    /**
     * Permit a computer, or renew its permission.
     * @param channel  The position in channels_.
     */
    void bind(std::size_t channel);

    RelayServer server_;
    RequestQueue& requests_;
    std::string realm_, nonce_;
    Bytes key_;  ///< Empty until the server tells its realm.
    bool ready_ = false;
    std::optional<Address> address_, mapped_;
    std::string error_;
    std::vector<Address> channels_;  ///< The other computers. Their numbers start at kFirstChannel.
    Time renewTime_ = Time::max();
};

/**
 * Finds the best path to a different computer (a small form of ICE, RFC 8445).
 *
 * The class has no thread, no socket and no clock. Thus a test can use it in a
 * simulated network.
 *
 * The client tries all combinations of addresses. It uses the first path that
 * operates, and goes to a better one when it finds it. The server always uses
 * the path that the client selected.
 */
class PathFinder {
public:
    /**
     * Start to ask the servers.
     * @param settings  The settings.
     * @param now       The time.
     */
    PathFinder(PathSettings settings, Time now);

    /** Tell if the offer has all addresses, or if the servers need too much time. */
    bool gathered(Time now) const;

    /** Get the offer for the other computer. Call this function after gathered(). */
    const Offer& offer();

    /** Get the reasons why a server did not help, for a person. */
    std::string problems() const;

    /**
     * Start to look for a path.
     * @param other    The offer of the other computer.
     * @param selects  True for the client, which selects the path.
     * @param now      The time.
     */
    void start(Offer other, bool selects, Time now);

    /**
     * Use a packet from the network.
     * @param from    The sender.
     * @param packet  The packet.
     * @param now     The time.
     * @return The data of the other computer in the packet, or nothing.
     */
    std::optional<Bytes> receive(const Address& from, ByteView packet, Time now);

    /**
     * Get the packets to send.
     * @param out  Receives the packets.
     * @param now  The time.
     */
    void next(std::deque<Datagram>& out, Time now);

    /** Get the time for the next call of next(). */
    Time nextTime() const;

    /** Tell if there is a path. */
    bool connected() const noexcept { return selected_ != nullptr; }

    /** Get the time of the last message of the other computer that is not data. */
    Time lastHeard() const noexcept { return lastHeard_; }

    /** Get the kind of the path. Call this function only if connected(). */
    CandidateKind kind() const noexcept { return selected_->kind; }

    /**
     * Make a packet with data for the other computer. There must be a path.
     * @param data  The data.
     */
    Datagram wrap(ByteView data) const;

    /**
     * End the use of the relay servers.
     * @param out  Receives the packets.
     */
    void close(std::deque<Datagram>& out) const;

private:
    /** A possible path. */
    struct Path {
        Relay* relay = nullptr;  ///< The relay on this side, or null.
        Address remote;
        CandidateKind kind{};
        int rank = 0;            ///< A larger number is a better path.
        bool works = false;
        bool waits = false;      ///< A request is in the network.
        TransactionId request{};  ///< The number of this request.
        Time start;              ///< The time for the next request.
        int failures = 0;
    };

    /**
     * Add a path if it does not exist.
     * @param relay   The relay on this side, or null.
     * @param remote  The address of the other computer.
     * @param kind    The kind of this address.
     * @param now     The time.
     * @return The path, or null if there are too many.
     */
    Path* addPath(Relay* relay, const Address& remote, CandidateKind kind, Time now);

    /**
     * Use the result of a request to the other computer.
     * @param path      The path.
     * @param answered  False if no answer came.
     * @param selected  True if the request told the other computer to use the path.
     * @param now       The time.
     */
    void endCheck(Path& path, bool answered, bool selected, Time now);

    /**
     * Examine a path.
     * @param path    The path.
     * @param select  True to tell the other computer to use it.
     * @param tries   The number of packets.
     */
    void check(Path& path, bool select, int tries);

    /**
     * Use a STUN message from the other computer.
     * @param relay   The relay that it came through, or null.
     * @param from    The sender.
     * @param packet  The message.
     * @param now     The time.
     */
    void answerCheck(Relay* relay, const Address& from, ByteView packet, Time now);

    /**
     * Make the packet for a path.
     * @param path  The path.
     * @param data  The data.
     */
    static Datagram wrap(const Path& path, ByteView data);

    /** Ask the STUN servers for the public address. */
    void askPublicAddress();

    /** Tell if the computer has a socket for an address. */
    bool canReach(const Address& address) const;

    PathSettings settings_;
    Time startTime_;
    int waiting_ = 0;  ///< The STUN servers without an answer.
    std::vector<Address> public_;
    RequestQueue requests_;
    std::vector<std::unique_ptr<Relay>> relays_;
    Offer own_;
    bool complete_ = false;  ///< own_ has its candidates.
    std::optional<Offer> other_;
    bool selects_ = false;
    std::list<Path> paths_;
    Path* selected_ = nullptr;
    Time lastHeard_{};
    Time keepTime_ = Time::max();  ///< The next packet that keeps the public port open before start().
    std::deque<Datagram> answers_;
};

}  // namespace solidvnc::p2p
