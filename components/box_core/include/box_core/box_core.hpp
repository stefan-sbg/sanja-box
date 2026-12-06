#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "box_core/card.hpp"
#include "box_core/configuration.hpp"
#include "box_core/events.hpp"
#include "box_core/ports.hpp"
#include "box_core/sd.hpp"
#include "box_core/settings.hpp"

namespace sanja {

// The hardware-independent box: events go in through handle(), commands come
// out through the ports. All behaviour lives behind this facade.
class BoxCore {
public:
    struct Ports {
        LedPort& led;
        Clock& clock;
        SdFiles& sdFiles;
        Player& player;
        AudioOutput& audioOutput;
        Storage& storage;
        NetworkPort& network;
        Crypto& crypto;
    };

    // knownCards seeds the Card Registry. The configuration (Parent
    // Accounts, sessions, Wi-Fi networks) is loaded from Storage.
    BoxCore(Ports ports, std::vector<Card> knownCards, Settings settings = {});
    ~BoxCore();
    BoxCore(const BoxCore&) = delete;
    BoxCore& operator=(const BoxCore&) = delete;

    void handle(const Event& event);

    // --- Configuration input (from the HTTP API) ---

    // Parent Accounts and sessions.
    // First run: no Parent Account exists yet.
    bool isFirstRun() const;
    // Creates the first Parent Account and logs it in; only during first run.
    SessionResult createFirstParent(const std::string& name, const std::string& password);
    SessionResult login(const std::string& name, const std::string& password);
    void logout(const std::string& token);
    // The name of the Parent the session belongs to, or nothing if the token
    // is not a valid session.
    std::optional<std::string> parentOfSession(const std::string& token) const;

    // Wi-Fi.
    AddNetworkOutcome addNetwork(const std::string& ssid, const std::string& password);
    std::vector<std::string> savedNetworks() const;
    NetworkStatus networkStatus() const;

    // SD Folders: the folders at the SD card's root.
    // All SD Folders in file-name order.
    std::vector<SdFolderSummary> sdFolders();
    // The visible files of an SD Folder, by name, in file-name order;
    // nothing if there is no such folder.
    std::optional<std::vector<std::string>> sdFolderFiles(const std::string& folder);
    // Creates an empty SD Folder.
    SdOutcome createSdFolder(const std::string& folder);
    // Writes an uploaded MP3 into an SD Folder as it arrives, without holding
    // it in memory whole. Never replaces an existing file; an upload that
    // breaks off leaves no file behind. Holds no reference into the core's
    // state across content.read(), so while it waits for bytes the caller
    // may let other calls into the core run (Cards, buttons, playback).
    SdOutcome uploadSdFile(const std::string& folder, const std::string& file, ByteSource& content);
    // Free space on the SD card in bytes.
    std::uint64_t sdFreeBytes();
    // Delete a visible file of an SD Folder, or an SD Folder with everything
    // in it. If the Content playing or paused is that folder, playback stops
    // first; the Card continues at its Position when placed again.
    SdOutcome deleteSdFile(const std::string& folder, const std::string& file);
    SdOutcome deleteSdFolder(const std::string& folder);
    // Whether a Card with this Content would play nothing: an SD Folder that
    // does not exist (any more) or holds no tracks. Such a Card is broken.
    bool isContentMissing(const Content& content);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace sanja
