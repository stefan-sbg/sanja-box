// The sound the Spotify Bridge sends, as the box buffers and plays it
// (docs/bridge-link.md): streams, credit, in-line markers and dropouts.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "bridge_link/sound_stream.hpp"

namespace sanja {
namespace {

constexpr std::size_t kCapacity = 99225;  // sample frames: 2.25 s, as in the firmware
constexpr std::size_t kHalfASecond = 22050;
constexpr std::size_t kTwoSeconds = 88200;
constexpr std::size_t kInDma = 4096;  // what the output holds after taking it, about 93 ms

class BridgeSoundStream : public ::testing::Test {
protected:
    std::vector<std::uint8_t> memory = std::vector<std::uint8_t>(kCapacity * SoundStream::kFrameBytes);
    SoundStream stream{memory.data(), kCapacity};
    std::uint32_t now = 0xFFFFF000;  // the clock wraps around during the tests
    std::uint32_t current = 0;       // the stream's number
    std::uint16_t nextSent = 1;      // every sample frame carries a number, so that a lost, repeated
                                     // or stale one shows

    void SetUp() override { stream.linkOpened(); }

    void start() {
        current = stream.start(R"({"type":"tone"})", now);
        takeFrames();  // the request and the first credit
    }

    static std::string frames(std::uint16_t first, std::size_t count) {
        std::string data;
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint16_t number = static_cast<std::uint16_t>(first + i);
            for (int channel = 0; channel < 2; ++channel) {
                data += static_cast<char>(number);
                data += static_cast<char>(number >> 8);
            }
        }
        return data;
    }

    bool sound(std::uint32_t number, const std::string& data) {
        return stream.sound(number, reinterpret_cast<const std::uint8_t*>(data.data()), data.size());
    }

    // The bridge sends count more sample frames of the current stream.
    void send(std::size_t count) {
        while (count > 0) {
            const std::size_t part = std::min<std::size_t>(count, 1024);
            ASSERT_TRUE(sound(current, frames(nextSent, part)));
            nextSent = static_cast<std::uint16_t>(nextSent + part);
            count -= part;
        }
    }

    bool track(std::uint32_t index, std::uint32_t offsetMs = 0) {
        return stream.marker(current, SoundMarker{false, SoundTrack{index, offsetMs, 60000}});
    }
    bool end() { return stream.marker(current, SoundMarker{true, {}}); }

    // The numbers of the sample frames the output gets when it asks for
    // count while it still holds inOutput.
    std::vector<std::uint16_t> play(std::size_t count, std::size_t inOutput = 0) {
        std::vector<std::int16_t> pcm(count * 2);
        const std::size_t got = stream.read(pcm.data(), count, inOutput, now);
        std::vector<std::uint16_t> numbers;
        for (std::size_t i = 0; i < got; ++i) {
            EXPECT_EQ(pcm[2 * i], pcm[2 * i + 1]);
            numbers.push_back(static_cast<std::uint16_t>(pcm[2 * i]));
        }
        return numbers;
    }

    std::vector<LinkFrame> takeFrames(int signalDbm = -60) { return stream.takeFrames(now, signalDbm); }

    // Everything the box sends now is this one message; "" if it sends none.
    std::string onlyMessage() {
        const auto sent = takeFrames();
        if (sent.empty()) return "";
        EXPECT_EQ(sent.size(), 1u);
        EXPECT_EQ(sent[0].type, kLinkControl);
        return sent[0].payload;
    }

    static std::uint32_t creditIn(const std::vector<LinkFrame>& sent) {
        std::uint32_t bytes = 0;
        for (const LinkFrame& frame : sent) {
            if (frame.type != kLinkCredit) continue;
            EXPECT_EQ(frame.payload.size(), 4u);
            std::uint32_t value = 0;
            for (unsigned char c : frame.payload) value = value << 8 | c;
            bytes += value;
        }
        return bytes;
    }

    static std::vector<std::uint16_t> numbers(std::uint16_t first, std::size_t count) {
        std::vector<std::uint16_t> result;
        for (std::size_t i = 0; i < count; ++i) result.push_back(static_cast<std::uint16_t>(first + i));
        return result;
    }
};

// --- Progress ---

TEST_F(BridgeSoundStream, ProgressIsReportedEveryHalfSecondHeard) {
    start();
    ASSERT_TRUE(track(4, 30000));
    send(3 * kHalfASecond);
    play(kHalfASecond);
    play(1, kInDma);
    stream.nextHeard();
    EXPECT_FALSE(stream.nextProgress());  // taken, but not heard yet

    play(1, 1);
    const auto progress = stream.nextProgress();
    ASSERT_TRUE(progress);
    EXPECT_EQ(progress->index, 4u);
    EXPECT_EQ(progress->offsetMs, 30500u);
    EXPECT_EQ(progress->durationMs, 60000u);
    EXPECT_FALSE(stream.nextProgress());  // once

    play(kHalfASecond, 0);
    play(1, 0);
    EXPECT_EQ(stream.nextProgress()->offsetMs, 31000u);
}

TEST_F(BridgeSoundStream, ProgressCountsFromTheTrackThatIsHeard) {
    start();
    ASSERT_TRUE(track(0));
    send(1000);
    ASSERT_TRUE(track(1));
    send(2 * kHalfASecond);
    play(1000 + kHalfASecond - 100);
    play(1);
    while (stream.nextHeard()) {
    }
    EXPECT_FALSE(stream.nextProgress());  // the change itself has just told where playback is
    play(200);
    play(1);
    EXPECT_EQ(stream.nextProgress()->index, 1u);
}

// --- Streams ---

TEST_F(BridgeSoundStream, PlaysWhatTheBridgeSendsOnceHalfASecondIsBuffered) {
    start();
    send(kHalfASecond - 1);
    EXPECT_TRUE(play(512).empty());
    send(1);
    EXPECT_EQ(play(512), numbers(1, 512));
    EXPECT_EQ(play(512, 512), numbers(513, 512));
}

TEST_F(BridgeSoundStream, EveryStartGetsANewNumberAndAsksWithIt) {
    const std::uint32_t first = stream.start(R"({"type":"tone"})", now);
    const auto sent = takeFrames();
    ASSERT_EQ(sent.size(), 2u);  // the request before the credit: the bridge does not know the stream yet
    EXPECT_EQ(sent[0].type, kLinkControl);
    EXPECT_EQ(sent[0].stream, first);
    EXPECT_EQ(sent[0].payload, R"({"type":"tone"})");
    EXPECT_EQ(sent[1].type, kLinkCredit);
    EXPECT_EQ(sent[1].stream, first);
    const std::uint32_t second = stream.start(R"({"type":"tone"})", now);
    EXPECT_GT(first, 0u);
    EXPECT_GT(second, first);
    EXPECT_EQ(takeFrames().at(0).stream, second);
}

TEST_F(BridgeSoundStream, SoundOfAnotherStreamIsThrownAway) {
    start();
    const std::uint32_t old = current;
    send(kHalfASecond);
    start();
    EXPECT_TRUE(play(512).empty());  // what was buffered
    nextSent = 1000;
    send(kHalfASecond);
    EXPECT_TRUE(sound(old, frames(7, 1024)));  // what was under way
    EXPECT_TRUE(sound(current + 1, frames(7, 1024)));
    EXPECT_TRUE(stream.marker(old, SoundMarker{true, {}}));
    send(1024);
    EXPECT_EQ(play(kHalfASecond + 2048), numbers(1000, kHalfASecond + 1024));
}

TEST_F(BridgeSoundStream, NothingPlaysAfterStopAndTheBridgeIsTold) {
    start();
    send(kHalfASecond);
    stream.stop(now);
    EXPECT_FALSE(stream.isPlaying());
    EXPECT_TRUE(play(512).empty());
    const auto sent = takeFrames();
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(sent[0].stream, current);
    EXPECT_EQ(sent[0].payload, R"({"type":"stop"})");
    EXPECT_TRUE(sound(current, frames(1, 1024)));  // was under way
    EXPECT_TRUE(play(512).empty());
    stream.stop(now);
    EXPECT_TRUE(takeFrames().empty());
}

TEST_F(BridgeSoundStream, BrokenSoundIsRefused) {
    start();
    EXPECT_FALSE(sound(current, "abc"));  // half a sample frame
    EXPECT_TRUE(sound(current, ""));
    start();
    EXPECT_TRUE(end());
    EXPECT_FALSE(sound(current, frames(1, 1)));  // after the end
    EXPECT_FALSE(end());
}

// --- Credit ---

TEST_F(BridgeSoundStream, BridgeMaySendAsMuchAsTheBufferHolds) {
    stream.start("{}", now);
    EXPECT_EQ(creditIn(takeFrames()), kCapacity * 4);
    EXPECT_TRUE(takeFrames().empty());
}

TEST_F(BridgeSoundStream, SoundBeyondTheCreditIsRefused) {
    start();
    send(kCapacity);
    EXPECT_FALSE(sound(current, frames(1, 1)));
}

TEST_F(BridgeSoundStream, SoundThatWasHeardMakesRoomForMore) {
    start();
    send(kCapacity);
    play(8192);
    EXPECT_EQ(creditIn(takeFrames()), 0u);  // still in the output: not heard yet
    play(512, kInDma);
    EXPECT_EQ(creditIn(takeFrames()), (8192 - kInDma) * 4);
    play(512, kInDma);  // only a little more: not worth a frame
    EXPECT_EQ(creditIn(takeFrames()), 0u);
}

TEST_F(BridgeSoundStream, LongPlaybackLosesAndRepeatsNothing) {
    start();
    send(kHalfASecond);
    std::size_t room = kCapacity - kHalfASecond;
    std::uint16_t expected = 1;
    for (int i = 0; i < 1000; ++i) {
        const std::size_t part = std::min<std::size_t>(room, 700);  // never a divisor of the buffer
        send(part);
        room -= part;
        ASSERT_EQ(play(512, i == 0 ? 0 : 512), numbers(expected, 512)) << i;
        expected = static_cast<std::uint16_t>(expected + 512);
        room += creditIn(takeFrames()) / 4;
    }
}

// --- Track changes and the end ---

TEST_F(BridgeSoundStream, TrackChangeCountsOnceItsSoundIsHeard) {
    start();
    ASSERT_TRUE(track(4, 30000));
    send(kHalfASecond);
    ASSERT_TRUE(track(5));
    send(kHalfASecond);
    EXPECT_FALSE(stream.nextHeard());
    EXPECT_FALSE(stream.heardTrack());

    play(kHalfASecond + 512);
    EXPECT_FALSE(stream.nextHeard());  // taken by the output, but not heard
    play(1, kInDma);
    const auto first = stream.nextHeard();
    ASSERT_TRUE(first);
    EXPECT_FALSE(first->end);
    EXPECT_EQ(first->track.index, 4u);
    EXPECT_FALSE(stream.nextHeard());
    ASSERT_TRUE(stream.heardTrack());
    EXPECT_EQ(stream.heardTrack()->index, 4u);
    EXPECT_EQ(stream.heardTrack()->offsetMs, 30000 + (kHalfASecond + 512 - kInDma) * 1000 / 44100);
    EXPECT_EQ(stream.heardTrack()->durationMs, 60000u);

    play(1, 0);
    const auto second = stream.nextHeard();
    ASSERT_TRUE(second);
    EXPECT_EQ(second->track.index, 5u);
    EXPECT_EQ(stream.heardTrack()->index, 5u);
    EXPECT_EQ(stream.heardTrack()->offsetMs, 513u * 1000 / 44100);
}

TEST_F(BridgeSoundStream, EndCountsOnceEverythingBeforeItWasHeard) {
    start();
    track(0);
    send(1000);  // far less than half a second: nothing more will come
    end();
    EXPECT_EQ(play(4096), numbers(1, 1000));
    EXPECT_TRUE(stream.isPlaying());
    play(512, 400);
    EXPECT_FALSE(stream.nextHeard()->end);
    EXPECT_FALSE(stream.nextHeard());
    play(512, 0);
    ASSERT_TRUE(stream.isPlaying() == false);
    const auto heard = stream.nextHeard();
    ASSERT_TRUE(heard);
    EXPECT_TRUE(heard->end);
    EXPECT_FALSE(stream.nextHeard());
}

TEST_F(BridgeSoundStream, TracksWithoutAnySoundStillComeInOrder) {
    start();
    track(0);
    track(1);
    end();
    play(512);
    EXPECT_EQ(stream.nextHeard()->track.index, 0u);
    EXPECT_EQ(stream.nextHeard()->track.index, 1u);
    EXPECT_TRUE(stream.nextHeard()->end);
}

// --- Skipping ---

TEST_F(BridgeSoundStream, SkipSilencesTheTrackAndForgetsIt) {
    start();
    track(3);
    send(2 * kHalfASecond);
    play(kHalfASecond);
    play(1);
    stream.nextHeard();
    takeFrames();

    ASSERT_TRUE(stream.skip("next", now));
    EXPECT_FALSE(stream.heardTrack());
    EXPECT_TRUE(play(512).empty());
    EXPECT_TRUE(sound(current, frames(1, 512)));  // was still under way
    EXPECT_TRUE(play(512).empty());
    EXPECT_TRUE(stream.isPlaying());
    EXPECT_EQ(takeFrames()[0].payload, R"({"type":"skip","to":"next","heardIndex":3,"heardMs":500})");
}

TEST_F(BridgeSoundStream, SecondPressHasHeardNothingNew) {
    start();
    ASSERT_TRUE(stream.skip("next", now));
    ASSERT_TRUE(stream.skip("previous", now));
    const auto sent = takeFrames();
    EXPECT_EQ(sent[1].payload, R"({"type":"skip","to":"previous"})");
}

TEST_F(BridgeSoundStream, WhereASkipGoesCountsBeforeItsSound) {
    start();
    stream.skip("next", now);
    takeFrames();
    ++current;
    track(4);
    ASSERT_TRUE(stream.nextHeard());
    ASSERT_TRUE(stream.heardTrack());
    EXPECT_EQ(stream.heardTrack()->index, 4u);
    EXPECT_EQ(stream.heardTrack()->offsetMs, 0u);
    track(4, 20);  // now with its sound
    EXPECT_EQ(stream.nextHeard()->track.offsetMs, 20u);
    send(kHalfASecond);
    track(5);
    EXPECT_FALSE(stream.nextHeard());
}

TEST_F(BridgeSoundStream, SkipDuringAPausePlays) {
    start();
    stream.pause(now);
    ASSERT_TRUE(stream.skip("restart", now));
    ++current;
    takeFrames();
    send(kHalfASecond);
    EXPECT_EQ(play(1).size(), 1u);
}

TEST_F(BridgeSoundStream, SkipDoesNothingOnceNothingMoreComes) {
    EXPECT_FALSE(stream.skip("next", now));  // no stream
    start();
    track(3);
    send(kHalfASecond);
    stream.lost(current, false);
    EXPECT_FALSE(stream.skip("next", now));
    EXPECT_EQ(play(512).size(), 512u);  // it plays out
}

TEST_F(BridgeSoundStream, NewStreamForgetsTheMarkersOfTheOldOne) {
    start();
    track(3);
    send(kHalfASecond);
    end();
    start();
    EXPECT_FALSE(stream.heardTrack());
    send(kHalfASecond);
    play(512);
    play(1, 0);
    EXPECT_FALSE(stream.nextHeard());
}

TEST_F(BridgeSoundStream, FloodOfMarkersIsRefused) {
    start();
    int accepted = 0;
    while (accepted < 10000 && track(1)) ++accepted;
    EXPECT_GE(accepted, 16);
    EXPECT_LT(accepted, 1000);
}

// --- Pause ---

TEST_F(BridgeSoundStream, PauseKeepsTheBufferAndResumeContinuesWithTheNextSoundNotHeard) {
    start();
    send(kHalfASecond);
    play(8192);
    stream.pause(now);
    EXPECT_FALSE(stream.isPlaying());
    stream.silenced(kInDma);  // the output drops what it holds
    EXPECT_TRUE(play(512).empty());
    send(1024);  // was under way

    stream.resume();
    EXPECT_TRUE(stream.isPlaying());
    // The output may still be playing the silence it put in place of the sound.
    EXPECT_EQ(play(512, 1000), numbers(8192 - kInDma + 1, 512));
    EXPECT_EQ(play(kHalfASecond, 1512).size(), kHalfASecond + 1024 - (8192 - kInDma) - 512);
}

TEST_F(BridgeSoundStream, PausedStreamTakesNoMoreThanTheBufferHolds) {
    start();
    send(kCapacity);
    play(8192);
    stream.pause(now);
    stream.silenced(kInDma);
    EXPECT_EQ(creditIn(takeFrames()), (8192 - kInDma) * 4);
    for (int i = 0; i < 100; ++i) {
        now += 1000;
        play(512);
        EXPECT_TRUE(takeFrames().empty());  // neither credit nor reports
    }
}

TEST_F(BridgeSoundStream, StartEndsAPause) {
    start();
    stream.pause(now);
    start();
    send(kHalfASecond);
    EXPECT_EQ(play(512).size(), 512u);
}

// --- Dropouts and reports ---

TEST_F(BridgeSoundStream, DropoutWaitsForHalfASecondOfSoundAgain) {
    start();
    send(kHalfASecond);
    play(kHalfASecond);
    EXPECT_TRUE(play(512, 300).empty());
    send(100);
    EXPECT_EQ(play(512, 200).size(), 100u);  // came just in time: no dropout
    EXPECT_TRUE(play(512, 0).empty());       // silent now
    send(kHalfASecond - 1);
    EXPECT_TRUE(play(512).empty());
    send(1);
    EXPECT_EQ(play(512).size(), 512u);
}

TEST_F(BridgeSoundStream, DropoutIsReportedOnceItIsOver) {
    start();
    send(kHalfASecond);
    play(kHalfASecond);
    play(512, 0);
    EXPECT_EQ(creditIn(takeFrames()), kHalfASecond * 4);
    now += 700;
    send(kHalfASecond);
    play(512, 0);
    EXPECT_EQ(onlyMessage(),
              R"({"type":"stats","heardMs":500,"bufferedMs":500,"lowestMs":0,"dropouts":1,"silentMs":700,"signal":-60})");
    EXPECT_EQ(onlyMessage(), "");
}

TEST_F(BridgeSoundStream, ReportsEveryTenSecondsWhilePlaying) {
    start();
    send(88200);
    play(512);
    now += 9900;
    EXPECT_EQ(onlyMessage(), "");
    play(43588);     // 1 s taken
    play(512, 4410);  // 0.1 s of it not heard yet
    takeFrames(-71);  // the credit
    send(22050);
    play(1, 4922);
    now += 100;
    EXPECT_EQ(stream.takeFrames(now, -71).at(0).payload,
              R"({"type":"stats","heardMs":900,"bufferedMs":1600,"lowestMs":1100,"dropouts":0,"silentMs":0,"signal":-71})");
    now += 9900;
    EXPECT_EQ(onlyMessage(), "");
    now += 100;
    EXPECT_NE(onlyMessage(), "");
}

TEST_F(BridgeSoundStream, ReportsWhileADropoutLastsAndCountsItsSilence) {
    start();
    send(kHalfASecond);
    play(kHalfASecond);
    play(512, 0);
    takeFrames();
    now += 10000;
    EXPECT_EQ(onlyMessage(),
              R"({"type":"stats","heardMs":500,"bufferedMs":0,"lowestMs":0,"dropouts":1,"silentMs":10000,"signal":-60})");
}

TEST_F(BridgeSoundStream, EndIsReportedAndIsNoDropout) {
    start();
    send(kHalfASecond);
    play(1);
    end();
    play(kHalfASecond);
    play(512, 0);
    now += 60000;
    play(512, 0);
    EXPECT_EQ(onlyMessage(),
              R"({"type":"stats","heardMs":500,"bufferedMs":0,"lowestMs":500,"dropouts":0,"silentMs":0,"signal":-60})");
    now += 60000;
    EXPECT_EQ(onlyMessage(), "");
}

TEST_F(BridgeSoundStream, WaitingForTheFirstSoundOrPausedIsNoDropout) {
    start();
    now += 3000;
    play(512, 0);
    send(kHalfASecond);
    play(kHalfASecond);
    stream.pause(now);
    stream.silenced(0);
    now += 60000;
    play(512, 0);
    stream.resume();
    send(kHalfASecond);
    play(512, 0);
    now += 10000;
    const std::string report = takeFrames().back().payload;
    EXPECT_NE(report.find(R"("dropouts":0,"silentMs":0)"), std::string::npos) << report;
}

// --- The link ---

TEST_F(BridgeSoundStream, LostLinkPlaysWhatIsBufferedAndAsksForNothing) {
    start();
    send(kHalfASecond);
    stream.linkClosed();
    EXPECT_TRUE(stream.isPlaying());
    EXPECT_EQ(play(kHalfASecond).size(), kHalfASecond);
    play(512, 0);
    EXPECT_FALSE(stream.isPlaying());
    now += 5000;
    stream.linkOpened();
    EXPECT_TRUE(takeFrames().empty());  // the new link does not know the stream
}

TEST_F(BridgeSoundStream, DropoutsAreCountedAcrossALostLink) {
    start();
    send(kHalfASecond);
    play(kHalfASecond);
    stream.linkClosed();
    play(512, 0);
    now += 4000;
    stream.linkOpened();
    start();
    now += 200;
    send(kHalfASecond);
    play(512, 0);
    now += 10000;
    const std::string report = takeFrames().back().payload;
    EXPECT_NE(report.find(R"("dropouts":1,"silentMs":4000)"), std::string::npos) << report;
}

TEST_F(BridgeSoundStream, RequestThatCouldNotBeSentIsNotMadeUpForLater) {
    stream.linkClosed();
    stream.start(R"({"type":"tone"})", now);
    EXPECT_FALSE(stream.isPlaying());
    stream.linkOpened();
    EXPECT_TRUE(takeFrames().empty());

    stream.start(R"({"type":"tone"})", now);
    stream.linkClosed();
    stream.linkOpened();
    EXPECT_TRUE(takeFrames().empty());
}

// --- Sound that stays away ---

class SoundStaysAway : public BridgeSoundStream {
protected:
    // The output asks every 50 ms, as long as it is not told that the sound
    // stays away. Returns after how many milliseconds it was, or limitMs.
    std::uint32_t staysAwayAfter(std::uint32_t limitMs = 60000) {
        for (std::uint32_t waited = 0; waited < limitMs; waited += 50) {
            play(2205);
            if (stream.soundStaysAway(now)) return waited;
            now += 50;
        }
        return limitMs;
    }
};

TEST_F(SoundStaysAway, StreamThatNeverSoundsIsReportedTenSecondsAfterItsStartWasAccepted) {
    start();
    EXPECT_EQ(staysAwayAfter(30000), 30000u);  // Spotify has not answered yet

    stream.expectSound(now);

    EXPECT_EQ(staysAwayAfter(), 10000u);
}

TEST_F(SoundStaysAway, SoundThatRunsOutIsReportedTenSecondsAfterTheLastWasHeard) {
    start();
    stream.expectSound(now);
    send(kTwoSeconds);

    EXPECT_NEAR(staysAwayAfter(), 12000u, 100u);
}

TEST_F(SoundStaysAway, ItIsTheSameAfterALostLinkAndWhenTheBridgeCannotGoOn) {
    for (const bool link : {true, false}) {
        start();
        stream.expectSound(now);
        send(kTwoSeconds);
        link ? stream.linkClosed() : stream.lost(current, false);

        EXPECT_NEAR(staysAwayAfter(), 12000u, 100u);
        stream.linkOpened();
    }
}

TEST_F(SoundStaysAway, GapOfNineSecondsGoesOnByItself) {
    start();
    stream.expectSound(now);
    send(kTwoSeconds);
    EXPECT_EQ(staysAwayAfter(11000), 11000u);

    takeFrames();  // there is room for more
    send(kTwoSeconds);

    EXPECT_NEAR(staysAwayAfter(), 12000u, 100u);
}

TEST_F(SoundStaysAway, PauseIsNoInterruptionAndResumingCountsAnew) {
    start();
    stream.expectSound(now);
    send(kTwoSeconds);
    staysAwayAfter(9000);
    EXPECT_TRUE(stream.pause(now));
    EXPECT_EQ(staysAwayAfter(), 60000u);

    stream.resume();

    EXPECT_NEAR(staysAwayAfter(), 10000u, 100u);
}

TEST_F(SoundStaysAway, StreamThatHasRunOutWithoutItsLinkCanStillBePaused) {
    start();
    stream.expectSound(now);
    send(kTwoSeconds);
    stream.linkClosed();
    staysAwayAfter(5000);

    EXPECT_TRUE(stream.pause(now));

    EXPECT_EQ(staysAwayAfter(), 60000u);
}

TEST_F(SoundStaysAway, NeitherTheEndNorAStoppedStreamIsAnInterruption) {
    start();
    stream.expectSound(now);
    send(kTwoSeconds);
    EXPECT_TRUE(end());
    EXPECT_EQ(staysAwayAfter(), 60000u);
    EXPECT_FALSE(stream.pause(now));

    start();
    stream.expectSound(now);
    stream.stop(now);
    EXPECT_EQ(staysAwayAfter(), 60000u);
}

TEST_F(SoundStaysAway, SkipThatNeverSoundsIsReportedTenSecondsAfterThePress) {
    for (const bool lost : {false, true}) {
        start();
        stream.expectSound(now);
        send(kTwoSeconds);
        staysAwayAfter(1500);
        ASSERT_TRUE(stream.skip("next", now));
        ++current;
        EXPECT_TRUE(track(3));
        if (lost) stream.lost(current, false);

        EXPECT_NEAR(staysAwayAfter(), 10000u, 100u);
        EXPECT_EQ(stream.nextHeard()->track.index, 3u);
        EXPECT_EQ(stream.heardTrack()->index, 3u);
    }
}

TEST_F(SoundStaysAway, TakeoverIsNoInterruption) {
    start();
    stream.expectSound(now);
    send(kTwoSeconds);
    stream.lost(current, true);
    EXPECT_EQ(staysAwayAfter(), 60000u);
}

TEST_F(SoundStaysAway, TrackWhoseSoundStaysAwayCountsAsReached) {
    // The bridge has moved the place back to where the silence began, or the
    // next Track never sounds: that is where to start again.
    start();
    stream.expectSound(now);
    EXPECT_TRUE(track(1, 5000));
    send(kTwoSeconds);
    EXPECT_TRUE(track(2, 0));
    staysAwayAfter(3000);
    EXPECT_EQ(stream.nextHeard()->track.index, 1u);
    EXPECT_FALSE(stream.nextHeard().has_value());

    staysAwayAfter();

    const auto reached = stream.nextHeard();
    ASSERT_TRUE(reached.has_value());
    EXPECT_EQ(reached->track.index, 2u);
}

TEST_F(SoundStaysAway, PausedStreamCanResumeUnlessTheRestCannotCome) {
    EXPECT_FALSE(stream.canResume());
    for (const bool link : {true, false}) {
        start();
        send(kTwoSeconds);
        stream.pause(now);
        EXPECT_TRUE(stream.canResume());
        link ? stream.linkClosed() : stream.lost(current, false);
        EXPECT_FALSE(stream.canResume());
        stream.linkOpened();
    }

    start();
    send(kTwoSeconds);
    EXPECT_TRUE(end());  // all of it is here
    stream.pause(now);
    stream.linkClosed();
    EXPECT_TRUE(stream.canResume());
}

}  // namespace
}  // namespace sanja
