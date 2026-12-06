#pragma once

// Fakes for the playback ports (SdFiles, Player, Storage), shared by the host tests.

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "box_core/ports.hpp"

namespace sanja {

// SD card contents: folder path -> entries in the order the file system
// returns them (FAT directory order, not sorted). Folders at the root
// ("/bobo") also show up in the listing of "/", after the entries of
// folders["/"], if any.
class FakeSdFiles : public SdFiles {
public:
    std::vector<SdEntry> list(const std::string& folderPath) override {
        const auto it = folders.find(folderPath);
        std::vector<SdEntry> entries = it == folders.end() ? std::vector<SdEntry>{} : it->second;
        if (folderPath == "/") {
            for (const auto& [path, unused] : folders) {
                if (path.size() > 1 && path.find('/', 1) == std::string::npos) {
                    entries.push_back(SdEntry{path.substr(1), true});
                }
            }
        }
        return entries;
    }
    bool makeFolder(const std::string& folderPath) override {
        if (failWrites) return false;
        folders[folderPath];
        return true;
    }

    std::map<std::string, std::vector<SdEntry>> folders;
    bool failWrites = false;  // the card is write-protected or broken
};

// Records what the core told the Player, as readable strings.
class FakePlayer : public Player {
public:
    // "play /bobo/01.mp3" from the beginning, "play /bobo/01.mp3 @42000" at an offset.
    void play(const std::string& trackPath, std::uint32_t playId, std::uint32_t offsetMs) override {
        commands.push_back("play " + trackPath + (offsetMs == 0 ? "" : " @" + std::to_string(offsetMs)));
        lastPlayId = playId;
    }
    void pause() override { commands.push_back("pause"); }
    void resume() override { commands.push_back("resume"); }
    void stop() override { commands.push_back("stop"); }

    std::vector<std::string> commands;
    std::uint32_t lastPlayId = 0;
};

// Positions kept in memory, keyed by the Card's UID bytes. Outlives a
// BoxCore, so a test can simulate a power cycle with a new core.
class FakeStorage : public Storage {
public:
    std::optional<Position> loadPosition(const CardUid& card) override {
        const auto it = positions.find(key(card));
        if (it == positions.end()) return std::nullopt;
        return it->second;
    }
    void savePosition(const CardUid& card, const Position& position) override {
        positions[key(card)] = position;
        ++writes;
    }
    void erasePosition(const CardUid& card) override {
        positions.erase(key(card));
        ++writes;
    }

    static std::string key(const CardUid& card) {
        return std::string(reinterpret_cast<const char*>(card.data()), card.length());
    }

    std::map<std::string, Position> positions;
    int writes = 0;  // flash writes, to check that Positions are written sparingly

    // Configuration (Parent Accounts, sessions, Wi-Fi networks), kept as is.
    std::vector<ParentAccount> loadParentAccounts() override { return accounts; }
    void saveParentAccounts(const std::vector<ParentAccount>& a) override { accounts = a; }
    std::vector<Session> loadSessions() override { return sessions; }
    void saveSessions(const std::vector<Session>& s) override { sessions = s; }
    std::vector<WifiNetwork> loadWifiNetworks() override { return networks; }
    void saveWifiNetworks(const std::vector<WifiNetwork>& n) override { networks = n; }

    std::vector<ParentAccount> accounts;
    std::vector<Session> sessions;
    std::vector<WifiNetwork> networks;
};

}  // namespace sanja
