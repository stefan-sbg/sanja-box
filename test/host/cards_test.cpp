// Managing Cards from the Web App at the Box Core seam: learning a Card,
// assigning, renaming, reassigning and deleting it, export / import.

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "box_core/box_core.hpp"
#include "fake_audio_output.hpp"
#include "fake_playback.hpp"
#include "fakes.hpp"

namespace sanja {
namespace {

using Commands = std::vector<std::string>;
using namespace fakes;

SdEntry file(const std::string& name) { return SdEntry{name, false}; }
SdEntry folder(const std::string& name) { return SdEntry{name, true}; }

const CardUid kNewUid{0x04, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
const CardUid kOtherUid{0xDE, 0xAD, 0xBE, 0xEF};

// The Storage and the SD card outlive the core, so powerCycle() starts a
// fresh core on the same flash. No Card is known at the start.
class Cards : public ::testing::Test {
protected:
    FakeLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;
    FakeNetwork network;
    FakeCrypto crypto;
    std::unique_ptr<BoxCore> core;

    void SetUp() override {
        sd.folders["/bobo"] = {file("01 a.mp3"), file("02 b.mp3")};
        sd.folders["/pippi"] = {file("Pippi 1.mp3"), file("Pippi 2.mp3")};
        powerOn();
    }

    void powerOn() {
        core = std::make_unique<BoxCore>(BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto},
                                         std::vector<Card>{});
        core->handle(Booted{});
    }

    void powerCycle() {
        core.reset();
        powerOn();
    }

    void handle(const Event& event) { core->handle(event); }
    void playerAt(std::uint32_t offsetMs) { handle(TrackProgress{player.lastPlayId, offsetMs, 0}); }
    void place(const CardUid& uid) {
        player.commands.clear();
        handle(CardPlaced{uid});
    }
    void elapse(std::uint32_t ms) {
        clock.now += ms;
        handle(TimeTick{});
    }
    // Learns and assigns a Card the way the Web App does.
    void learn(const CardUid& uid, const std::string& name, const std::string& path) {
        core->startLearning();
        handle(CardPlaced{uid});
        ASSERT_EQ(core->saveCard(Card{uid, name, SdFolder{path}}), CardChange::Created);
        handle(CardRemoved{});
    }
};

TEST_F(Cards, ALearnedCardPlaysItsSdFolderOnceAssigned) {
    core->startLearning();
    EXPECT_EQ(core->learning().state, LearningState::Waiting);

    place(kNewUid);
    EXPECT_EQ(player.commands, Commands{});
    const LearningStatus learning = core->learning();
    EXPECT_EQ(learning.state, LearningState::Placed);
    EXPECT_EQ(learning.uid, kNewUid);
    EXPECT_FALSE(learning.knownName.has_value());

    EXPECT_EQ(core->saveCard(Card{kNewUid, "Bobo", SdFolder{"/bobo"}}), CardChange::Created);
    EXPECT_EQ(core->learning().state, LearningState::Off);
    handle(CardRemoved{});

    place(kNewUid);
    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 a.mp3"}));
}

TEST_F(Cards, AKnownCardPlacedWhileLearningDoesNotPlayAndShowsItsName) {
    learn(kNewUid, "Bobo", "/bobo");
    core->startLearning();

    place(kNewUid);

    EXPECT_EQ(player.commands, Commands{});
    EXPECT_EQ(led.current(), LedPattern::KnownCard);
    EXPECT_EQ(core->learning().knownName, std::optional<std::string>("Bobo"));
}

TEST_F(Cards, StoppingLearningLetsCardsPlayAgain) {
    learn(kNewUid, "Bobo", "/bobo");
    core->startLearning();
    core->stopLearning();

    place(kNewUid);

    EXPECT_EQ(core->learning().state, LearningState::Off);
    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 a.mp3"}));
}

TEST_F(Cards, LearningEndsByItselfAfterFiveMinutes) {
    core->startLearning();
    elapse(4 * 60 * 1000);
    EXPECT_EQ(core->learning().state, LearningState::Waiting);

    elapse(60 * 1000);

    EXPECT_EQ(core->learning().state, LearningState::Off);
}

TEST_F(Cards, AssignedCardsSurviveAPowerCycle) {
    learn(kNewUid, "Bobo", "/bobo");

    powerCycle();
    place(kNewUid);

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 a.mp3"}));
    ASSERT_EQ(core->cards().size(), 1u);
    EXPECT_EQ(core->cards()[0].card.name, "Bobo");
}

TEST_F(Cards, ReassigningACardStartsItsNewContentFromTheBeginning) {
    learn(kNewUid, "Bobo", "/bobo");
    place(kNewUid);
    handle(TrackEnded{player.lastPlayId});
    playerAt(42000);
    handle(CardRemoved{});

    EXPECT_EQ(core->saveCard(Card{kNewUid, "Pippi", SdFolder{"/pippi"}}), CardChange::Updated);
    powerCycle();
    place(kNewUid);

    EXPECT_EQ(player.commands, (Commands{"play /pippi/Pippi 1.mp3"}));
}

TEST_F(Cards, ReassigningThePausedCardStopsItSoItDoesNotResumeTheOldContent) {
    learn(kNewUid, "Bobo", "/bobo");
    place(kNewUid);
    playerAt(42000);
    handle(CardRemoved{});
    player.commands.clear();

    core->saveCard(Card{kNewUid, "Pippi", SdFolder{"/pippi"}});
    EXPECT_EQ(player.commands, (Commands{"stop"}));
    place(kNewUid);

    EXPECT_EQ(player.commands, (Commands{"play /pippi/Pippi 1.mp3"}));
}

TEST_F(Cards, RenamingACardKeepsItsPosition) {
    learn(kNewUid, "Bobo", "/bobo");
    place(kNewUid);
    playerAt(42000);
    handle(CardRemoved{});

    EXPECT_EQ(core->saveCard(Card{kNewUid, "Bobo Siebenschläfer", SdFolder{"/bobo"}}), CardChange::Updated);
    powerCycle();
    place(kNewUid);

    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 a.mp3 @42000"}));
    EXPECT_EQ(core->cards()[0].card.name, "Bobo Siebenschläfer");
}

TEST_F(Cards, ADeletedCardIsUnknownAndStartsFromTheBeginningWhenLearnedAgain) {
    learn(kNewUid, "Bobo", "/bobo");
    place(kNewUid);
    playerAt(42000);
    handle(CardRemoved{});

    EXPECT_TRUE(core->deleteCard(kNewUid));
    place(kNewUid);
    EXPECT_EQ(player.commands, Commands{});
    EXPECT_EQ(led.current(), LedPattern::UnknownCard);
    EXPECT_TRUE(core->cards().empty());
    EXPECT_FALSE(core->deleteCard(kNewUid));
    handle(CardRemoved{});

    learn(kNewUid, "Bobo", "/bobo");
    place(kNewUid);
    EXPECT_EQ(player.commands, (Commands{"play /bobo/01 a.mp3"}));
}

TEST_F(Cards, ACardWhoseSdFolderIsGoneIsMarkedMissing) {
    learn(kNewUid, "Bobo", "/bobo");
    learn(kOtherUid, "Pippi", "/pippi");

    sd.folders.erase("/pippi");

    const auto cards = core->cards();
    ASSERT_EQ(cards.size(), 2u);
    EXPECT_FALSE(cards[0].contentMissing);
    EXPECT_TRUE(cards[1].contentMissing);
}

TEST_F(Cards, ACardNeedsANameAndAnSdFolderPath) {
    EXPECT_EQ(core->saveCard(Card{kNewUid, "", SdFolder{"/bobo"}}), CardChange::Invalid);
    EXPECT_EQ(core->saveCard(Card{kNewUid, "Bobo", SdFolder{"bobo"}}), CardChange::Invalid);
    EXPECT_EQ(core->saveCard(Card{kNewUid, "Bobo", SdFolder{"/"}}), CardChange::Invalid);
    EXPECT_EQ(core->saveCard(Card{kNewUid, "Bobo", SdFolder{"/bobo/../geheim"}}), CardChange::Invalid);
    EXPECT_EQ(core->saveCard(Card{CardUid{0x01, 0x02}, "Bobo", SdFolder{"/bobo"}}), CardChange::Invalid);
    EXPECT_TRUE(core->cards().empty());
}

// The fixture's box has no Spotify ports, like a box built without
// CONFIG_SANJA_SPOTIFY.
TEST_F(Cards, ABoxWithoutSpotifyCannotAssignASpotifyContext) {
    EXPECT_FALSE(core->spotifyAvailable());
    EXPECT_EQ(core->saveCard(Card{kNewUid, "Lieder", SpotifyContext{"spotify:playlist:37i9dQZF1DX0XUsuxWHRQd"}}),
              CardChange::Invalid);
    learn(kOtherUid, "Bobo", "/bobo");
    EXPECT_EQ(core->saveCard(Card{kOtherUid, "Bobo", SpotifyContext{"spotify:playlist:37i9dQZF1DX0XUsuxWHRQd"}}),
              CardChange::Invalid);

    const auto cards = core->cards();
    ASSERT_EQ(cards.size(), 1u);
    EXPECT_EQ(cards[0].card.content, Content{SdFolder{"/bobo"}});
}

TEST_F(Cards, ABoxWithoutSpotifyKeepsImportedSpotifyCardsWhichFlashRed) {
    const Content lieder = SpotifyContext{"spotify:playlist:37i9dQZF1DX0XUsuxWHRQd", "Kinderlieder"};
    ASSERT_EQ(core->importCards({Card{kNewUid, "Lieder", lieder}}), CardChange::Updated);
    EXPECT_EQ(core->saveCard(Card{kNewUid, "Unsere Lieder", lieder}), CardChange::Updated);

    place(kNewUid);

    EXPECT_EQ(led.current(), LedPattern::CannotPlay);
    EXPECT_TRUE(player.commands.empty());
    EXPECT_EQ(core->cards()[0].card.name, "Unsere Lieder");
}

TEST_F(Cards, TheBoxKeepsAtMostOneHundredCards) {
    for (std::uint8_t i = 0; i < 100; ++i) {
        ASSERT_EQ(core->saveCard(Card{CardUid{0x01, 0x02, 0x03, i}, "Card", SdFolder{"/bobo"}}),
                  CardChange::Created);
    }
    EXPECT_EQ(core->saveCard(Card{kNewUid, "Eine zu viel", SdFolder{"/bobo"}}), CardChange::Full);
}

TEST_F(Cards, ExportedCardsImportedOnAResetBoxPlayAgain) {
    learn(kNewUid, "Bobo", "/bobo");
    learn(kOtherUid, "Pippi", "/pippi");
    std::vector<Card> exported;
    for (const auto& status : core->cards()) exported.push_back(status.card);

    storage = FakeStorage{};  // a reset box
    powerCycle();
    ASSERT_TRUE(core->cards().empty());

    EXPECT_EQ(core->importCards(exported), CardChange::Updated);
    powerCycle();
    place(kOtherUid);

    EXPECT_EQ(player.commands, (Commands{"play /pippi/Pippi 1.mp3"}));
    ASSERT_EQ(core->cards().size(), 2u);
    EXPECT_EQ(core->cards()[0].card.name, "Bobo");
}

TEST_F(Cards, AnImportWithAnInvalidCardChangesNothing) {
    learn(kNewUid, "Bobo", "/bobo");

    EXPECT_EQ(core->importCards({Card{kNewUid, "Neu", SdFolder{"/pippi"}}, Card{kOtherUid, "", SdFolder{"/bobo"}}}),
              CardChange::Invalid);

    ASSERT_EQ(core->cards().size(), 1u);
    EXPECT_EQ(core->cards()[0].card.name, "Bobo");
}

TEST_F(Cards, TheSdFoldersToPickFromAreTheFoldersWithMp3Files) {
    sd.folders["/"] = {folder("pippi"), folder("Hörspiele"), folder("bobo"), folder(".Trashes"), file("x.mp3")};
    sd.folders["/Hörspiele"] = {folder("Leer"), folder("Sams")};
    sd.folders["/Hörspiele/Sams"] = {file("1.mp3")};
    sd.folders["/.Trashes"] = {file("weg.mp3")};

    EXPECT_EQ(core->sdFolders(), (std::vector<std::string>{"/bobo", "/Hörspiele/Sams", "/pippi"}));
}

}  // namespace
}  // namespace sanja
