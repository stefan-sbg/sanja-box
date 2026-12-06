#pragma once

#include <atomic>
#include <memory>
#include <utility>

namespace sanja {

// Holds off the box's auto-off while it lives, e.g. while an upload streams
// outside the core's lock. It may be released from any task.
class KeepAwake {
public:
    explicit KeepAwake(std::shared_ptr<std::atomic<int>> holds) : holds_(std::move(holds)) { ++*holds_; }
    KeepAwake(KeepAwake&& other) noexcept : holds_(std::move(other.holds_)) {}
    KeepAwake& operator=(KeepAwake&&) = delete;
    KeepAwake(const KeepAwake&) = delete;
    KeepAwake& operator=(const KeepAwake&) = delete;
    ~KeepAwake() {
        if (holds_) --*holds_;
    }

private:
    std::shared_ptr<std::atomic<int>> holds_;
};

}  // namespace sanja
