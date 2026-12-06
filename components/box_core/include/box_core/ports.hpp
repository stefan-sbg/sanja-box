#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace sanja {

// Outputs of the Box Core. Hardware adapters implement these; host tests use
// fakes. Ports describe *what* the box shows or does, never *how*.

// What the LED ring should show. The LED adapter renders each pattern
// (including its animation) until it is told to show another one.
enum class LedPattern {
    Off,
    Boot,         // boot animation after power-on
    Idle,         // nothing to report
    KnownCard,    // short green flash: the box knows the placed Card
    UnknownCard,  // short red flash: the box does not know the placed Card
    Progress,     // the ring filled as far as the current track has played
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

// Read access to the box's SD card. Paths are absolute from the SD root,
// e.g. "/bobo"; the adapter maps them to its mount point.
class SdFiles {
public:
    virtual ~SdFiles() = default;
    // The entries of a folder in any order; empty if it does not exist.
    virtual std::vector<SdEntry> list(const std::string& folderPath) = 0;
};

// Plays audio tracks. Commands return at once; the Player reports back
// through events (TrackEnded).
class Player {
public:
    virtual ~Player() = default;
    // Starts a track from its beginning, replacing whatever played before.
    // playId comes back in the TrackEnded event of this track, so the core
    // can ignore reports about tracks it has already moved away from.
    virtual void play(const std::string& trackPath, std::uint32_t playId) = 0;
    virtual void pause() = 0;
    virtual void resume() = 0;
    // Stops and releases the current track.
    virtual void stop() = 0;
};

}  // namespace sanja
