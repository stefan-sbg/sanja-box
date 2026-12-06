#include "box_core/firmware_update.hpp"

#include <algorithm>
#include <iterator>
#include <vector>

namespace sanja {

namespace {

constexpr std::size_t kChunk = 4096;

// Where ESP-IDF puts the application description (esp_app_desc_t): after the
// image header (24 bytes) and the first segment header (8 bytes).
constexpr std::size_t kAppDescOffset = 32;
constexpr std::size_t kVersionOffset = kAppDescOffset + 16;
constexpr std::size_t kProjectNameOffset = kAppDescOffset + 48;
constexpr std::size_t kNameLength = 32;
// Enough of the image to recognise it.
constexpr std::size_t kHeaderSize = kProjectNameOffset + kNameLength;

std::string fixedString(const std::uint8_t* data) {
    std::size_t length = 0;
    while (length < kNameLength && data[length] != 0) ++length;
    return std::string(reinterpret_cast<const char*>(data), length);
}

}  // namespace

// The image header magic and an application description of this project.
bool FirmwareUpdate::isOurImage(const std::uint8_t* header) const {
    constexpr std::uint8_t kImageMagic = 0xE9;
    constexpr std::uint8_t kAppDescMagic[] = {0x32, 0x54, 0xCD, 0xAB};  // 0xABCD5432, little endian
    if (header[0] != kImageMagic) return false;
    if (!std::equal(std::begin(kAppDescMagic), std::end(kAppDescMagic), header + kAppDescOffset)) return false;
    return fixedString(header + kProjectNameOffset) == projectName_;
}

FirmwareUpdate::FirmwareUpdate(FirmwareSlot& slot, std::string runningVersion, std::string projectName)
    : slot_(slot), runningVersion_(std::move(runningVersion)), projectName_(std::move(projectName)) {}

InstallResult FirmwareUpdate::install(std::size_t imageSize, ByteSource& source) {
    // The new image is set to boot; nothing may overwrite it before the restart.
    if (installed_) return {InstallOutcome::Restarting, ""};
    if (imageSize > slot_.capacity()) return {InstallOutcome::TooLarge, ""};

    // Read the header first: a file that is not our firmware never touches the slot.
    // On the heap: the web server task's stack is tight.
    std::vector<std::uint8_t> buffer(kChunk);
    std::size_t filled = 0;
    while (imageSize >= kHeaderSize && filled < kHeaderSize) {
        const int n = source.read(buffer.data() + filled, kHeaderSize - filled);
        if (n <= 0) break;
        filled += static_cast<std::size_t>(n);
    }
    if (filled < kHeaderSize || !isOurImage(buffer.data())) return {InstallOutcome::NotFirmware, ""};
    const std::string version = fixedString(buffer.data() + kVersionOffset);

    if (!slot_.begin(imageSize)) return {InstallOutcome::Failed, ""};
    std::size_t written = 0;
    std::size_t pending = filled;
    while (true) {
        if (!slot_.write(buffer.data(), pending)) {
            slot_.abort();
            return {InstallOutcome::Failed, ""};
        }
        written += pending;
        if (written == imageSize) break;
        const int n = source.read(buffer.data(), std::min(buffer.size(), imageSize - written));
        if (n <= 0) {
            slot_.abort();
            return {InstallOutcome::Incomplete, ""};
        }
        pending = static_cast<std::size_t>(n);
    }
    if (!slot_.finish()) return {InstallOutcome::Broken, ""};
    installed_ = true;
    slot_.restartSoon();
    return {InstallOutcome::Ok, version};
}

void BootConfirmation::selfCheck(bool passed, std::uint32_t nowMs) {
    if (!image_.awaitingConfirmation()) return;
    if (!passed) {
        image_.rollBack();
        return;
    }
    checked_ = true;
    checkedAtMs_ = nowMs;
}

void BootConfirmation::tick(std::uint32_t nowMs) {
    if (!checked_ || !image_.awaitingConfirmation()) return;
    if (nowMs - checkedAtMs_ >= kStableMs) image_.confirm();
}

void BootConfirmation::poweringOff() {
    if (checked_ && image_.awaitingConfirmation()) image_.confirm();
}

}  // namespace sanja
