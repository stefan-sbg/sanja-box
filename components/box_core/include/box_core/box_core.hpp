#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "box_core/card.hpp"
#include "box_core/configuration.hpp"
#include "box_core/events.hpp"
#include "box_core/ports.hpp"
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
        // Spotify's accounts service; without it, connecting always fails.
        SpotifyAccounts* spotifyAccounts = nullptr;
        // The box's Spotify Connect receiver and the Spotify Web API; without
        // them, Cards with a Spotify Context flash red.
        SpotifyReceiver* spotifyReceiver = nullptr;
        SpotifyWebApi* spotifyWebApi = nullptr;
    };

    // The Cards and the configuration (Parent Accounts, sessions, Wi-Fi
    // networks) are loaded from Storage. knownCards are added to the stored
    // Cards as if they were stored (tests set up Cards this way; the firmware
    // passes none).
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
    // block for a token request.
    std::optional<std::string> spotifyAccessToken();
    // The same without blocking, for tasks that must not hold the core
    // while Spotify answers (the Spotify Web API adapter): a valid access
    // token, or else the refresh request to send to Spotify's accounts
    // service themselves, handing the answer back with
    // spotifyRefreshAnswered(). Nothing to refresh when not connected.
    std::optional<std::string> spotifyValidAccessToken() const;
    std::optional<SpotifyConnection> spotifyRefreshRequest() const;
    // Ignored if the connection has changed since the request was taken.
    void spotifyRefreshAnswered(const SpotifyConnection& request, const SpotifyTokenGrant& grant);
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

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace sanja
