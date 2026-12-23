#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "bridge_link/frames.hpp"
#include "bridge_link/sound_stream.hpp"

namespace sanja {

using LinkNonce = std::array<std::uint8_t, 32>;

// How an attempt to connect to the bridge, or a connection, ended.
enum class LinkEnd {
    NotFound,         // no bridge in the home network, or no TCP connection to it
    Lost,             // closed, silent for too long, or it does not follow the format
    WrongCode,        // one side has another Pairing Code
    Incompatible,     // the bridge speaks another version of the link
    TooManyAttempts,  // the bridge wants the box to wait, see retryAfterMs()
};

// One connection to the Spotify Bridge from the box's end, after TCP is up:
// the handshake that proves the Pairing Code both ways, heartbeats, control
// messages and the sound, which it passes on. It does no I/O itself: the owner passes in what it
// received and the time, and sends what takeOutput() returns.
class BoxLink {
public:
    // code: the normalised Pairing Code. nonce: fresh random bytes, never
    // used for another connection.
    BoxLink(std::string code, const LinkNonce& nonce, std::uint32_t nowMs);

    // Where the sound goes; without one it is thrown away.
    void setSoundReceiver(SoundReceiver* receiver) { sound_ = receiver; }

    void received(const std::uint8_t* data, std::size_t size, std::uint32_t nowMs);
    // Heartbeats and timeouts; call it at least every second.
    void tick(std::uint32_t nowMs);
    // Puts a frame into the output; dropped unless the link is open.
    void send(const LinkFrame& frame);
    // The bytes to send now; empty if none.
    std::string takeOutput();

    // Both sides have proved the code.
    bool isOpen() const { return open_ && !end_; }
    // Set once the connection is over; close it then.
    std::optional<LinkEnd> end() const { return end_; }
    // With LinkEnd::TooManyAttempts: how long the bridge wants the box to wait.
    std::uint32_t retryAfterMs() const { return retryAfterMs_; }

    // Whether the bridge is logged in to the Child's Spotify Account;
    // nothing until it has said so.
    std::optional<bool> spotifyLoggedIn() const { return spotifyLoggedIn_; }
    // Until the bridge's build of Soloist expires, 0 once it has; nothing
    // while the bridge does not know.
    std::optional<int> soloistDaysLeft() const { return soloistDaysLeft_; }

private:
    void handle(const LinkFrame& frame);
    void answerChallenge(const std::string& payload);
    void checkWelcome(const std::string& payload);
    void refused(const std::string& payload);
    void control(std::uint32_t stream, const std::string& payload);
    void marker(std::uint32_t stream, const std::string& payload);
    void put(std::uint8_t type, const std::string& payload);

    std::string code_;
    LinkNonce nonce_;
    std::string bridgeNonce_;  // empty until the bridge's challenge came
    LinkFrameReader reader_;
    SoundReceiver* sound_ = nullptr;
    std::string output_;
    std::uint32_t startedMs_;
    std::uint32_t heardMs_;
    std::uint32_t heartbeatMs_;
    bool open_ = false;
    std::optional<LinkEnd> end_;
    std::uint32_t retryAfterMs_ = 0;
    std::optional<bool> spotifyLoggedIn_;
    std::optional<int> soloistDaysLeft_;
};

}  // namespace sanja
