#include <gtest/gtest.h>

#include <memory>

#include "box_core/box_core.hpp"
#include "fake_audio_output.hpp"
#include "fake_playback.hpp"
#include "fakes.hpp"

namespace sanja {
namespace {

using namespace fakes;
using Outcome = SessionResult::Outcome;

class ParentAccounts : public ::testing::Test {
protected:
    FakeLed led;
    FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;
    FakeNetwork network;
    FakeCrypto crypto;
    std::unique_ptr<BoxCore> core = makeCore();

    std::unique_ptr<BoxCore> makeCore() {
        return std::make_unique<BoxCore>(BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto},
                                         std::vector<Card>{});
    }

    // Power-cycles the box: a new core on the same Storage.
    void reboot() {
        core = makeCore();
        core->handle(Booted{});
    }
};

TEST_F(ParentAccounts, FreshBoxIsInFirstRun) {
    EXPECT_TRUE(core->isFirstRun());
}

TEST_F(ParentAccounts, CreatingTheFirstParentLogsItIn) {
    const auto result = core->createFirstParent("Mama", "geheim123");

    ASSERT_EQ(result.outcome, Outcome::Ok);
    EXPECT_EQ(core->parentOfSession(result.token), "Mama");
    EXPECT_FALSE(core->isFirstRun());
}

TEST_F(ParentAccounts, FirstRunCanOnlyHappenOnce) {
    core->createFirstParent("Mama", "geheim123");

    const auto result = core->createFirstParent("Fremder", "uebernahme1");

    EXPECT_EQ(result.outcome, Outcome::AlreadySetUp);
    EXPECT_EQ(core->login("Fremder", "uebernahme1").outcome, Outcome::WrongCredentials);
}

TEST_F(ParentAccounts, ParentLogsInWithNameAndPassword) {
    core->createFirstParent("Mama", "geheim123");

    const auto result = core->login("Mama", "geheim123");

    ASSERT_EQ(result.outcome, Outcome::Ok);
    EXPECT_EQ(core->parentOfSession(result.token), "Mama");
}

TEST_F(ParentAccounts, WrongPasswordOrUnknownNameIsRejected) {
    core->createFirstParent("Mama", "geheim123");

    EXPECT_EQ(core->login("Mama", "falsch123").outcome, Outcome::WrongCredentials);
    EXPECT_EQ(core->login("Papa", "geheim123").outcome, Outcome::WrongCredentials);
}

TEST_F(ParentAccounts, LogoutEndsOnlyThatSession) {
    const auto phone = core->createFirstParent("Mama", "geheim123").token;
    const auto laptop = core->login("Mama", "geheim123").token;

    core->logout(phone);

    EXPECT_EQ(core->parentOfSession(phone), std::nullopt);
    EXPECT_EQ(core->parentOfSession(laptop), "Mama");
}

TEST_F(ParentAccounts, UnknownOrEmptyTokenIsNoSession) {
    core->createFirstParent("Mama", "geheim123");

    EXPECT_EQ(core->parentOfSession("ausgedacht"), std::nullopt);
    EXPECT_EQ(core->parentOfSession(""), std::nullopt);
}

TEST_F(ParentAccounts, AccountsAndSessionsSurviveAReboot) {
    const auto token = core->createFirstParent("Mama", "geheim123").token;

    reboot();

    EXPECT_FALSE(core->isFirstRun());
    EXPECT_EQ(core->parentOfSession(token), "Mama");
    EXPECT_EQ(core->login("Mama", "geheim123").outcome, Outcome::Ok);
}

TEST_F(ParentAccounts, OnlyASaltedHashOfThePasswordIsStored) {
    core->createFirstParent("Mama", "geheim123");

    ASSERT_EQ(storage.accounts.size(), 1u);
    const auto& stored = storage.accounts[0];
    EXPECT_FALSE(stored.salt.empty());
    EXPECT_EQ(stored.passwordHash, "hash(" + stored.salt + ":geheim123)");  // FakeCrypto's hash
}

TEST_F(ParentAccounts, FirstParentNeedsANameAndAPasswordOfAtLeastEightCharacters) {
    EXPECT_EQ(core->createFirstParent("", "geheim123").outcome, Outcome::Invalid);
    EXPECT_EQ(core->createFirstParent("Mama", "kurz").outcome, Outcome::Invalid);
    EXPECT_EQ(core->createFirstParent(std::string(33, 'x'), "geheim123").outcome, Outcome::Invalid);
    EXPECT_EQ(core->createFirstParent("Mama", std::string(65, 'x')).outcome, Outcome::Invalid);
    EXPECT_TRUE(core->isFirstRun());

    EXPECT_EQ(core->createFirstParent(std::string(32, 'x'), "12345678").outcome, Outcome::Ok);
}

TEST_F(ParentAccounts, TheOldestSessionEndsWhenTooManyAreOpen) {
    const auto first = core->createFirstParent("Mama", "geheim123").token;
    const auto second = core->login("Mama", "geheim123").token;
    for (int i = 0; i < 8; ++i) core->login("Mama", "geheim123");
    EXPECT_EQ(core->parentOfSession(first), "Mama");  // ten sessions are fine

    core->login("Mama", "geheim123");

    EXPECT_EQ(core->parentOfSession(first), std::nullopt);
    EXPECT_EQ(core->parentOfSession(second), "Mama");
}

TEST_F(ParentAccounts, ALoggedInParentAddsASecondParentWithEqualRights) {
    core->createFirstParent("Mama", "geheim123");

    EXPECT_EQ(core->addParent("Papa", "papapass1"), AddParentOutcome::Ok);

    const auto result = core->login("Papa", "papapass1");
    ASSERT_EQ(result.outcome, Outcome::Ok);
    EXPECT_EQ(core->parentOfSession(result.token), "Papa");
    EXPECT_EQ(core->parentNames(), (std::vector<std::string>{"Mama", "Papa"}));
}

TEST_F(ParentAccounts, TheBoxHasAtMostTwoParentAccounts) {
    core->createFirstParent("Mama", "geheim123");
    core->addParent("Papa", "papapass1");

    EXPECT_EQ(core->addParent("Oma", "omapass12"), AddParentOutcome::Full);
    EXPECT_EQ(core->login("Oma", "omapass12").outcome, Outcome::WrongCredentials);
    EXPECT_EQ(core->parentNames().size(), 2u);
}

TEST_F(ParentAccounts, TheSecondParentFollowsTheSameRulesAndNeedsItsOwnName) {
    core->createFirstParent("Mama", "geheim123");

    EXPECT_EQ(core->addParent("Papa", "kurz"), AddParentOutcome::Invalid);
    EXPECT_EQ(core->addParent("", "papapass1"), AddParentOutcome::Invalid);
    EXPECT_EQ(core->addParent("Mama", "anderes12"), AddParentOutcome::NameTaken);
    EXPECT_EQ(core->login("Mama", "anderes12").outcome, Outcome::WrongCredentials);
    EXPECT_EQ(core->parentNames(), (std::vector<std::string>{"Mama"}));
}

TEST_F(ParentAccounts, NoSecondParentBeforeFirstRun) {
    EXPECT_EQ(core->addParent("Papa", "papapass1"), AddParentOutcome::Invalid);
    EXPECT_TRUE(core->isFirstRun());
}

TEST_F(ParentAccounts, TheSecondParentSurvivesAReboot) {
    core->createFirstParent("Mama", "geheim123");
    core->addParent("Papa", "papapass1");

    reboot();

    EXPECT_EQ(core->login("Papa", "papapass1").outcome, Outcome::Ok);
}

TEST_F(ParentAccounts, DeletingTheOtherParentEndsAllItsSessionsAtOnce) {
    const auto mama = core->createFirstParent("Mama", "geheim123").token;
    core->addParent("Papa", "papapass1");
    const auto papaPhone = core->login("Papa", "papapass1").token;
    const auto papaLaptop = core->login("Papa", "papapass1").token;

    EXPECT_EQ(core->deleteParent("Papa"), DeleteParentOutcome::Ok);

    EXPECT_EQ(core->parentOfSession(papaPhone), std::nullopt);
    EXPECT_EQ(core->parentOfSession(papaLaptop), std::nullopt);
    EXPECT_EQ(core->parentOfSession(mama), "Mama");
    EXPECT_EQ(core->login("Papa", "papapass1").outcome, Outcome::WrongCredentials);
    EXPECT_EQ(core->parentNames(), std::vector<std::string>{"Mama"});
    reboot();
    EXPECT_EQ(core->parentOfSession(papaPhone), std::nullopt);
    EXPECT_EQ(core->parentNames(), std::vector<std::string>{"Mama"});
}

TEST_F(ParentAccounts, AParentCanDeleteTheirOwnAccountWhileAnotherRemains) {
    core->createFirstParent("Mama", "geheim123");
    core->addParent("Papa", "papapass1");
    const auto mama = core->login("Mama", "geheim123").token;

    EXPECT_EQ(core->deleteParent("Mama"), DeleteParentOutcome::Ok);

    EXPECT_EQ(core->parentOfSession(mama), std::nullopt);
    EXPECT_EQ(core->parentNames(), std::vector<std::string>{"Papa"});
    EXPECT_FALSE(core->isFirstRun());
    EXPECT_EQ(core->addParent("Oma", "omapass12"), AddParentOutcome::Ok) << "there is room for a second Parent again";
}

TEST_F(ParentAccounts, TheLastParentAccountCannotBeDeleted) {
    const auto mama = core->createFirstParent("Mama", "geheim123").token;

    EXPECT_EQ(core->deleteParent("Mama"), DeleteParentOutcome::LastParent);

    EXPECT_EQ(core->parentOfSession(mama), "Mama");
    EXPECT_EQ(core->parentNames(), std::vector<std::string>{"Mama"});
    EXPECT_FALSE(core->isFirstRun());
}

TEST_F(ParentAccounts, DeletingAnUnknownParentChangesNothing) {
    core->createFirstParent("Mama", "geheim123");
    core->addParent("Papa", "papapass1");

    EXPECT_EQ(core->deleteParent("Oma"), DeleteParentOutcome::NotFound);

    EXPECT_EQ(core->parentNames(), (std::vector<std::string>{"Mama", "Papa"}));
}

}  // namespace
}  // namespace sanja
