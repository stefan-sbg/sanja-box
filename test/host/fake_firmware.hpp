#pragma once

// Fakes for the firmware update: the inactive OTA slot, the running image's
// boot state and a byte source that hands out a string in chunks.

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>

#include "box_core/firmware_update.hpp"

namespace sanja::fakes {

class FakeFirmwareSlot : public FirmwareSlot {
public:
    std::size_t capacity() const override { return capacityBytes; }
    bool begin(std::size_t imageSize) override {
        ++begun;
        announcedSize = imageSize;
        written.clear();
        return acceptsBegin;
    }
    bool write(const std::uint8_t* data, std::size_t size) override {
        written.append(reinterpret_cast<const char*>(data), size);
        return acceptsWrites;
    }
    bool finish() override {
        ++finished;
        return imageChecksOut;
    }
    void abort() override { ++aborted; }
    void restartSoon() override { ++restarts; }

    std::size_t capacityBytes = 1024 * 1024;
    bool acceptsBegin = true;
    bool acceptsWrites = true;
    bool imageChecksOut = true;  // what finish() finds: checksums and signature fine

    int begun = 0;
    int finished = 0;
    int aborted = 0;
    int restarts = 0;
    std::size_t announcedSize = 0;
    std::string written;
};

// Hands out a string in chunks of chunkSize; after that the end, or a
// connection error if failAfter bytes have gone out.
class StringSource : public ByteSource {
public:
    explicit StringSource(std::string data, std::size_t chunkSize = 1000) : data_(std::move(data)), chunk_(chunkSize) {}

    int read(std::uint8_t* buffer, std::size_t capacity) override {
        if (failAfter && offset_ >= *failAfter) return -1;
        std::size_t n = std::min({capacity, chunk_, data_.size() - offset_});
        if (failAfter) n = std::min(n, *failAfter - offset_);
        std::copy_n(data_.data() + offset_, n, buffer);
        offset_ += n;
        return static_cast<int>(n);
    }

    std::optional<std::size_t> failAfter;

private:
    std::string data_;
    std::size_t chunk_;
    std::size_t offset_ = 0;
};

class FakeRunningImage : public RunningImage {
public:
    bool awaitingConfirmation() const override { return pending; }
    void confirm() override {
        ++confirmed;
        pending = false;
    }
    void rollBack() override { ++rolledBack; }

    bool pending = false;
    int confirmed = 0;
    int rolledBack = 0;
};

}  // namespace sanja::fakes
