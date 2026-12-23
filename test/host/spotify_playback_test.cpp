// A Card plays a Spotify Context on the box itself: the box makes sure its
// Spotify Connect receiver (cspot) is registered and starts the Context on
// it through the Spotify Web API, from the Card's Position.

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "box_core/box_core.hpp"
#include "fake_audio_output.hpp"
#include "fake_bridge.hpp"
#include "fake_playback.hpp"
#include "fake_spotify.hpp"
#include "fakes.hpp"

namespace sanja {
namespace {

using namespace fakes;
using Commands = std::vector<std::string>;

constexpr const char* kPlaylist = "spotify:playlist:37i9dQZF1DX0XUsuxWHRQd";
const CardUid kSpotifyUid{0x04, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56};
constexpr std::uint32_t kStartingUpMs = 60 * 1000;  // so long a Card waits for Spotify after power-on
const CardUid kBoboUid{0x04, 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0x80};

class FakePower : public Power {
public:
    void powerOff() override { ++powerOffs; }
    int powerOffs = 0;
};

class SpotifyPlayback : public ::testing::Test {
protected:
    FakeLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;
    FakeNetwork network;
    FakeCrypto crypto;
    FakeSpotifyAccounts accounts;
    FakeSpotifyReceiver receiver;
    FakeSpotifyWebApi webApi;
    FakePower power;
    FakeBridge fakeBridge;
    BridgePort* bridge = nullptr;  // a box built without it
    std::unique_ptr<BoxCore> core;

    void SetUp() override {
        sd.folders["/bobo"] = {SdEntry{"01.mp3", false}, SdEntry{"02.mp3", false}};
        storage.networks = {WifiNetwork{"Zuhause", "geheim123"}};
        storage.spotify = SpotifyConnection{"0123456789abcdef0123456789abcdef", "refresh-abc"};
        powerOn();
        handle(NetworkConnected{});
    }

    void powerOn() {
        BoxCore::Ports ports{led, clock, sd, player, audio, storage, network, crypto, &power,
                             SpotifyPorts{accounts, receiver, webApi}, bridge};
        core = std::make_unique<BoxCore>(ports, std::vector<Card>{Card{kSpotifyUid, "Lieder", SpotifyContext{kPlaylist}},
                                                                  Card{kBoboUid, "Bobo", SdFolder{"/bobo"}}});
        core->handle(Booted{});
    }

    void handle(const Event& event) { core->handle(event); }
    void press(Button button) {
        handle(ButtonPressed{button});
        handle(ButtonReleased{button});
    }
};

TEST_F(SpotifyPlayback, PlacingTheCardStartsItsContextOnTheBoxFromTheBeginning) {
    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(webApi.starts, (Commands{std::string("start ") + kPlaylist + " #0 @0"}));
    EXPECT_EQ(led.current(), LedPattern::KnownCard);
}

TEST_F(SpotifyPlayback, AnUnregisteredReceiverIsRegisteredBeforeTheContextStarts) {
    receiver.registered = false;

    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(receiver.commands, (Commands{"register"}));
    EXPECT_EQ(webApi.starts.size(), 1u);
}

TEST_F(SpotifyPlayback, WithoutWifiTheCardFlashesRedAndNothingStarts) {
    clock.now += kStartingUpMs;
    handle(NetworkDisconnected{});

    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(led.current(), LedPattern::CannotPlay);
    EXPECT_TRUE(webApi.starts.empty());
}

TEST_F(SpotifyPlayback, WithoutWifiSdCardsStillPlay) {
    handle(NetworkDisconnected{});
    handle(CardPlaced{kSpotifyUid});
    handle(CardRemoved{});

    handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01.mp3"}));
}

TEST_F(SpotifyPlayback, WithoutTheChildsSpotifyAccountTheCardFlashesRed) {
    core->disconnectSpotify();

    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(led.current(), LedPattern::CannotPlay);
    EXPECT_TRUE(webApi.starts.empty());
}

TEST_F(SpotifyPlayback, WhileTheReceiverIsNotReadyTheCardFlashesRedAtOnceAndNothingStarts) {
    clock.now += kStartingUpMs;
    receiver.ready = false;

    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(led.current(), LedPattern::CannotPlay);
    EXPECT_TRUE(webApi.starts.empty());
    EXPECT_TRUE(receiver.commands.empty());
}

TEST_F(SpotifyPlayback, WhenSpotifyCannotStartTheContextTheCardFlashesRed) {
    handle(CardPlaced{kSpotifyUid});

    handle(SpotifyStartFailed{webApi.lastPlayId});

    EXPECT_EQ(led.current(), LedPattern::CannotPlay);
    clock.now += 1000;
    handle(TimeTick{});
    EXPECT_EQ(led.current(), LedPattern::Idle);
}

TEST_F(SpotifyPlayback, AfterAFailedStartTheReceiverPlaysNothingAnyMore) {
    // Spotify may have got the request although its answer never came.
    handle(CardPlaced{kSpotifyUid});

    handle(SpotifyStartFailed{webApi.lastPlayId});

    EXPECT_EQ(receiver.commands, (Commands{"stop"}));
}

TEST_F(SpotifyPlayback, AContextThatEndsBeforeSpotifysAnswerHasEnded) {
    // Its Position was just before the end of the last Track.
    storage.positions[FakeStorage::key(kSpotifyUid)] = Position{11, 179900};
    handle(CardPlaced{kSpotifyUid});

    handle(SpotifyContextEnded{});
    handle(SpotifyStarted{webApi.lastPlayId});

    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Stopped);
    handle(CardRemoved{});
    handle(CardPlaced{kSpotifyUid});
    EXPECT_EQ(webApi.starts.back(), std::string("start ") + kPlaylist + " #0 @0");
}

TEST_F(SpotifyPlayback, AnEndBeforeAnswerCountsForThatStartOnly) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyContextEnded{});
    handle(SpotifyStartFailed{webApi.lastPlayId});
    handle(CardRemoved{});

    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});

    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Playing);
}

TEST_F(SpotifyPlayback, RemovingTheCardPausesAndKeepsThePosition) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(SpotifyTrackPlaying{2, 42000, 180000});

    handle(CardRemoved{});

    EXPECT_EQ(receiver.commands, (Commands{"pause"}));
    EXPECT_EQ(storage.positions[FakeStorage::key(kSpotifyUid)], (Position{2, 42000}));
}

TEST_F(SpotifyPlayback, PlacingThePausedCardAgainResumes) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(CardRemoved{});

    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(receiver.commands, (Commands{"pause", "resume"}));
    EXPECT_EQ(webApi.starts.size(), 1u);
}

TEST_F(SpotifyPlayback, AfterAPowerCycleTheContextStartsAtThePosition) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(SpotifyTrackPlaying{2, 42000, 180000});
    handle(CardRemoved{});

    core.reset();
    webApi.starts.clear();
    powerOn();
    handle(NetworkConnected{});
    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(webApi.starts, (Commands{std::string("start ") + kPlaylist + " #2 @42000"}));
}

TEST_F(SpotifyPlayback, ThePositionIsSavedNowAndThenWhilePlaying) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});

    handle(SpotifyTrackPlaying{1, 0, 200000});
    handle(SpotifyTrackPlaying{1, 31000, 200000});

    EXPECT_EQ(storage.positions[FakeStorage::key(kSpotifyUid)], (Position{1, 31000}));
}

TEST_F(SpotifyPlayback, TheButtonsControlTheReceiver) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(SpotifyTrackPlaying{1, 10000, 200000});

    press(Button::PlayPause);
    press(Button::PlayPause);
    press(Button::Next);
    handle(SpotifyTrackPlaying{2, 1000, 200000});
    press(Button::Prev);
    handle(SpotifyTrackPlaying{1, 1000, 200000});
    handle(SpotifyTrackPlaying{1, 5000, 200000});
    press(Button::Prev);

    EXPECT_EQ(receiver.commands, (Commands{"pause", "resume", "next", "previous", "restart"}));
}

TEST_F(SpotifyPlayback, TheRingShowsTheProgressOfTheSpotifyTrack) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    clock.now += 1000;
    handle(TimeTick{});

    handle(SpotifyTrackPlaying{0, 50000, 200000});

    EXPECT_EQ(led.current(), LedPattern::Progress);
}

TEST_F(SpotifyPlayback, WhenTheContextEndsTheCardStartsFromTheBeginningNextTime) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(SpotifyTrackPlaying{4, 1000, 200000});

    handle(SpotifyContextEnded{});
    handle(CardRemoved{});
    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(webApi.starts.back(), std::string("start ") + kPlaylist + " #0 @0");
}

TEST_F(SpotifyPlayback, ACardRemovedWhileTheContextStartsIsPausedOnceItPlays) {
    handle(CardPlaced{kSpotifyUid});
    handle(CardRemoved{});

    handle(SpotifyStarted{webApi.lastPlayId});

    EXPECT_EQ(receiver.commands, (Commands{"pause"}));
}

TEST_F(SpotifyPlayback, AnSdCardPlacedAfterASpotifyCardStopsTheReceiver) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(SpotifyTrackPlaying{2, 42000, 180000});
    handle(CardRemoved{});

    handle(CardPlaced{kBoboUid});

    EXPECT_EQ(receiver.commands, (Commands{"pause", "stop"}));
    EXPECT_EQ(player.commands, (Commands{"play /bobo/01.mp3"}));
}

TEST_F(SpotifyPlayback, ASpotifyCardPlacedAfterAnSdCardStopsThePlayer) {
    handle(CardPlaced{kBoboUid});
    handle(CardRemoved{});

    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01.mp3", "pause", "stop"}));
    EXPECT_EQ(webApi.starts.size(), 1u);
}

TEST_F(SpotifyPlayback, AStartThatAnswersAfterAnotherCardWasPlacedDoesNotPlay) {
    handle(CardPlaced{kSpotifyUid});
    const std::uint32_t staleStart = webApi.lastPlayId;
    handle(CardRemoved{});
    handle(CardPlaced{kBoboUid});

    handle(SpotifyStarted{staleStart});

    EXPECT_EQ(receiver.commands.back(), "stop");
    EXPECT_EQ(player.commands, (Commands{"play /bobo/01.mp3"}));
}

TEST_F(SpotifyPlayback, PoweringOffKeepsThePositionAndStopsTheReceiver) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(SpotifyTrackPlaying{3, 7000, 180000});

    handle(EncoderPressed{});
    clock.now += 2000;
    handle(TimeTick{});

    EXPECT_EQ(power.powerOffs, 1);
    EXPECT_EQ(receiver.commands, (Commands{"stop"}));
    EXPECT_EQ(storage.positions[FakeStorage::key(kSpotifyUid)], (Position{3, 7000}));
}

TEST_F(SpotifyPlayback, AParentAssignsAPlaylistAlbumOrShowWithItsName) {
    const CardUid uid{0xDE, 0xAD, 0xBE, 0xEF};

    EXPECT_EQ(core->saveCard(Card{uid, "Album", SpotifyContext{"spotify:album:4aawyAB9vmqN3uQ7FjRGTy", "Lieder"}}),
              CardChange::Created);
    EXPECT_EQ(core->saveCard(Card{uid, "Show", SpotifyContext{"spotify:show:5CfCWKI5pZ28U0uOzXkDHe"}}),
              CardChange::Updated);

    const CardStatus saved = core->cards().back();
    EXPECT_EQ(std::get<SpotifyContext>(saved.card.content).uri, "spotify:show:5CfCWKI5pZ28U0uOzXkDHe");
    EXPECT_FALSE(saved.contentMissing);
}

TEST_F(SpotifyPlayback, OnlyPlaylistAlbumAndShowUrisCanBeAssigned) {
    const CardUid uid{0xDE, 0xAD, 0xBE, 0xEF};
    for (const char* uri : {"spotify:track:4aawyAB9vmqN3uQ7FjRGTy", "spotify:audiobook:4aawyAB9vmqN3uQ7FjRGTy",
                            "spotify:album:4aawyAB9", "spotify:album:4aawyAB9vmqN3uQ7FjRGT!",
                            "https://open.spotify.com/album/4aawyAB9vmqN3uQ7FjRGTy", ""}) {
        EXPECT_EQ(core->saveCard(Card{uid, "X", SpotifyContext{uri}}), CardChange::Invalid) << uri;
    }
    EXPECT_EQ(core->saveCard(Card{uid, "X", SpotifyContext{kPlaylist, std::string(129, 'n')}}), CardChange::Invalid);
}

TEST_F(SpotifyPlayback, RenamingTheContextKeepsThePosition) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(SpotifyTrackPlaying{2, 42000, 180000});
    handle(CardRemoved{});

    core->saveCard(Card{kSpotifyUid, "Lieder", SpotifyContext{kPlaylist, "Kinderlieder"}});

    EXPECT_EQ(storage.positions[FakeStorage::key(kSpotifyUid)], (Position{2, 42000}));
}

TEST_F(SpotifyPlayback, NowPlayingShowsTheCardAndTheTrackNumberOfTheContext) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(SpotifyTrackPlaying{2, 42000, 180000});

    const NowPlaying now = core->nowPlaying();

    EXPECT_EQ(now.state, NowPlaying::State::Playing);
    EXPECT_EQ(now.cardName, "Lieder");
    EXPECT_EQ(now.trackNumber, 3u);
    EXPECT_EQ(now.trackCount, 0u);  // unknown for a Spotify Context
    EXPECT_EQ(now.time.elapsedMs, 42000u);
}

TEST_F(SpotifyPlayback, WhenAnotherDeviceTakesOverTheBoxPausesAndKeepsThePosition) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(SpotifyTrackPlaying{2, 42000, 180000});

    handle(SpotifyTakenOver{});

    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Paused);
    EXPECT_EQ(storage.positions[FakeStorage::key(kSpotifyUid)], (Position{2, 42000}));
    EXPECT_TRUE(receiver.commands.empty());  // the receiver has let go already
}

TEST_F(SpotifyPlayback, WhileTakenOverTheButtonsLeaveTheOtherDeviceAlone) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(SpotifyTrackPlaying{2, 42000, 180000});
    handle(SpotifyTakenOver{});

    press(Button::PlayPause);
    press(Button::Next);
    press(Button::Prev);

    EXPECT_TRUE(receiver.commands.empty());
    EXPECT_EQ(webApi.starts.size(), 1u);
    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Paused);
    EXPECT_EQ(storage.positions[FakeStorage::key(kSpotifyUid)], (Position{2, 42000}));
}

TEST_F(SpotifyPlayback, AfterATakeoverLateReportsOfTheReceiverDoNotMoveThePosition) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(SpotifyTrackPlaying{2, 42000, 180000});
    handle(SpotifyTakenOver{});

    handle(SpotifyTrackPlaying{5, 1000, 180000});
    handle(SpotifyContextEnded{});
    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(webApi.starts.back(), std::string("start ") + kPlaylist + " #2 @42000");
}

TEST_F(SpotifyPlayback, ATakeoverWhilePausedShowsTheHintAndPlayLeavesItAlone) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(SpotifyTrackPlaying{2, 42000, 180000});
    press(Button::PlayPause);
    receiver.commands.clear();
    clock.now += 1000;  // the Card's flash is over
    handle(TimeTick{});

    handle(SpotifyTakenOver{webApi.lastPlayId});
    press(Button::PlayPause);

    EXPECT_EQ(led.current(), LedPattern::TakenOver);
    EXPECT_TRUE(receiver.commands.empty());
    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Paused);
    handle(CardRemoved{});
    handle(CardPlaced{kSpotifyUid});
    EXPECT_EQ(webApi.starts.back(), std::string("start ") + kPlaylist + " #2 @42000");
}

TEST_F(SpotifyPlayback, ATakeoverThatOvertakesTheAnswerToTheStartCounts) {
    storage.positions[FakeStorage::key(kSpotifyUid)] = Position{2, 42000};
    handle(CardPlaced{kSpotifyUid});

    handle(SpotifyTakenOver{webApi.lastPlayId});
    handle(SpotifyStarted{webApi.lastPlayId});
    clock.now += 1000;  // the Card's flash is over
    handle(TimeTick{});

    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Paused);
    EXPECT_EQ(led.current(), LedPattern::TakenOver);
    EXPECT_EQ(storage.positions[FakeStorage::key(kSpotifyUid)], (Position{2, 42000}));

    handle(CardPlaced{kSpotifyUid});  // the next start is free of it
    handle(SpotifyStarted{webApi.lastPlayId});
    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Playing);
}

TEST_F(SpotifyPlayback, ATakeoverOfAnEarlierStartDoesNotHitTheNext) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    const std::uint32_t earlier = webApi.lastPlayId;
    handle(CardPlaced{kBoboUid});
    handle(CardPlaced{kSpotifyUid});

    handle(SpotifyTakenOver{earlier});
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(SpotifyTakenOver{earlier});

    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Playing);
}

TEST_F(SpotifyPlayback, ATakeoverWhileAnSdFolderPlaysChangesNothing) {
    handle(CardPlaced{kBoboUid});

    handle(SpotifyTakenOver{});

    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Playing);
    EXPECT_EQ(player.commands, (Commands{"play /bobo/01.mp3"}));
}

TEST_F(SpotifyPlayback, TheRingShowsAHintUntilTheCardTakesPlaybackBack) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    clock.now += 1000;
    handle(TimeTick{});

    handle(SpotifyTakenOver{});
    EXPECT_EQ(led.current(), LedPattern::TakenOver);
    handle(CardRemoved{});
    EXPECT_EQ(led.current(), LedPattern::TakenOver);

    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    clock.now += 1000;
    handle(TimeTick{});
    EXPECT_EQ(led.current(), LedPattern::Progress);
}

TEST_F(SpotifyPlayback, PlacingTheCardAgainAfterATakeoverStartsTheContextOnTheBoxAtThePosition) {
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(SpotifyTrackPlaying{2, 42000, 180000});
    handle(SpotifyTakenOver{});
    handle(CardRemoved{});

    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(webApi.starts.back(), std::string("start ") + kPlaylist + " #2 @42000");
    EXPECT_EQ(webApi.starts.size(), 2u);
    EXPECT_TRUE(receiver.commands.empty());
    handle(SpotifyStarted{webApi.lastPlayId});
    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Playing);
}

// The sound stayed away for 10 s: the receiver reports it, whatever the cause.
class SpotifyInterruption : public SpotifyPlayback {
protected:
    void SetUp() override {
        SpotifyPlayback::SetUp();
        handle(CardPlaced{kSpotifyUid});
        handle(SpotifyStarted{webApi.lastPlayId});
        handle(SpotifyTrackPlaying{2, 42000, 180000});
        clock.now += 1000;  // the green flash is over
        handle(TimeTick{});
    }
    void expectPausedAtThePosition() {
        EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Paused);
        EXPECT_EQ(core->nowPlaying().time.elapsedMs, 42000u);
        EXPECT_EQ(storage.positions[FakeStorage::key(kSpotifyUid)], (Position{2, 42000}));
    }
    const std::string kStartAtThePosition = std::string("start ") + kPlaylist + " #2 @42000";
};

TEST_F(SpotifyInterruption, WhenTheSoundStaysAwayTheBoxPausesKeepsThePositionAndFlashesRed) {
    handle(SpotifySoundStayedAway{});

    expectPausedAtThePosition();
    EXPECT_EQ(led.current(), LedPattern::CannotPlay);
    clock.now += 1000;
    handle(TimeTick{});
    EXPECT_EQ(led.current(), LedPattern::Progress);
    EXPECT_EQ(receiver.commands, (Commands{"stop"}));  // nothing may start by itself later
    EXPECT_EQ(webApi.starts.size(), 1u);
}

TEST_F(SpotifyInterruption, PlayThenStartsTheContextAtThePosition) {
    handle(SpotifySoundStayedAway{});

    press(Button::PlayPause);

    EXPECT_EQ(webApi.starts.back(), kStartAtThePosition);
    EXPECT_EQ(webApi.starts.size(), 2u);
    EXPECT_EQ(receiver.commands, (Commands{"stop"}));
    handle(SpotifyStarted{webApi.lastPlayId});
    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Playing);
}

TEST_F(SpotifyInterruption, PlacingTheCardAgainDoesTheSame) {
    handle(SpotifySoundStayedAway{});
    handle(CardRemoved{});

    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(webApi.starts.back(), kStartAtThePosition);
    EXPECT_EQ(webApi.starts.size(), 2u);
}

TEST_F(SpotifyInterruption, WhenPlayFailsTheBoxFlashesRedStaysPausedAndPlayCanBeTriedAgain) {
    handle(SpotifySoundStayedAway{});
    clock.now += 1000;
    handle(TimeTick{});

    for (std::size_t attempt = 2; attempt <= 4; ++attempt) {
        press(Button::PlayPause);
        ASSERT_EQ(webApi.starts.size(), attempt);
        EXPECT_EQ(webApi.starts.back(), kStartAtThePosition);
        handle(SpotifyStartFailed{webApi.lastPlayId});

        EXPECT_EQ(led.current(), LedPattern::CannotPlay);
        expectPausedAtThePosition();
        clock.now += 1000;
        handle(TimeTick{});
    }
    press(Button::PlayPause);
    handle(SpotifyStarted{webApi.lastPlayId});
    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Playing);
}

TEST_F(SpotifyInterruption, WhileTheReceiverIsNotReadyPlayFlashesRedAtOnceAndKeepsThePosition) {
    handle(SpotifySoundStayedAway{});
    clock.now += 1000;
    handle(TimeTick{});
    receiver.ready = false;

    press(Button::PlayPause);

    EXPECT_EQ(led.current(), LedPattern::CannotPlay);
    EXPECT_EQ(webApi.starts.size(), 1u);
    expectPausedAtThePosition();
}

TEST_F(SpotifyInterruption, OnlyPlayOrTheCardStartsItAgainNotNextOrPrev) {
    handle(SpotifySoundStayedAway{});
    receiver.commands.clear();

    press(Button::Next);
    press(Button::Prev);

    EXPECT_EQ(webApi.starts.size(), 1u);
    EXPECT_TRUE(receiver.commands.empty());
    expectPausedAtThePosition();
    press(Button::PlayPause);
    EXPECT_EQ(webApi.starts.back(), kStartAtThePosition);
}

TEST_F(SpotifyInterruption, NextAndPrevDoNothingEitherIfTheContextWasLostWhilePaused) {
    press(Button::PlayPause);
    receiver.resumable = false;

    press(Button::Next);
    press(Button::Prev);

    EXPECT_EQ(receiver.commands, (Commands{"pause"}));
    expectPausedAtThePosition();
}

TEST_F(SpotifyInterruption, AContextLostWhilePausedStartsAtThePositionWithPlayOrTheCard) {
    press(Button::PlayPause);
    receiver.resumable = false;

    press(Button::PlayPause);

    EXPECT_EQ(webApi.starts.back(), kStartAtThePosition);
    EXPECT_EQ(receiver.commands, (Commands{"pause"}));
    handle(SpotifyStarted{webApi.lastPlayId});
    handle(CardRemoved{});
    handle(CardPlaced{kSpotifyUid});
    EXPECT_EQ(webApi.starts.size(), 3u);
    EXPECT_EQ(receiver.commands, (Commands{"pause", "pause"}));
}

TEST_F(SpotifyInterruption, ACardRemovedWhileItStartsAgainIsPausedOnceItPlaysAndThenResumes) {
    handle(SpotifySoundStayedAway{});
    handle(CardPlaced{kSpotifyUid});
    handle(CardRemoved{});

    handle(SpotifyStarted{webApi.lastPlayId});
    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(receiver.commands, (Commands{"stop", "pause", "resume"}));
    EXPECT_EQ(webApi.starts.size(), 2u);
}

TEST_F(SpotifyInterruption, ATakeoverWhileItStartsAgainIsATakeover) {
    handle(SpotifySoundStayedAway{});
    press(Button::PlayPause);
    handle(SpotifyTakenOver{webApi.lastPlayId});
    handle(SpotifyStarted{webApi.lastPlayId});

    press(Button::PlayPause);

    EXPECT_EQ(webApi.starts.size(), 2u);  // only the Card takes it back
    handle(CardRemoved{});
    handle(CardPlaced{kSpotifyUid});
    EXPECT_EQ(webApi.starts.back(), kStartAtThePosition);
}

TEST_F(SpotifyInterruption, LateReportsOfTheReceiverChangeNothing) {
    handle(SpotifySoundStayedAway{});
    clock.now += 1000;
    handle(TimeTick{});

    handle(SpotifySoundStayedAway{});

    EXPECT_EQ(led.current(), LedPattern::Progress);  // no second flash
    EXPECT_EQ(receiver.commands, (Commands{"stop"}));
    expectPausedAtThePosition();
}

TEST_F(SpotifyInterruption, APausedContextIsNotInterrupted) {
    press(Button::PlayPause);

    handle(SpotifySoundStayedAway{});

    EXPECT_NE(led.current(), LedPattern::CannotPlay);
    press(Button::PlayPause);
    EXPECT_EQ(receiver.commands, (Commands{"pause", "resume"}));
}

TEST_F(SpotifyInterruption, WaitingForSpotifysAnswerIsNoInterruption) {
    handle(CardRemoved{});
    receiver.resumable = false;
    handle(CardPlaced{kSpotifyUid});
    receiver.commands.clear();

    handle(SpotifySoundStayedAway{});
    handle(SpotifyStarted{webApi.lastPlayId});

    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Playing);
    EXPECT_TRUE(receiver.commands.empty());
}

TEST_F(SpotifyInterruption, AStartThatNeverSoundsKeepsThePositionItWasToStartAt) {
    handle(CardPlaced{kBoboUid});
    handle(CardPlaced{kSpotifyUid});
    handle(SpotifyStarted{webApi.lastPlayId});

    handle(SpotifySoundStayedAway{});

    expectPausedAtThePosition();
    press(Button::PlayPause);
    EXPECT_EQ(webApi.starts.back(), kStartAtThePosition);
}

TEST_F(SpotifyInterruption, AnotherCardPlaysAsUsualAfterIt) {
    handle(SpotifySoundStayedAway{});

    handle(CardPlaced{kBoboUid});
    handle(SpotifySoundStayedAway{});

    EXPECT_EQ(core->nowPlaying().state, NowPlaying::State::Playing);
    press(Button::PlayPause);
    press(Button::PlayPause);
    EXPECT_EQ(player.commands, (Commands{"play /bobo/01.mp3", "pause", "resume"}));
}

// Just switched on: Wi-Fi and the Spotify Bridge take a few seconds. A Card
// placed meanwhile is held and starts by itself.
class SpotifyStartingUp : public SpotifyPlayback {
protected:
    void SetUp() override {
        SpotifyPlayback::SetUp();
        receiver.ready = false;
        clock.now = 5000;
        powerOn();
    }
    void pass(std::uint32_t ms) {
        clock.now += ms;
        handle(TimeTick{});
    }
    void becomeReady() {
        handle(NetworkConnected{});
        receiver.ready = true;
        handle(TimeTick{});
    }
    const std::string kStart = std::string("start ") + kPlaylist + " #0 @0";
};

TEST_F(SpotifyStartingUp, TheCardFlashesGreenAndTheRingShowsThatItWaits) {
    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(led.current(), LedPattern::KnownCard);
    pass(1000);
    EXPECT_EQ(led.current(), LedPattern::Waiting);
    pass(10000);
    EXPECT_EQ(led.current(), LedPattern::Waiting);
    EXPECT_TRUE(webApi.starts.empty());
}

TEST_F(SpotifyStartingUp, TheContextStartsOnceWhenSpotifyIsReady) {
    handle(CardPlaced{kSpotifyUid});
    handle(NetworkConnected{});
    pass(2000);
    EXPECT_TRUE(webApi.starts.empty()) << "the receiver is not ready yet";

    becomeReady();
    pass(1000);

    EXPECT_EQ(webApi.starts, (Commands{kStart}));
    EXPECT_EQ(led.current(), LedPattern::Progress);
}

TEST_F(SpotifyStartingUp, AMinuteAfterPowerOnItGivesUpAndFlashesRed) {
    pass(20000);
    handle(CardPlaced{kSpotifyUid});
    pass(39999);
    EXPECT_EQ(led.current(), LedPattern::Waiting);

    pass(1);

    EXPECT_EQ(led.current(), LedPattern::CannotPlay);
    pass(1000);
    EXPECT_EQ(led.current(), LedPattern::Idle);
    becomeReady();
    EXPECT_TRUE(webApi.starts.empty());
}

TEST_F(SpotifyStartingUp, ACardTakenOffAgainDoesNotStart) {
    handle(CardPlaced{kSpotifyUid});
    handle(CardRemoved{});
    pass(1000);
    EXPECT_EQ(led.current(), LedPattern::Idle);

    becomeReady();

    EXPECT_TRUE(webApi.starts.empty());
}

TEST_F(SpotifyStartingUp, IfTakingTheCardOffDoesNotPauseItStillStarts) {
    Settings settings = core->settings();
    settings.playback.pauseOnCardRemoved = false;
    ASSERT_EQ(core->updateSettings(settings), UpdateSettingsOutcome::Ok);
    handle(CardPlaced{kSpotifyUid});
    handle(CardRemoved{});

    becomeReady();

    EXPECT_EQ(webApi.starts, (Commands{kStart}));
}

TEST_F(SpotifyStartingUp, AnotherCardTakesItsPlace) {
    handle(CardPlaced{kSpotifyUid});
    handle(CardPlaced{kBoboUid});

    becomeReady();

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01.mp3"}));
    EXPECT_TRUE(webApi.starts.empty());
}

TEST_F(SpotifyStartingUp, ACardDeletedMeanwhileDoesNotStart) {
    handle(CardPlaced{kSpotifyUid});
    ASSERT_TRUE(core->deleteCard(kSpotifyUid));
    pass(1000);
    EXPECT_EQ(led.current(), LedPattern::Idle);

    becomeReady();

    EXPECT_TRUE(webApi.starts.empty());
}

TEST_F(SpotifyStartingUp, WithoutASavedNetworkThereIsNothingToWaitFor) {
    storage.networks.clear();
    powerOn();

    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(led.current(), LedPattern::CannotPlay);
}

TEST_F(SpotifyStartingUp, WithoutTheChildsSpotifyAccountThereIsNothingToWaitFor) {
    core->disconnectSpotify();

    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(led.current(), LedPattern::CannotPlay);
}

TEST_F(SpotifyStartingUp, ABoxThatIsNotPairedWithTheBridgeDoesNotWait) {
    bridge = &fakeBridge;
    powerOn();

    handle(CardPlaced{kSpotifyUid});

    EXPECT_EQ(led.current(), LedPattern::CannotPlay);
}

TEST_F(SpotifyStartingUp, ItWaitsForAPairedBridgeUntilTheBridgeRefuses) {
    bridge = &fakeBridge;
    storage.bridgeCode = "ABCDEFGH2345";
    powerOn();
    handle(CardPlaced{kSpotifyUid});
    pass(1000);
    EXPECT_EQ(led.current(), LedPattern::Waiting);

    fakeBridge.connection = BridgeConnection::WrongCode;
    pass(1000);

    EXPECT_EQ(led.current(), LedPattern::CannotPlay);
}

}  // namespace
}  // namespace sanja
