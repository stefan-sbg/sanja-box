#pragma once

// Fakes for the playback ports (SdFiles, Player, Storage), shared by the host tests.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "box_core/ports.hpp"

namespace sanja {

// SD card contents: folder path -> entries in the order the file system
// returns them (FAT directory order, not sorted). Folders at the root
// ("/bobo") also show up in the listing of "/", after the entries of
// folders["/"], if they are not listed there already.
class FakeSdFiles : public SdFiles {
public:
    std::vector<SdEntry> list(const std::string& folderPath) override {
        const auto it = folders.find(folderPath);
        std::vector<SdEntry> entries = it == folders.end() ? std::vector<SdEntry>{} : it->second;
        if (folderPath == "/") {
            for (const auto& [path, unused] : folders) {
                const std::string name = path.substr(1);
                const bool listed = std::any_of(entries.begin(), entries.end(),
                                                [&](const SdEntry& e) { return e.name == name; });
                if (path.size() > 1 && path.find('/', 1) == std::string::npos && !listed) {
                    entries.push_back(SdEntry{name, true});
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
    std::unique_ptr<SdFileWriter> createFile(const std::string& filePath) override {
        return std::make_unique<Writer>(*this, filePath);
    }
    std::uint64_t freeBytes() override { return free; }
    bool remove(const std::string& path) override {
        if (failWrites) return false;
        if (onRemove) onRemove(path);
        removed.push_back(path);
        // The folder with its subfolders, or the file, and its parent's entry.
        for (auto it = folders.begin(); it != folders.end();) {
            const bool inside = it->first == path || it->first.rfind(path + "/", 0) == 0;
            it = inside ? folders.erase(it) : std::next(it);
        }
        const std::size_t slash = path.rfind('/');
        const auto parent = folders.find(slash == 0 ? "/" : path.substr(0, slash));
        if (parent != folders.end()) {
            const std::string name = path.substr(slash + 1);
            auto& entries = parent->second;
            entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const SdEntry& e) { return e.name == name; }),
                          entries.end());
        }
        contents.erase(path);
        return true;
    }

    std::map<std::string, std::vector<SdEntry>> folders;
    std::map<std::string, std::string> contents;  // file path -> bytes, of files written through createFile()
    std::uint64_t free = 1ull << 32;
    bool failWrites = false;  // the card is write-protected or broken
    int writes = 0;           // write() calls on all writers
    int discarded = 0;        // writers destroyed without finish()
    std::vector<std::string> removed;                  // paths passed to remove()
    std::function<void(const std::string&)> onRemove;  // called before a path is removed

private:
    class Writer : public SdFileWriter {
    public:
        Writer(FakeSdFiles& sd, std::string path) : sd_(sd), path_(std::move(path)) {}
        ~Writer() override {
            if (!finished_) ++sd_.discarded;
        }
        bool write(const char* data, std::size_t size) override {
            ++sd_.writes;
            if (sd_.failWrites) return false;
            bytes_.append(data, size);
            return true;
        }
        bool finish() override {
            if (sd_.failWrites) return false;
            const std::size_t slash = path_.rfind('/');
            sd_.folders[path_.substr(0, slash)].push_back(SdEntry{path_.substr(slash + 1), false});
            sd_.contents[path_] = bytes_;
            finished_ = true;
            return true;
        }

    private:
        FakeSdFiles& sd_;
        std::string path_;
        std::string bytes_;
        bool finished_ = false;
    };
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

    // Cards, kept as is.
    std::vector<Card> loadCards() override { return cards; }
    void saveCards(const std::vector<Card>& c) override { cards = c; }
    std::vector<Card> cards;

    // Configuration (Parent Accounts, sessions, Wi-Fi networks), kept as is.
    std::vector<ParentAccount> loadParentAccounts() override { return accounts; }
    void saveParentAccounts(const std::vector<ParentAccount>& a) override { accounts = a; }
    std::vector<Session> loadSessions() override { return sessions; }
    void saveSessions(const std::vector<Session>& s) override { sessions = s; }
    std::vector<WifiNetwork> loadWifiNetworks() override { return networks; }
    void saveWifiNetworks(const std::vector<WifiNetwork>& n) override { networks = n; }

    std::optional<Settings> loadSettings() override { return settings; }
    void saveSettings(const Settings& s) override {
        settings = s;
        ++settingsWrites;
    }

    std::vector<ParentAccount> accounts;
    std::vector<Session> sessions;
    std::vector<WifiNetwork> networks;
    std::optional<Settings> settings;
    int settingsWrites = 0;

    SpotifyConnection loadSpotifyConnection() override { return spotify; }
    void saveSpotifyConnection(const SpotifyConnection& c) override { spotify = c; }

    SpotifyConnection spotify;

    std::string loadBridgeCode() override { return bridgeCode; }
    void saveBridgeCode(const std::string& code) override { bridgeCode = code; }

    std::string bridgeCode;
};

}  // namespace sanja
