// Managing SD Folders from the Web App, at the Box Core: listing, creating
// folders, uploading MP3s and deleting files and folders.

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

#include "box_core/box_core.hpp"
#include "fake_audio_output.hpp"
#include "fake_playback.hpp"
#include "fakes.hpp"

namespace sanja {
namespace {

using Strings = std::vector<std::string>;

SdEntry file(const std::string& name) { return SdEntry{name, false}; }

const CardUid kBoboUid{0x04, 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0x80};

class SdManagement : public ::testing::Test {
protected:
    fakes::FakeLed led;
    fakes::FakeClock clock;
    FakeSdFiles sd;
    FakePlayer player;
    FakeAudioOutput audio;
    FakeStorage storage;
    fakes::FakeNetwork network;
    fakes::FakeCrypto crypto;
    BoxCore core{BoxCore::Ports{led, clock, sd, player, audio, storage, network, crypto},
                 {Card{kBoboUid, "Bobo Siebenschläfer", SdFolder{"/Bobo"}}}};

    void SetUp() override { core.handle(Booted{}); }

    Strings folderNames() {
        Strings names;
        for (const auto& folder : core.sdFolders()) names.push_back(folder.name);
        return names;
    }
};

TEST_F(SdManagement, ListsTheFoldersAtTheRootInFileNameOrderWithTheirTrackCount) {
    sd.folders["/Pippi"] = {file("Pippi 1.mp3")};
    sd.folders["/Bobo"] = {file("01 a.mp3"), file("02 b.mp3"), file("cover.jpg")};
    sd.folders["/2 Hörspiele"] = {};
    sd.folders["/10 Lieder"] = {};

    const auto folders = core.sdFolders();

    ASSERT_EQ(folderNames(), (Strings{"2 Hörspiele", "10 Lieder", "Bobo", "Pippi"}));
    EXPECT_EQ(folders[2].tracks, 2u);
    EXPECT_EQ(folders[3].tracks, 1u);
}

TEST_F(SdManagement, HidesFilesAtTheRootAndFoldersTheSystemKeeps) {
    sd.folders["/"] = {file("readme.txt")};
    sd.folders["/Bobo"] = {};
    sd.folders["/.Trashes"] = {};
    sd.folders["/System Volume Information"] = {};

    EXPECT_EQ(folderNames(), (Strings{"Bobo"}));
}

TEST_F(SdManagement, ListsTheVisibleFilesOfAFolderInFileNameOrder) {
    sd.folders["/Bobo"] = {file("10 c.mp3"), file("._02 b.mp3"), file("02 b.mp3"), file("cover.jpg"),
                           SdEntry{"Bonus", true}, file("01 a.MP3")};

    EXPECT_EQ(core.sdFolderFiles("Bobo"), (std::optional<Strings>{{"01 a.MP3", "02 b.mp3", "10 c.mp3", "cover.jpg"}}));
}

TEST_F(SdManagement, AMissingFolderHasNoFiles) {
    sd.folders["/Bobo"] = {};

    EXPECT_EQ(core.sdFolderFiles("Pippi"), std::nullopt);
    EXPECT_EQ(core.sdFolderFiles("Bobo"), std::optional<Strings>{Strings{}});
}

TEST_F(SdManagement, CreatesAFolder) {
    EXPECT_EQ(core.createSdFolder("Bobo"), SdOutcome::Ok);

    EXPECT_EQ(folderNames(), (Strings{"Bobo"}));
    EXPECT_EQ(core.sdFolderFiles("Bobo"), std::optional<Strings>{Strings{}});
}

TEST_F(SdManagement, FolderNamesMustBePlainVisibleNamesFatAccepts) {
    for (const std::string& name : Strings{"", "../Bobo", "Bobo/Bonus", "..", ".versteckt", "Bobo.", "Bobo ", "Bo:bo",
                                   "Bo\\bo", "Bo?bo", "Bo\tbo", std::string(65, 'x')}) {
        EXPECT_EQ(core.createSdFolder(name), SdOutcome::Invalid) << name;
    }
    EXPECT_EQ(core.createSdFolder("Bobo Siebenschläfer"), SdOutcome::Ok);
    EXPECT_EQ(core.createSdFolder(std::string(64, 'x')), SdOutcome::Ok);

    EXPECT_EQ(folderNames(), (Strings{"Bobo Siebenschläfer", std::string(64, 'x')}));
}

TEST_F(SdManagement, AFolderCannotBeCreatedTwiceNotEvenInAnotherCase) {
    sd.folders["/Bobo"] = {};

    EXPECT_EQ(core.createSdFolder("Bobo"), SdOutcome::Exists);
    EXPECT_EQ(core.createSdFolder("BOBO"), SdOutcome::Exists);
    EXPECT_EQ(folderNames(), (Strings{"Bobo"}));
}

TEST_F(SdManagement, ReportsWhenTheSdCardCannotCreateTheFolder) {
    sd.failWrites = true;

    EXPECT_EQ(core.createSdFolder("Bobo"), SdOutcome::Failed);
}

}  // namespace
}  // namespace sanja
