#pragma once

// Fakes for the playback ports (SdFiles, Player), shared by the host tests.

#include <map>
#include <string>
#include <vector>

#include "box_core/ports.hpp"

namespace sanja {

// SD card contents: folder path -> entries in the order the file system
// returns them (FAT directory order, not sorted).
class FakeSdFiles : public SdFiles {
public:
    std::vector<SdEntry> list(const std::string& folderPath) override {
        const auto it = folders.find(folderPath);
        return it == folders.end() ? std::vector<SdEntry>{} : it->second;
    }
    std::map<std::string, std::vector<SdEntry>> folders;
};

// Records what the core told the Player, as readable strings.
class FakePlayer : public Player {
public:
    void play(const std::string& trackPath, std::uint32_t playId) override {
        commands.push_back("play " + trackPath);
        lastPlayId = playId;
    }
    void pause() override { commands.push_back("pause"); }
    void resume() override { commands.push_back("resume"); }
    void stop() override { commands.push_back("stop"); }

    std::vector<std::string> commands;
    std::uint32_t lastPlayId = 0;
};

}  // namespace sanja
