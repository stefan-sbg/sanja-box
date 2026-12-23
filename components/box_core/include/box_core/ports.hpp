#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "box_core/configuration.hpp"
#include "box_core/card.hpp"
#include "box_core/settings.hpp"
#include "box_core/track_time.hpp"

namespace sanja {

// Outputs of the Box Core. Hardware adapters implement these; host tests use
// fakes. Ports describe *what* the box shows or does, never *how*.

// What the LED ring should show. The LED adapter renders each pattern
// (including its animation) until it is told to show another one.
enum class LedPattern {
    Off,
    Boot,         // boot animation after power-on
    Idle,         // on, nothing to report: a faint dot runs slowly around the ring
    KnownCard,    // short green flash: the box knows the placed Card
    UnknownCard,  // short red flash: the box does not know the placed Card
    CannotPlay,   // short red flash: the Card's Content cannot play now (no Wi-Fi, no Spotify, ...)
    Progress,     // the ring filled as far as the current track has played
    Volume,       // the volume while the encoder turns, see setVolumeLevel()
    Acknowledge,  // short white flash: a button combination took effect
    Battery,      // the battery level after a tap on the encoder, see setBatteryLevel()
    BatteryLow,   // the ring blinks orange: the battery is low
    TakenOver,    // the ring breathes purple: another device took over the Spotify Context; place the Card again
    Waiting,      // the ring breathes green: the box knows the Card and starts it once Spotify can be reached
};

class LedPort {
public:
    virtual ~LedPort() = default;
    // Called only when the pattern changes.
    virtual void show(LedPattern pattern) = 0;
    // How far the current track has played, 0..1000 per mille, for the
    // Progress pattern. Called only when the level changes, whichever
    // pattern is shown at the time.
    virtual void setProgress(std::uint16_t perMille) { (void)perMille; }
    // What the Volume pattern shows: volume out of maxVolume, the active
    // limit. Called before show(Volume) and whenever the shown volume changes.
    virtual void setVolumeLevel(std::uint8_t volume, std::uint8_t maxVolume) {
        (void)volume;
        (void)maxVolume;
    }
    // What the Battery pattern shows: the charge left, 0..100 per cent.
    // Called before show(Battery).
    virtual void setBatteryLevel(std::uint8_t percent) { (void)percent; }
    // How bright every pattern is: per cent of the ring's maximum brightness,
    // 1..100. Called at boot and whenever a Parent changes it.
    virtual void setBrightness(std::uint8_t percent) { (void)percent; }
};

// Where the audio comes out. The volume is a level from 0 to kMaxVolume
// (settings.hpp); the adapter maps it to a gain.
class AudioOutput {
public:
    virtual ~AudioOutput() = default;
    virtual void setVolume(std::uint8_t volume) = 0;
    // The speaker plays unless headphones are plugged in.
    virtual void setSpeakerOn(bool on) = 0;
};

// Switches the box off. The adapter powers the peripherals down and sleeps
// until the encoder is pressed; waking boots the box afresh. The core has
// saved the Position and stopped the Player before it calls powerOff().
class Power {
public:
    virtual ~Power() = default;
    virtual void powerOff() = 0;
};

// Monotonic milliseconds since boot.
class Clock {
public:
    virtual ~Clock() = default;
    virtual std::uint32_t nowMs() const = 0;
};

// One entry of an SD Folder listing: a file or a subfolder, by name only.
struct SdEntry {
    std::string name;
    bool isFolder = false;
};

// A stream of bytes, e.g. an HTTP request body arriving from the network,
// so that a large upload never has to fit in memory. The web server
// implements it; firmware and SD uploads read it.
class ByteSource {
public:
    virtual ~ByteSource() = default;
    // Reads up to capacity bytes into buffer. Returns the number read (> 0),
    // 0 at the end of the stream, or < 0 if the stream broke.
    virtual int read(std::uint8_t* buffer, std::size_t capacity) = 0;
};

// A file being written to the SD card. It appears at its path only once
// finish() succeeds; destroying the writer before that discards it.
class SdFileWriter {
public:
    virtual ~SdFileWriter() = default;
    virtual bool write(const char* data, std::size_t size) = 0;
    virtual bool finish() = 0;
};

// The box's SD card. Paths are absolute from the SD root, e.g. "/bobo";
// the adapter maps them to its mount point.
class SdFiles {
public:
    virtual ~SdFiles() = default;
    // The entries of a folder in any order; empty if it does not exist.
    virtual std::vector<SdEntry> list(const std::string& folderPath) = 0;
    // Creates a folder; false if the SD card could not.
    virtual bool makeFolder(const std::string& folderPath) = 0;
    // Starts writing a new file; nullptr if the SD card cannot.
    virtual std::unique_ptr<SdFileWriter> createFile(const std::string& filePath) = 0;
    // Free space on the SD card in bytes; 0 without a card.
    virtual std::uint64_t freeBytes() = 0;
    // Deletes a file, or a folder with everything in it; false if the SD
    // card could not (completely).
    virtual bool remove(const std::string& path) = 0;
};

// Plays audio tracks. Commands return at once; the Player reports back
// through events (TrackEnded, TrackProgress).
class Player {
public:
    virtual ~Player() = default;
    // Starts a track offsetMs into it (0: from its beginning), replacing
    // whatever played before. playId comes back in the TrackEnded and
    // TrackProgress events of this track, so the core can ignore reports
    // about tracks it has already moved away from.
    virtual void play(const std::string& trackPath, std::uint32_t playId, std::uint32_t offsetMs) = 0;
    virtual void pause() = 0;
    virtual void resume() = 0;
    // Stops and releases the current track. Once it returns, the track's
    // file is closed, so it can be deleted.
    virtual void stop() = 0;
};

// Where playback of a Card's Content last stopped: the track within the
// Content (0 = first, in play order) and the offset within that track.
struct Position {
    std::uint32_t trackIndex = 0;
    std::uint32_t offsetMs = 0;

    friend bool operator==(const Position& a, const Position& b) {
        return a.trackIndex == b.trackIndex && a.offsetMs == b.offsetMs;
    }
    friend bool operator!=(const Position& a, const Position& b) { return !(a == b); }
};

// Persistent storage in internal flash; survives power cycles and updates.
// Writes wear the flash, so the core writes sparingly.
class Storage {
public:
    virtual ~Storage() = default;

    // Positions. The Position saved for this Card, if any.
    virtual std::optional<Position> loadPosition(const CardUid& card) = 0;
    virtual void savePosition(const CardUid& card, const Position& position) = 0;
    // Forgets the Card's Position, so its Content starts from the beginning.
    virtual void erasePosition(const CardUid& card) = 0;

    // Cards: every known Card with its name and Content, in the order the
    // Parents added them. Saved as a whole whenever a Parent changes one.
    virtual std::vector<Card> loadCards() = 0;
    virtual void saveCards(const std::vector<Card>& cards) = 0;

    // Configuration: Parent Accounts, their sessions, saved Wi-Fi networks.
    virtual std::vector<ParentAccount> loadParentAccounts() = 0;
    virtual void saveParentAccounts(const std::vector<ParentAccount>& accounts) = 0;
    virtual std::vector<Session> loadSessions() = 0;
    virtual void saveSessions(const std::vector<Session>& sessions) = 0;
    virtual std::vector<WifiNetwork> loadWifiNetworks() = 0;
    virtual void saveWifiNetworks(const std::vector<WifiNetwork>& networks) = 0;

    // Settings a Parent changed; nothing if none were ever saved.
    virtual std::optional<Settings> loadSettings() = 0;
    virtual void saveSettings(const Settings& settings) = 0;
    // The connection to the Child's Spotify Account: the Parent's Client ID
    // and the refresh token (empty while not connected).
    virtual SpotifyConnection loadSpotifyConnection() = 0;
    virtual void saveSpotifyConnection(const SpotifyConnection& connection) = 0;
    // The Pairing Code of the Spotify Bridge; empty while not paired.
    virtual std::string loadBridgeCode() = 0;
    virtual void saveBridgeCode(const std::string& code) = 0;
};

// Wi-Fi: the setup access point and joining saved networks. The adapter
// reports back with NetworkConnected / NetworkConnectFailed /
// NetworkDisconnected events.
class NetworkPort {
public:
    virtual ~NetworkPort() = default;
    virtual void openSetupAccessPoint() = 0;
    virtual void closeSetupAccessPoint() = 0;
    // Join the strongest of these networks that is in range, and keep
    // trying in the background while none is. Staying on a joined network
    // that is among them is fine; a joined network that is not (it was
    // deleted) is left at once. An empty list only leaves.
    virtual void join(const std::vector<WifiNetwork>& networks) = 0;
};

// Randomness and password hashing.
class Crypto {
public:
    virtual ~Crypto() = default;
    // A fresh, unguessable random string (hex), e.g. for session tokens.
    virtual std::string randomToken() = 0;
    // A slow, salted hash of the password.
    virtual std::string hashPassword(const std::string& password, const std::string& salt) = 0;
    // The SHA-256 digest of data: 32 raw bytes.
    virtual std::string sha256(const std::string& data) = 0;
};

// What Spotify's accounts service answered to a token request.
struct SpotifyTokenGrant {
    enum class Outcome {
        Ok,
        Rejected,     // Spotify refused: code or refresh token invalid, revoked or expired
        Unreachable,  // no answer (no internet, timeout, server error); try again later
    };
    Outcome outcome = Outcome::Unreachable;
    std::string accessToken;
    std::string refreshToken;  // may be empty on refresh: keep the old one
    std::uint32_t expiresInS = 0;
};

// Spotify's accounts service (accounts.spotify.com/api/token), Authorization
// Code with PKCE: no client secret. Calls block until Spotify answers.
class SpotifyAccounts {
public:
    virtual ~SpotifyAccounts() = default;
    virtual SpotifyTokenGrant exchangeCode(const std::string& clientId, const std::string& code,
                                           const std::string& codeVerifier, const std::string& redirectUri) = 0;
    virtual SpotifyTokenGrant refresh(const std::string& clientId, const std::string& refreshToken) = 0;
};

// The track of a Spotify Context being heard, and how far.
struct HeardTrack {
    std::uint32_t index = 0;  // within the Context, 0 = first
    TrackTime time;
};

// The Spotify Connect receiver, which plays a Spotify Context the Web API
// started on it: cspot on the box itself, or the Spotify Bridge. Commands
// return at once. It reports back through events: SpotifyTrackPlaying while
// a track plays, SpotifyContextEnded when the Context has run out,
// SpotifySoundStayedAway when it should be heard but is not.
class SpotifyReceiver {
public:
    virtual ~SpotifyReceiver() = default;
    // Whether starting a Context is worth trying at all. While not (e.g. the
    // Spotify Bridge cannot be reached), a Spotify Card flashes red at once.
    // A receiver that is ready may still have to log in, see isRegistered().
    virtual bool isReady() const = 0;
    // Logged in to the Child's Spotify Account, so the Web API can see the
    // receiver as a Spotify Connect device.
    virtual bool isRegistered() const = 0;
    // Logs in (again) with the stored credentials; returns at once.
    virtual void registerDevice() = 0;
    // Whether resume() can still go on with the paused Context. Otherwise,
    // e.g. after the link to the Spotify Bridge was lost, it has to be started
    // again.
    virtual bool canResume() const { return true; }
    virtual void pause() = 0;
    virtual void resume() = 0;
    // What is heard at this moment, or where a skip goes once that is known.
    // nullopt: unknown, or the receiver only tells it through events.
    virtual std::optional<HeardTrack> heardTrack() const { return std::nullopt; }
    // Whether a skip silences the old track at once and plays, also from a
    // pause; heardTrack() is then unknown until the receiver knows where the
    // skip goes. Otherwise a paused track is resumed before the skip.
    virtual bool skipsByItself() const { return false; }
    virtual void next() = 0;
    virtual void previous() = 0;      // the track before the current one
    virtual void restartTrack() = 0;  // the current track from its beginning
    // Stops and lets go of the Context, e.g. because an SD Folder plays now.
    virtual void stop() = 0;
};

// Starting a Spotify Context on the box at a Position.
struct SpotifyStart {
    std::uint32_t playId = 0;  // comes back in SpotifyStarted / SpotifyStartFailed
    std::string contextUri;    // "spotify:playlist:..."
    Position from;             // track index within the Context, offset within the track
};

// The Spotify Web API (api.spotify.com) for the Child's Spotify Account.
// Requests return at once; the adapter answers them through events, so the
// core never waits for Spotify.
class SpotifyWebApi {
public:
    virtual ~SpotifyWebApi() = default;
    // Plays the Context on the box's Spotify Connect receiver (waiting a
    // little for it to show up after registering), in its original order:
    // shuffle and repeat off. Answers with SpotifyStarted or
    // SpotifyStartFailed carrying start.playId.
    virtual void startContext(const SpotifyStart& start) = 0;
};

// Everything the box needs for Spotify: the accounts service (connecting
// the Child's Spotify Account), the Spotify Connect receiver and the
// Spotify Web API that starts Contexts on it.
struct SpotifyPorts {
    SpotifyAccounts& accounts;
    SpotifyReceiver& receiver;
    SpotifyWebApi& webApi;
};

// The link to the Spotify Bridge. Commands return at once.
class BridgePort {
public:
    virtual ~BridgePort() = default;
    // Finds the bridge in the home network, connects with this Pairing Code
    // (normalised) and from then on stays connected by itself, until another
    // connect() or disconnect().
    virtual void connect(const std::string& code) = 0;
    virtual void disconnect() = 0;
    // Only asked between connect() and disconnect(). Must not block.
    virtual BridgeConnection status() const = 0;
    // Days until the bridge's build of Soloist expires, 0 once it has;
    // nothing while that is unknown. Asked like status().
    virtual std::optional<int> soloistDaysLeft() const = 0;
};

}  // namespace sanja
