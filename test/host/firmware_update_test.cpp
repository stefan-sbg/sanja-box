#include <gtest/gtest.h>

#include "box_core/firmware_update.hpp"
#include "fake_firmware.hpp"
#include "firmware_image.hpp"

namespace sanja {
namespace {

using namespace fakes;

class FirmwareUpdateTest : public ::testing::Test {
protected:
    FakeFirmwareSlot slot;
    FirmwareUpdate update{slot, "1.0.0"};

    InstallResult install(const std::string& image) {
        StringSource source(image);
        return update.install(image.size(), source);
    }
};

TEST_F(FirmwareUpdateTest, ValidImageIsWrittenToTheSlotAndTheBoxRestartsIntoIt) {
    const std::string image = firmwareImage("sanja-box", "1.1.0", 5000);

    const InstallResult result = install(image);

    EXPECT_EQ(result.outcome, InstallOutcome::Ok);
    EXPECT_EQ(result.version, "1.1.0");
    EXPECT_EQ(slot.announcedSize, 5000u);
    EXPECT_TRUE(slot.written == image) << "the slot got different bytes";
    EXPECT_EQ(slot.finished, 1);
    EXPECT_EQ(slot.restarts, 1);
}

TEST_F(FirmwareUpdateTest, AnotherProjectsImageIsRejectedWithoutTouchingTheSlot) {
    const InstallResult result = install(firmwareImage("other-project", "2.0.0"));

    EXPECT_EQ(result.outcome, InstallOutcome::NotFirmware);
    EXPECT_EQ(slot.begun, 0);
    EXPECT_EQ(slot.restarts, 0);
}

TEST_F(FirmwareUpdateTest, AFileThatIsNoFirmwareImageIsRejected) {
    std::string mp3 = "ID3";
    mp3.resize(3000, 'x');
    std::string noMagic = firmwareImage("sanja-box", "1.1.0");
    noMagic[0] = 0;
    std::string noAppDescription = firmwareImage("sanja-box", "1.1.0");
    noAppDescription[32] = 0;

    for (const std::string& file : {mp3, noMagic, noAppDescription, std::string("kurz")}) {
        FakeFirmwareSlot freshSlot;
        FirmwareUpdate freshUpdate{freshSlot, "1.0.0"};
        StringSource source(file);
        EXPECT_EQ(freshUpdate.install(file.size(), source).outcome, InstallOutcome::NotFirmware);
        EXPECT_EQ(freshSlot.begun, 0);
    }
}

TEST_F(FirmwareUpdateTest, AnImageLargerThanTheSlotIsRejectedBeforeWriting) {
    slot.capacityBytes = 4000;

    const InstallResult result = install(firmwareImage("sanja-box", "1.1.0", 4001));

    EXPECT_EQ(result.outcome, InstallOutcome::TooLarge);
    EXPECT_EQ(slot.begun, 0);
}

TEST_F(FirmwareUpdateTest, AnUploadThatEndsEarlyIsAbandonedAndTheBoxKeepsRunning) {
    const std::string image = firmwareImage("sanja-box", "1.1.0", 5000);
    StringSource source(image.substr(0, 3000));

    const InstallResult result = update.install(image.size(), source);

    EXPECT_EQ(result.outcome, InstallOutcome::Incomplete);
    EXPECT_EQ(slot.aborted, 1);
    EXPECT_EQ(slot.finished, 0);
    EXPECT_EQ(slot.restarts, 0);
}

TEST_F(FirmwareUpdateTest, AnUploadWhoseConnectionBreaksIsAbandoned) {
    const std::string image = firmwareImage("sanja-box", "1.1.0", 5000);
    StringSource source(image);
    source.failAfter = 2500;

    const InstallResult result = update.install(image.size(), source);

    EXPECT_EQ(result.outcome, InstallOutcome::Incomplete);
    EXPECT_EQ(slot.aborted, 1);
    EXPECT_EQ(slot.restarts, 0);
}

TEST_F(FirmwareUpdateTest, ACorruptImageIsNotBootedAndTheBoxKeepsRunning) {
    slot.imageChecksOut = false;

    const InstallResult result = install(firmwareImage("sanja-box", "1.1.0", 5000));

    EXPECT_EQ(result.outcome, InstallOutcome::Broken);
    EXPECT_EQ(slot.restarts, 0);
}

TEST_F(FirmwareUpdateTest, AFailingSlotEndsTheUpdate) {
    slot.acceptsWrites = false;

    const InstallResult result = install(firmwareImage("sanja-box", "1.1.0", 9000));

    EXPECT_EQ(result.outcome, InstallOutcome::Failed);
    EXPECT_EQ(slot.aborted, 1);
    EXPECT_EQ(slot.finished, 0);
    EXPECT_EQ(slot.restarts, 0);
    EXPECT_LE(slot.written.size(), 4096u) << "stops writing at the first failure";
}

TEST_F(FirmwareUpdateTest, ASlotThatCannotStartEndsTheUpdate) {
    slot.acceptsBegin = false;

    const InstallResult result = install(firmwareImage("sanja-box", "1.1.0"));

    EXPECT_EQ(result.outcome, InstallOutcome::Failed);
    EXPECT_EQ(slot.restarts, 0);
}

TEST_F(FirmwareUpdateTest, AfterAnInstalledImageFurtherUploadsWaitForTheRestart) {
    ASSERT_EQ(install(firmwareImage("sanja-box", "1.1.0")).outcome, InstallOutcome::Ok);

    const InstallResult second = install(firmwareImage("sanja-box", "1.2.0"));

    EXPECT_EQ(second.outcome, InstallOutcome::Restarting);
    EXPECT_EQ(slot.begun, 1);
    EXPECT_EQ(slot.restarts, 1);
}

TEST_F(FirmwareUpdateTest, AFailedUpdateCanBeRetried) {
    slot.imageChecksOut = false;
    ASSERT_EQ(install(firmwareImage("sanja-box", "1.1.0")).outcome, InstallOutcome::Broken);
    slot.imageChecksOut = true;

    EXPECT_EQ(install(firmwareImage("sanja-box", "1.1.0")).outcome, InstallOutcome::Ok);
}

}  // namespace
}  // namespace sanja
