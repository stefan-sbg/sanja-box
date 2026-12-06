#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "box_core/box_core.hpp"
#include "fake_playback.hpp"

namespace sanja {
namespace {

class NullLed : public LedPort {
public:
    void show(LedPattern) override {}
};

class FakeClock : public Clock {
public:
    std::uint32_t nowMs() const override { return now; }
    std::uint32_t now = 0;
};

using Commands = std::vector<std::string>;

SdEntry file(const std::string& name) { return SdEntry{name, false}; }
SdEntry folder(const std::string& name) { return SdEntry{name, true}; }

const CardUid kBoboUid{0x04, 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0x80};
const CardUid kPippiUid{0x04, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66};

class SdPlayback : public ::testing::Test {
protected:
    NullLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    BoxCore core{BoxCore::Ports{led, clock, sd, player},
                 {Card{kBoboUid, "Bobo Siebenschläfer", SdFolder{"/bobo"}},
                  Card{kPippiUid, "Pippi", SdFolder{"/pippi"}}}};

    void SetUp() override {
        sd.folders["/bobo"] = {file("01 Bobo wacht auf.mp3"), file("02 Bobo im Zoo.mp3")};
        sd.folders["/pippi"] = {file("Pippi 1.mp3")};
        core.handle(Booted{});
    }

    void trackEnds() { core.handle(TrackEnded{player.lastPlayId}); }
};

TEST_F(SdPlayback, PlacingAKnownCardPlaysTheFirstTrackOfItsFolder) {
    core.handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 Bobo wacht auf.mp3"}));
}

TEST_F(SdPlayback, TracksPlayInFileNameOrderNotInDirectoryOrder) {
    sd.folders["/bobo"] = {file("03 c.mp3"), file("01 a.mp3"), file("02 b.mp3")};
    core.handle(CardPlaced{kBoboUid});

    trackEnds();
    trackEnds();

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 a.mp3", "play /bobo/02 b.mp3", "play /bobo/03 c.mp3"}));
}

TEST_F(SdPlayback, OnlyMp3FilesPlaySubfoldersAndOtherFilesAreIgnored) {
    sd.folders["/bobo"] = {
        folder("00 Bonus"),  file("00 cover.jpg"), file("._01 a.mp3"), file(".hidden.mp3"),
        file("01 a.MP3"),    file("02 b.mp3"),     file("notes.txt"),  folder("zz.mp3"),
    };
    core.handle(CardPlaced{kBoboUid});

    trackEnds();
    trackEnds();

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 a.MP3", "play /bobo/02 b.mp3"}));
}

}  // namespace
}  // namespace sanja
