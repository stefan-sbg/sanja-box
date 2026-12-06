// Managing SD Folders from the Web App, at the Box Core: listing, creating
// folders, uploading MP3s and deleting files and folders.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <functional>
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

// An upload's body as it arrives over Wi-Fi: in pieces of at most
// pieceBytes, possibly breaking off after brokenAfter bytes.
class FakeUpload : public ByteSource {
public:
    explicit FakeUpload(std::string bytes, std::size_t pieceBytes = 1460)
        : bytes_(std::move(bytes)), piece_(pieceBytes) {}

    std::size_t size() const { return bytes_.size(); }  // the Content-Length
    int read(std::uint8_t* buffer, std::size_t capacity) override {
        largestRequest = std::max(largestRequest, capacity);
        if (whileWaiting) whileWaiting();
        if (position_ >= brokenAfter) return -1;
        const std::size_t n = std::min({capacity, piece_, bytes_.size() - position_});
        std::copy_n(bytes_.data() + position_, n, buffer);
        position_ += n;
        return static_cast<int>(n);
    }

    std::size_t brokenAfter = SIZE_MAX;
    std::size_t largestRequest = 0;  // the most bytes the reader asked for at once
    std::function<void()> whileWaiting;  // runs in every read(), as other tasks would

private:
    std::string bytes_;
    std::size_t piece_;
    std::size_t position_ = 0;
};

std::string mp3Bytes(std::size_t size) {
    std::string bytes(size, '\0');
    for (std::size_t i = 0; i < size; ++i) bytes[i] = static_cast<char>('a' + i % 26);
    return bytes;
}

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

    // An upload as the HTTP API runs it: accepted on name and size, then
    // the body streams through the SdUpload (outside the core's lock).
    SdOutcome uploadFile(const std::string& folder, const std::string& file, FakeUpload& body) {
        SdUploadStart start = core.startSdUpload(folder, file, body.size());
        if (start.outcome != SdOutcome::Ok) return start.outcome;
        return start.upload->receive(body);
    }

    Strings folderNames() {
        Strings names;
        for (const auto& folder : core.sdFolderSummaries()) names.push_back(folder.name);
        return names;
    }
};

TEST_F(SdManagement, ListsTheFoldersAtTheRootInFileNameOrderWithTheirTrackCount) {
    sd.folders["/Pippi"] = {file("Pippi 1.mp3")};
    sd.folders["/Bobo"] = {file("01 a.mp3"), file("02 b.mp3"), file("cover.jpg")};
    sd.folders["/2 Hörspiele"] = {};
    sd.folders["/10 Lieder"] = {};

    const auto folders = core.sdFolderSummaries();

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

TEST_F(SdManagement, UploadsAnMp3IntoAFolderPieceByPieceWithoutHoldingItWhole) {
    sd.folders["/Bobo"] = {};
    const std::string bytes = mp3Bytes(200 * 1024);
    FakeUpload upload(bytes);

    EXPECT_EQ(uploadFile("Bobo", "01 Bobo wacht auf.mp3", upload), SdOutcome::Ok);

    EXPECT_EQ(sd.contents["/Bobo/01 Bobo wacht auf.mp3"], bytes);
    EXPECT_LE(upload.largestRequest, 16u * 1024);
    EXPECT_GT(sd.writes, 10);
}

TEST_F(SdManagement, AnUploadedAlbumPlaysInFileNameOrderFromItsCard) {
    ASSERT_EQ(core.createSdFolder("Bobo"), SdOutcome::Ok);
    for (const std::string& name : Strings{"10 Zehn.mp3", "2 Zwei.mp3", "1 Eins.mp3"}) {
        FakeUpload upload(mp3Bytes(1000));
        ASSERT_EQ(uploadFile("Bobo", name, upload), SdOutcome::Ok) << name;
    }

    core.handle(CardPlaced{kBoboUid});
    core.handle(TrackEnded{player.lastPlayId});
    core.handle(TrackEnded{player.lastPlayId});

    EXPECT_EQ(player.commands, (Strings{"play /Bobo/1 Eins.mp3", "play /Bobo/2 Zwei.mp3", "play /Bobo/10 Zehn.mp3"}));
}

// The body streams outside the core, so the box stays playable while an
// upload waits for bytes from the network.
TEST_F(SdManagement, PlaybackGoesOnWhileAnUploadWaitsForBytes) {
    sd.folders["/Bobo"] = {file("01 a.mp3"), file("02 b.mp3")};
    core.handle(CardPlaced{kBoboUid});
    const std::string bytes = mp3Bytes(64 * 1024);
    FakeUpload upload(bytes);
    upload.whileWaiting = [&] {
        if (player.commands.size() == 1) core.handle(TrackEnded{player.lastPlayId});
    };

    SdUploadStart start = core.startSdUpload("Bobo", "03 c.mp3", upload.size());
    ASSERT_EQ(start.outcome, SdOutcome::Ok);
    EXPECT_EQ(start.upload->receive(upload), SdOutcome::Ok);

    EXPECT_EQ(player.commands, (Strings{"play /Bobo/01 a.mp3", "play /Bobo/02 b.mp3"}));
    EXPECT_EQ(sd.contents["/Bobo/03 c.mp3"], bytes);
}

TEST_F(SdManagement, OnlyMp3FilesWithValidNamesCanBeUploaded) {
    sd.folders["/Bobo"] = {};
    for (const std::string& name : Strings{"cover.jpg", "mp3", ".mp3", "._01.mp3", "a/01.mp3", "../01.mp3",
                                           "01?.mp3", std::string(117, 'x') + ".mp3"}) {
        FakeUpload upload(mp3Bytes(10));
        EXPECT_EQ(uploadFile("Bobo", name, upload), SdOutcome::Invalid) << name;
    }
    FakeUpload longest(mp3Bytes(10));
    EXPECT_EQ(uploadFile("Bobo", std::string(116, 'x') + ".MP3", longest), SdOutcome::Ok);
    EXPECT_EQ(sd.contents.size(), 1u);
}

TEST_F(SdManagement, UploadsGoOnlyIntoExistingFoldersAndNeverReplaceAFile) {
    sd.folders["/Bobo"] = {file("01 a.mp3")};
    FakeUpload upload(mp3Bytes(10));

    EXPECT_EQ(uploadFile("Pippi", "01 a.mp3", upload), SdOutcome::NotFound);
    EXPECT_EQ(uploadFile("../Bobo", "01 a.mp3", upload), SdOutcome::NotFound);
    EXPECT_EQ(uploadFile("Bobo", "01 a.mp3", upload), SdOutcome::Exists);
    EXPECT_EQ(uploadFile("Bobo", "01 A.MP3", upload), SdOutcome::Exists);
    EXPECT_TRUE(sd.contents.empty());
}

TEST_F(SdManagement, AnUploadLargerThanTheFreeSpaceIsRejectedBeforeWriting) {
    sd.folders["/Bobo"] = {};
    sd.free = 1000;
    FakeUpload upload(mp3Bytes(1001));

    EXPECT_EQ(uploadFile("Bobo", "01 a.mp3", upload), SdOutcome::NoSpace);
    EXPECT_EQ(sd.writes, 0);
    EXPECT_EQ(core.sdFreeBytes(), 1000u);
}

TEST_F(SdManagement, AnUploadThatBreaksOffLeavesNoFile) {
    sd.folders["/Bobo"] = {};
    FakeUpload upload(mp3Bytes(100 * 1024));
    upload.brokenAfter = 50 * 1024;

    EXPECT_EQ(uploadFile("Bobo", "01 a.mp3", upload), SdOutcome::Failed);

    EXPECT_EQ(core.sdFolderFiles("Bobo"), std::optional<Strings>{Strings{}});
    EXPECT_EQ(sd.discarded, 1);
}

TEST_F(SdManagement, AnUploadWhoseBodyEndsEarlyLeavesNoFile) {
    sd.folders["/Bobo"] = {};
    FakeUpload body(mp3Bytes(1000));

    SdUploadStart start = core.startSdUpload("Bobo", "01 a.mp3", 2000);
    ASSERT_EQ(start.outcome, SdOutcome::Ok);
    EXPECT_EQ(start.upload->receive(body), SdOutcome::Failed);

    EXPECT_EQ(core.sdFolderFiles("Bobo"), std::optional<Strings>{Strings{}});
}

TEST_F(SdManagement, AnUploadTheSdCardCannotWriteLeavesNoFile) {
    sd.folders["/Bobo"] = {};
    sd.failWrites = true;
    FakeUpload upload(mp3Bytes(100));

    EXPECT_EQ(uploadFile("Bobo", "01 a.mp3", upload), SdOutcome::Failed);

    EXPECT_EQ(core.sdFolderFiles("Bobo"), std::optional<Strings>{Strings{}});
}

TEST_F(SdManagement, DeletesAFile) {
    sd.folders["/Bobo"] = {file("01 a.mp3"), file("02 b.mp3")};

    EXPECT_EQ(core.deleteSdFile("Bobo", "01 a.mp3"), SdOutcome::Ok);

    EXPECT_EQ(sd.removed, (Strings{"/Bobo/01 a.mp3"}));
    EXPECT_EQ(core.sdFolderFiles("Bobo"), std::optional<Strings>{Strings{"02 b.mp3"}});
}

TEST_F(SdManagement, DeletesOnlyVisibleFilesThatAreThere) {
    sd.folders["/Bobo"] = {file("01 a.mp3"), file("._01 a.mp3"), SdEntry{"Bonus", true}};
    sd.folders["/Pippi"] = {file("01 a.mp3")};

    EXPECT_EQ(core.deleteSdFile("Bobo", "02 b.mp3"), SdOutcome::NotFound);
    EXPECT_EQ(core.deleteSdFile("Bobo", "._01 a.mp3"), SdOutcome::NotFound);
    EXPECT_EQ(core.deleteSdFile("Bobo", "Bonus"), SdOutcome::NotFound);
    EXPECT_EQ(core.deleteSdFile("Bobo", "../Pippi/01 a.mp3"), SdOutcome::NotFound);
    EXPECT_EQ(core.deleteSdFile("Rumpelstilz", "01 a.mp3"), SdOutcome::NotFound);
    EXPECT_TRUE(sd.removed.empty());
}

TEST_F(SdManagement, DeletesAFolderWithEverythingInIt) {
    sd.folders["/Bobo"] = {file("01 a.mp3")};
    sd.folders["/Pippi"] = {};

    EXPECT_EQ(core.deleteSdFolder("Bobo"), SdOutcome::Ok);

    EXPECT_EQ(sd.removed, (Strings{"/Bobo"}));
    EXPECT_EQ(folderNames(), (Strings{"Pippi"}));
    EXPECT_EQ(core.deleteSdFolder("Bobo"), SdOutcome::NotFound);
    EXPECT_EQ(core.deleteSdFolder("."), SdOutcome::NotFound);
    EXPECT_EQ(core.deleteSdFolder(""), SdOutcome::NotFound);
}

TEST_F(SdManagement, ReportsWhenTheSdCardCannotDelete) {
    sd.folders["/Bobo"] = {file("01 a.mp3")};
    sd.failWrites = true;

    EXPECT_EQ(core.deleteSdFile("Bobo", "01 a.mp3"), SdOutcome::Failed);
    EXPECT_EQ(core.deleteSdFolder("Bobo"), SdOutcome::Failed);
}

TEST_F(SdManagement, DeletingTheFolderOfThePlayingCardStopsPlaybackFirst) {
    sd.folders["/Bobo"] = {file("01 a.mp3"), file("02 b.mp3")};
    sd.onRemove = [&](const std::string& path) { player.commands.push_back("remove " + path); };
    core.handle(CardPlaced{kBoboUid});
    clock.now = 5000;  // the Card's flash is over
    core.handle(TimeTick{});
    ASSERT_EQ(led.current(), LedPattern::Progress);

    EXPECT_EQ(core.deleteSdFolder("Bobo"), SdOutcome::Ok);

    EXPECT_EQ(player.commands, (Strings{"play /Bobo/01 a.mp3", "stop", "remove /Bobo"}));
    EXPECT_EQ(led.current(), LedPattern::Idle);
}

TEST_F(SdManagement, DeletingAFileOfThePausedCardStopsPlaybackFirst) {
    sd.folders["/Bobo"] = {file("01 a.mp3"), file("02 b.mp3")};
    sd.onRemove = [&](const std::string& path) { player.commands.push_back("remove " + path); };
    core.handle(CardPlaced{kBoboUid});
    core.handle(CardRemoved{});

    EXPECT_EQ(core.deleteSdFile("bobo", "02 b.mp3"), SdOutcome::NotFound);  // names are exact
    EXPECT_EQ(core.deleteSdFile("Bobo", "02 b.mp3"), SdOutcome::Ok);

    EXPECT_EQ(player.commands, (Strings{"play /Bobo/01 a.mp3", "pause", "stop", "remove /Bobo/02 b.mp3"}));
}

TEST_F(SdManagement, DeletingAnotherFolderDoesNotDisturbPlayback) {
    sd.folders["/Bobo"] = {file("01 a.mp3")};
    sd.folders["/Pippi"] = {file("01 a.mp3")};
    core.handle(CardPlaced{kBoboUid});

    EXPECT_EQ(core.deleteSdFolder("Pippi"), SdOutcome::Ok);

    EXPECT_EQ(player.commands, (Strings{"play /Bobo/01 a.mp3"}));
}

TEST_F(SdManagement, AfterDeletingAFileTheCardContinuesAtItsPosition) {
    sd.folders["/Bobo"] = {file("01 a.mp3"), file("02 b.mp3"), file("03 c.mp3")};
    core.handle(CardPlaced{kBoboUid});
    core.handle(TrackEnded{player.lastPlayId});
    core.handle(TrackProgress{player.lastPlayId, 42000, 180000});

    ASSERT_EQ(core.deleteSdFile("Bobo", "03 c.mp3"), SdOutcome::Ok);
    core.handle(CardRemoved{});
    core.handle(CardPlaced{kBoboUid});

    EXPECT_EQ(player.commands.back(), "play /Bobo/02 b.mp3 @42000");
}

TEST_F(SdManagement, ACardWhoseFolderWasDeletedIsMissingItsContentAndPlaysNothing) {
    sd.folders["/Bobo"] = {file("01 a.mp3")};
    ASSERT_FALSE(core.cards().at(0).contentMissing);
    core.handle(CardPlaced{kBoboUid});

    ASSERT_EQ(core.deleteSdFolder("Bobo"), SdOutcome::Ok);
    core.handle(CardRemoved{});
    core.handle(CardPlaced{kBoboUid});
    core.handle(TrackEnded{player.lastPlayId});

    EXPECT_TRUE(core.cards().at(0).contentMissing);
    EXPECT_EQ(player.commands, (Strings{"play /Bobo/01 a.mp3", "stop"}));
}

}  // namespace
}  // namespace sanja
