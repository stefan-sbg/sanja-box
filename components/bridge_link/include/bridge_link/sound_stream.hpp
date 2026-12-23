#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

#include "bridge_link/frames.hpp"

namespace sanja {

// Where the sound after a Track change is from.
struct SoundTrack {
    std::uint32_t index = 0;  // within the Content, 0 = first
    std::uint32_t offsetMs = 0;
    std::uint32_t durationMs = 0;  // 0 while unknown
};

// Travels in line with the sound.
struct SoundMarker {
    bool end = false;  // nothing comes after it
    SoundTrack track;  // otherwise: this Track starts here
    // Not from the bridge's markers: somebody plays something else on the
    // account, the stream is over at once.
    bool takenOver = false;
};

// The control message that asks the bridge for a Spotify Context, from this
// offset in this Track (0 = first).
std::string playRequest(const std::string& contextUri, std::uint32_t trackIndex, std::uint32_t offsetMs);

// Takes the sound a BoxLink receives. False: the bridge does not follow the
// format, give the connection up.
class SoundReceiver {
public:
    virtual ~SoundReceiver() = default;
    virtual bool sound(std::uint32_t stream, const std::uint8_t* data, std::size_t size) = 0;
    virtual bool marker(std::uint32_t stream, const SoundMarker& marker) = 0;
    // The bridge cannot go on with this stream. takenOver: because somebody
    // plays something else on the Child's Spotify Account.
    virtual void lost(std::uint32_t stream, bool takenOver) = 0;
};

// The sound between the bridge and the box's output: 16-bit stereo at
// 44.1 kHz. It buffers the current stream, throws away sound of any other,
// tells the bridge how much more it may send, and counts what was heard, not
// what the output has merely taken. It does no I/O and has no lock: the owner
// moves the sound and the frames and calls it from one task at a time.
class SoundStream : public SoundReceiver {
public:
    static constexpr std::size_t kFrameBytes = 4;  // one sample frame: left and right
    static constexpr std::uint32_t kSampleRate = 44100;

    // memory: room for capacity sample frames.
    SoundStream(std::uint8_t* memory, std::size_t capacity) : memory_(memory), capacity_(capacity) {}

    // Asks the bridge for a new stream with this control message and throws
    // away everything of the one before. Returns the stream's number.
    std::uint32_t start(const std::string& request, std::uint32_t nowMs);
    void stop(std::uint32_t nowMs);
    // Goes on in the Context of the current stream, in a new one that plays:
    // to is "next", "previous" or "restart". The bridge adds up skips that
    // follow each other before anything was heard. False, and nothing
    // changes, if the current stream brings nothing more.
    bool skip(const std::string& to, std::uint32_t nowMs);

    // Sound is only asked for and expected while there is a link. A stream
    // does not survive the loss of its link: what is buffered plays on, but
    // nothing follows until the next start().
    void linkOpened() { linkOpen_ = true; }
    void linkClosed();

    bool sound(std::uint32_t stream, const std::uint8_t* data, std::size_t size) override;
    bool marker(std::uint32_t stream, const SoundMarker& marker) override;
    // As after the loss of the link: only the next start() brings more. After a
    // takeover nothing more is heard either, and nextHeard() tells it.
    void lost(std::uint32_t stream, bool takenOver) override;

    // Takes up to maxFrames sample frames for the output. inOutput: how many
    // of those taken before the output has not played yet.
    std::size_t read(std::int16_t* pcm, std::size_t maxFrames, std::size_t inOutput, std::uint32_t nowMs);

    // Pausing keeps the buffer, and the bridge is told, so that Soloist pauses
    // too; it may still send what it has taken from Soloist by then. What the output still holds would be heard on:
    // the owner makes it drop that and then says so with silenced(), and the
    // dropped sound comes again after resume(). inOutput: as for read().
    // False: nothing was to be heard any more anyway.
    bool pause(std::uint32_t nowMs);
    void silenced(std::size_t inOutput);
    void resume();
    // Whether the rest of the stream is here or can still come.
    bool canResume() const { return number_ != 0 && (fed_ || endAt_); }

    // From now on the stream should be heard: Spotify has accepted the start.
    void expectSound(std::uint32_t nowMs);
    // Whether nothing has been heard for 10 s although it should have been,
    // whatever the cause; a pause and the end are none. Says so again every
    // 10 s until the stream is stopped. To be asked all the time, a few times a
    // second at least.
    bool soundStaysAway(std::uint32_t nowMs);

    // The next marker the playback has reached, each one once. Once the sound
    // stays away, that includes a Track that nothing has been heard of.
    std::optional<SoundMarker> nextHeard();
    // The Track being heard and how far; nothing before the first one. After
    // a skip where it goes, as soon as the bridge has said it.
    std::optional<SoundTrack> heardTrack() const;

    // The Track being heard and how far, each time another half second of it has
    // been heard.
    std::optional<SoundTrack> nextProgress();

    // A stream is to be heard (now or once enough is buffered): not
    // stopped, not paused, not at its end, and there is or will be sound.
    bool isPlaying() const;

    // What to send to the bridge now, in this order. signalDbm: the Wi-Fi
    // signal, for the report: every 10 s while playing, after a dropout and at
    // the end. Dropouts and their silence are counted over all streams.
    std::vector<LinkFrame> takeFrames(std::uint32_t nowMs, int signalDbm);

private:
    struct Placed {
        std::uint64_t at;
        SoundMarker marker;
    };

    void discard();  // the current stream
    void heard(std::size_t inOutput);
    void endDropout(std::uint32_t nowMs);
    std::string report(std::uint32_t nowMs, int signalDbm) const;

    std::uint8_t* memory_;  // a ring; sample frame n of the stream is at n % capacity_
    std::size_t capacity_;
    std::vector<LinkFrame> requests_;  // not sent yet
    std::uint32_t lastNumber_ = 0;
    bool linkOpen_ = false;

    // The current stream, all counted in sample frames from its start:
    // heard_ <= read_ <= received_ <= granted_ <= heard_ + capacity_.
    std::uint32_t number_ = 0;  // 0: none
    bool fed_ = false;          // the link it was asked for on is still there, and so is Soloist
    bool skipped_ = false;      // it is the answer to a skip
    std::uint64_t granted_ = 0;
    std::uint64_t received_ = 0;
    std::uint64_t read_ = 0;
    std::uint64_t heard_ = 0;
    std::optional<std::uint64_t> endAt_;
    std::deque<Placed> markers_;  // not heard yet
    std::optional<Placed> track_;  // the one being heard
    std::uint64_t progressAt_ = 0;  // heard when last told by nextHeard() or nextProgress()
    bool filling_ = false;         // waiting until enough is buffered
    bool paused_ = false;
    bool expected_ = false;           // see expectSound()
    bool away_ = false;               // soundStaysAway() has said so
    std::uint64_t heardThen_ = 0;     // at quietSinceMs_
    std::uint32_t quietSinceMs_ = 0;  // when something was last heard, or not yet expected
    bool takenOver_ = false;  // not told by nextHeard() yet; there is no stream then

    std::uint32_t dropouts_ = 0;
    std::uint32_t silentMs_ = 0;                  // in dropouts that are over
    std::optional<std::uint32_t> silentSinceMs_;  // the dropout that is not
    std::optional<std::uint64_t> lowest_;         // buffered since the last report
    std::uint32_t reportedMs_ = 0;
    bool reportDue_ = false;
};

}  // namespace sanja
