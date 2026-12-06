#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "box_core/ports.hpp"  // ByteSource

namespace sanja {

// Firmware update from the Web App: a new app image is streamed into the
// inactive OTA slot, checked, and the box restarts into it. After the
// restart, BootConfirmation decides whether the new image stays or the box
// rolls back to the previous one.
//
// Kept apart from BoxCore on purpose: an upload takes tens of seconds and
// must not hold up the core (and its lock) while it streams.

// Port: the inactive OTA slot a new image is written to (esp_ota_* on the box).
class FirmwareSlot {
public:
    virtual ~FirmwareSlot() = default;
    // The largest image the slot holds, in bytes.
    virtual std::size_t capacity() const = 0;
    // Prepares the slot for an image of this size. false: cannot update now.
    virtual bool begin(std::size_t imageSize) = 0;
    // Appends the next bytes of the image. false: writing failed.
    virtual bool write(const std::uint8_t* data, std::size_t size) = 0;
    // The whole image is written: verifies it (segments, checksum, hash) and,
    // if it is sound, makes it the image to boot next. false: it is broken.
    virtual bool finish() = 0;
    // Gives up on the image being written; the running image stays.
    virtual void abort() = 0;
    // Restarts the box (into the new image) shortly, once the answer to the
    // upload has gone out.
    virtual void restartSoon() = 0;
};

enum class InstallOutcome {
    Ok,           // written and verified; the box restarts into it
    NotFirmware,  // not a Sanja Box firmware image (wrong file?)
    TooLarge,     // larger than the OTA slot
    Incomplete,   // the upload ended or broke before the announced size
    Broken,       // the image failed verification (corrupt)
    Failed,       // the slot could not be prepared or written
    Restarting,   // an update was installed already; the box is restarting
};

struct InstallResult {
    InstallOutcome outcome;
    std::string version;  // the new image's version, when outcome is Ok
};

class FirmwareUpdate {
public:
    // projectName is what a firmware image of this box carries in its
    // application description.
    FirmwareUpdate(FirmwareSlot& slot, std::string runningVersion, std::string projectName = "sanja-box");

    // The version of the firmware that is running now.
    const std::string& runningVersion() const { return runningVersion_; }

    // Streams an image of imageSize bytes from source into the inactive slot,
    // checks it and, if it is sound, restarts into it. A file that is not a
    // firmware image of this box never touches the slot.
    InstallResult install(std::size_t imageSize, ByteSource& source);

private:
    bool isOurImage(const std::uint8_t* header) const;

    FirmwareSlot& slot_;
    std::string runningVersion_;
    std::string projectName_;
    bool installed_ = false;
};

// Port: the image that is running, as the bootloader sees it.
class RunningImage {
public:
    virtual ~RunningImage() = default;
    // True on the first boot of a newly installed image: until it is
    // confirmed, any reset makes the bootloader return to the previous image.
    virtual bool awaitingConfirmation() const = 0;
    // Keeps this image for good.
    virtual void confirm() = 0;
    // Marks this image invalid and restarts into the previous one.
    virtual void rollBack() = 0;
};

// Decides whether a newly installed image stays. It must pass its self-check
// (the box started far enough for a Parent to reach the Web App and update
// again) and then run kStableMs without a reset; a crash or watchdog reset
// before that sends the bootloader back to the previous image.
class BootConfirmation {
public:
    static constexpr std::uint32_t kStableMs = 30000;

    explicit BootConfirmation(RunningImage& image) : image_(image) {}

    // The result of the start-up self-check, reported once after start-up.
    void selfCheck(bool passed, std::uint32_t nowMs);
    // Called regularly with the time since boot.
    void tick(std::uint32_t nowMs);
    // The box is about to power off (deep sleep). Waking boots it afresh,
    // which the bootloader would take for a reset of an unconfirmed image:
    // once the self-check has passed, the image is kept now. Before the
    // self-check nothing is known about it, so nothing is decided.
    void poweringOff();

private:
    RunningImage& image_;
    bool checked_ = false;
    std::uint32_t checkedAtMs_ = 0;
};

}  // namespace sanja
