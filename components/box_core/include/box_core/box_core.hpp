#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "box_core/card.hpp"
#include "box_core/configuration.hpp"
#include "box_core/events.hpp"
#include "box_core/keep_awake.hpp"
#include "box_core/now_playing.hpp"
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
        // Optional: without a Power port the box never switches itself off.
        Power* power = nullptr;
        // Optional: without Spotify, connecting the Child's Spotify Account
        // fails and Cards with a Spotify Context flash red.
        std::optional<SpotifyPorts> spotify = std::nullopt;
        // Optional: only a box built for the Spotify Bridge has it.
        BridgePort* bridge = nullptr;
    };

    // The Cards and the configuration (Parent Accounts, sessions, Wi-Fi
    // networks) are loaded from Storage. knownCards are added to the stored
    // Cards as if they were stored (tests set up Cards this way; the firmware
    // passes none). The Settings are loaded from Storage too; settings are
    // the defaults until a Parent saves others.
    BoxCore(Ports ports, std::vector<Card> knownCards, Settings settings = {});
    ~BoxCore();
    BoxCore(const BoxCore&) = delete;
    BoxCore& operator=(const BoxCore&) = delete;

    void handle(const Event& event);

    // What the box is doing ("Jetzt" in the Web App).
    NowPlaying nowPlaying() const;

    // --- Configuration input (from the HTTP API) ---

    // Parent Accounts and sessions.
    // First run: no Parent Account exists yet.
    bool isFirstRun() const;
    // Creates the first Parent Account and logs it in; only during first run.
    SessionResult createFirstParent(const std::string& name, const std::string& password);
    SessionResult login(const std::string& name, const std::string& password);
    void logout(const std::string& token);
    // Adds another Parent Account with the same rights (at most two in all).
    AddParentOutcome addParent(const std::string& name, const std::string& password);
    // Deletes a Parent Account (another's or one's own) and ends all of its
    // sessions at once. The last Parent Account cannot be deleted.
    DeleteParentOutcome deleteParent(const std::string& name);
    // The names of the Parent Accounts, oldest first.
    std::vector<std::string> parentNames() const;
    // The name of the Parent the session belongs to, or nothing if the token
    // is not a valid session.
    std::optional<std::string> parentOfSession(const std::string& token) const;
    // A Parent uses the Web App with this session: the same as
    // parentOfSession(), and a valid session restarts the idle time, so the
    // box does not switch itself off while a Parent works in the Web App.
    std::optional<std::string> useSession(const std::string& token);
    // Holds off auto-off while the returned object lives, for Parent work
    // outside the core such as a firmware upload. Safe to release from any
    // task.
    KeepAwake keepAwake();

    // Wi-Fi.
    AddNetworkOutcome addNetwork(const std::string& ssid, const std::string& password);
    // Forgets a saved network. The box leaves it if connected to it and
    // joins the strongest remaining one; with none left, it opens the setup
    // access point as on a fresh box. The setup access point closes after
    // 10 minutes without a Parent using the Web App (useSession(), first
    // run, logging in), however it was opened.
    DeleteNetworkOutcome deleteNetwork(const std::string& ssid);
    std::vector<std::string> savedNetworks() const;
    NetworkStatus networkStatus() const;

    // Settings ("Einstellungen").
    Settings settings() const;
    // Validates the Settings, saves them and applies them at once.
    UpdateSettingsOutcome updateSettings(const Settings& settings);
    // The battery's charge, 0..100 per cent; nothing before the first
    // measurement.
    std::optional<std::uint8_t> batteryPercent() const;
    // Whether the box has Spotify at all (Ports::spotify; a firmware built
    // without CONFIG_SANJA_SPOTIFY has not). Without it no Card can be
    // assigned a Spotify Context; imported ones are kept and flash red.
    bool spotifyAvailable() const;
    // The Child's Spotify Account (ADR 0002).
    // Sets the Client ID of the Parent's Spotify developer app (32 hex
    // digits); false if malformed. Another Client ID disconnects.
    bool setSpotifyClientId(const std::string& clientId);
    SpotifyStatus spotifyStatus() const;
    // The redirect URI to register in the Spotify developer app.
    std::string spotifyRedirectUri() const;
    // Starts connecting: the Spotify authorization page to open. boxUrl is
    // the origin the Web App runs at ("http://sanja-box.local"), so the relay
    // page can return there; empty for the default.
    SpotifyAuthorization startSpotifyAuthorization(const std::string& boxUrl);
    // Spotify's answer from the relay page. Authenticated by the single-use
    // state alone, not by a session: an empty code means the Parent
    // cancelled or Spotify reported an error.
    SpotifyCallbackOutcome finishSpotifyAuthorization(const std::string& state, const std::string& code);
    // Forgets the tokens; the Client ID stays.
    void disconnectSpotify();
    // A valid access token for the Spotify Web API, refreshed when it has
    // expired; nothing if not connected or Spotify cannot be reached. May
    // block for a token request (the Web App asks for it).
    std::optional<std::string> spotifyAccessToken();
    // The same without blocking, for tasks that must not hold the core
    // while Spotify answers (the Spotify Web API adapter): a valid access
    // token, or else the refresh request to send to Spotify's accounts
    // service themselves, handing the answer back with
    // spotifyRefreshAnswered().
    SpotifyToken spotifyToken() const;
    // Ignored if the connection has changed since the request was taken.
    void spotifyRefreshAnswered(const SpotifyConnection& request, const SpotifyTokenGrant& grant);
    // The Spotify Bridge (ADR 0005).
    // Whether the box is built for it (Ports::bridge).
    bool bridgeAvailable() const;
    // Nothing while the box is not paired with a bridge.
    std::optional<BridgeConnection> bridgeConnection() const;
    // Days until the bridge's Soloist expires, 0 once it has; nothing while
    // that is unknown, for example without a connection.
    std::optional<int> bridgeSoloistDaysLeft() const;
    // Pairs with the bridge that has this Pairing Code, instead of any
    // other: keeps the code and connects. Case, spaces and dashes in the
    // code do not matter; false if it is malformed. Whether the bridge
    // accepts the code shows in bridgeConnection().
    bool pairBridge(const std::string& typedCode);
    // Disconnects and forgets the code.
    void unpairBridge();
    // Cards.
    // Every known Card, in the order they were added, and whether its
    // Content is missing. Reads the SD card.
    std::vector<CardStatus> cards();
    // "Card hinzufügen": the next Card placed is held for assigning and does
    // not play. Learning ends when that Card is saved, when it is stopped,
    // or after 5 minutes.
    void startLearning();
    void stopLearning();
    LearningStatus learning() const;
    // Assigns, renames or reassigns a Card. A Card that gets different
    // Content starts it from the beginning (its Position is discarded).
    CardChange saveCard(const Card& card);
    // Forgets the Card and its Position; false if the box did not know it.
    bool deleteCard(const CardUid& uid);
    // Saves these Cards (e.g. from an export) next to the known ones, as
    // saveCard does; all or nothing.
    CardChange importCards(const std::vector<Card>& cards);
    // The SD Folders a Card can play: folders on the SD card that hold MP3
    // files, as absolute paths in file-name order.
    std::vector<std::string> sdFolders();

    // The SD section: the folders at the SD card's root, as Parents manage
    // them, named without the leading "/" ("Bobo" for "/Bobo").
    // All of them in file-name order, also empty ones.
    std::vector<SdFolderSummary> sdFolderSummaries();
    // The visible files of an SD Folder, by name, in file-name order;
    // nothing if there is no such folder.
    std::optional<std::vector<std::string>> sdFolderFiles(const std::string& folder);
    // Creates an empty SD Folder.
    SdOutcome createSdFolder(const std::string& folder);
    // Accepts an upload of an MP3 of size bytes into an SD Folder, on its
    // name and size alone; its body then goes through the returned SdUpload,
    // outside the core, which keeps the box awake. Never replaces an existing
    // file.
    SdUploadStart startSdUpload(const std::string& folder, const std::string& file, std::size_t size);
    // Free space on the SD card in bytes.
    std::uint64_t sdFreeBytes();
    // Delete a visible file of an SD Folder, or an SD Folder with everything
    // in it. If the Content playing or paused is that folder, playback stops
    // first; the Card continues at its Position when placed again. A Card
    // whose folder is gone shows as missing its Content in cards().
    SdOutcome deleteSdFile(const std::string& folder, const std::string& file);
    SdOutcome deleteSdFolder(const std::string& folder);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace sanja
