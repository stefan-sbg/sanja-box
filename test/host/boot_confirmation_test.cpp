#include <gtest/gtest.h>

#include "box_core/firmware_update.hpp"
#include "fake_firmware.hpp"

namespace sanja {
namespace {

using namespace fakes;

constexpr std::uint32_t kStableMs = BootConfirmation::kStableMs;

TEST(BootConfirmation, ANewImageThatPassesItsSelfCheckIsKeptOnceItHasRunStably) {
    FakeRunningImage image;
    image.pending = true;
    BootConfirmation confirmation(image);

    confirmation.selfCheck(true, 1000);
    confirmation.tick(1000 + kStableMs - 1);
    EXPECT_EQ(image.confirmed, 0) << "a crash before this still rolls back";

    confirmation.tick(1000 + kStableMs);
    confirmation.tick(1000 + 2 * kStableMs);
    EXPECT_EQ(image.confirmed, 1);
    EXPECT_EQ(image.rolledBack, 0);
}

TEST(BootConfirmation, ANewImageThatFailsItsSelfCheckRollsBack) {
    FakeRunningImage image;
    image.pending = true;
    BootConfirmation confirmation(image);

    confirmation.selfCheck(false, 1000);

    EXPECT_EQ(image.rolledBack, 1);
    EXPECT_EQ(image.confirmed, 0);
}

TEST(BootConfirmation, AnImageThatIsAlreadyConfirmedIsLeftAlone) {
    FakeRunningImage image;
    BootConfirmation confirmation(image);

    confirmation.selfCheck(false, 1000);
    confirmation.tick(1000 + kStableMs);

    EXPECT_EQ(image.rolledBack, 0);
    EXPECT_EQ(image.confirmed, 0);
}

TEST(BootConfirmation, NothingIsDecidedBeforeTheSelfCheck) {
    FakeRunningImage image;
    image.pending = true;
    BootConfirmation confirmation(image);

    confirmation.tick(10 * kStableMs);

    EXPECT_EQ(image.confirmed, 0);
    EXPECT_EQ(image.rolledBack, 0);
}

TEST(BootConfirmation, ANewImageThatPassedItsSelfCheckIsKeptWhenTheBoxPowersOffEarly) {
    FakeRunningImage image;
    image.pending = true;
    BootConfirmation confirmation(image);

    confirmation.selfCheck(true, 1000);
    confirmation.poweringOff();

    EXPECT_EQ(image.confirmed, 1) << "waking from deep sleep must not roll back a healthy image";
    EXPECT_EQ(image.rolledBack, 0);
}

TEST(BootConfirmation, PoweringOffBeforeTheSelfCheckDecidesNothing) {
    FakeRunningImage image;
    image.pending = true;
    BootConfirmation confirmation(image);

    confirmation.poweringOff();

    EXPECT_EQ(image.confirmed, 0);
    EXPECT_EQ(image.rolledBack, 0);
}

}  // namespace
}  // namespace sanja
