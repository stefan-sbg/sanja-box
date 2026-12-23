#pragma once

// Fake of the box's link to the Spotify Bridge, shared by the host tests.

#include <optional>
#include <string>
#include <vector>

#include "box_core/ports.hpp"

namespace sanja::fakes {

// Records what the core told it, as readable strings; the test sets how the
// connection is doing.
class FakeBridge : public BridgePort {
public:
    void connect(const std::string& code) override {
        commands.push_back("connect " + code);
        connection = BridgeConnection::Connecting;
    }
    void disconnect() override { commands.push_back("disconnect"); }
    BridgeConnection status() const override { return connection; }
    std::optional<int> soloistDaysLeft() const override { return daysLeft; }

    BridgeConnection connection = BridgeConnection::Connecting;
    std::optional<int> daysLeft;
    std::vector<std::string> commands;
};

}  // namespace sanja::fakes
