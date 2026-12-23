#pragma once

#include <optional>
#include <string>

namespace sanja {

// Configuration the Parents set through the Web App: Parent Accounts, their
// sessions and the saved Wi-Fi networks.

// A Parent Account. The password is kept only as a salted hash.
struct ParentAccount {
    std::string name;
    std::string salt;
    std::string passwordHash;
};

// A logged-in Web App session of a Parent.
struct Session {
    std::string token;
    std::string parentName;
};

// A saved Wi-Fi network the box may join.
struct WifiNetwork {
    std::string ssid;
    std::string password;
};

// Outcome of creating the first Parent Account or logging in.
struct SessionResult {
    enum class Outcome {
        Ok,
        Invalid,           // name or password does not meet the rules
        AlreadySetUp,      // first run is over: a Parent Account exists
        WrongCredentials,  // no Parent Account with this name and password
    };
    Outcome outcome;
    std::string token;  // set when outcome is Ok
};

// Outcome of adding the second Parent Account.
enum class AddParentOutcome {
    Ok,
    Invalid,    // name or password does not meet the rules, or first run is not over
    Full,       // the box already has as many Parent Accounts as it allows
    NameTaken,  // a Parent Account with this name exists
};

// Outcome of deleting a Parent Account.
enum class DeleteParentOutcome {
    Ok,
    NotFound,    // no Parent Account with this name
    LastParent,  // the only Parent Account; only the button-combination reset removes it
};

enum class AddNetworkOutcome {
    Ok,
    Invalid,  // SSID or password does not meet the Wi-Fi rules
    Full,     // already as many networks saved as the box allows
};

enum class DeleteNetworkOutcome {
    Ok,
    NotFound,  // no network with this SSID is saved
};

// How the box is connected to Wi-Fi.
enum class NetworkState {
    NotConfigured,  // no network saved
    Connecting,     // looking for or joining a saved network
    Connected,      // joined a saved network
    Failed,         // could not join; keeps trying in the background
};

struct NetworkStatus {
    NetworkState state;
    bool setupAccessPointOpen;
};

// The connection to the Child's Spotify Account (ADR 0002): the Client ID of
// the Parent's Spotify developer app and, once connected, the refresh token.
struct SpotifyConnection {
    std::string clientId;
    std::string refreshToken;
};

// An access token for the Spotify Web API, as far as the box has one
// without asking Spotify: the token if it is still valid, else the refresh
// request to send to Spotify's accounts service. Neither while not connected.
struct SpotifyToken {
    std::optional<std::string> accessToken;
    std::optional<SpotifyConnection> refresh;
};

enum class SpotifyConnectionState {
    NotConfigured,  // no Client ID entered yet
    NotConnected,   // Client ID entered, no Spotify Account connected
    Connected,      // the box holds a refresh token
};

struct SpotifyStatus {
    std::string clientId;
    SpotifyConnectionState state;
};

// Outcome of starting to connect: the Spotify authorization page to open.
struct SpotifyAuthorization {
    enum class Outcome {
        Ok,
        NotConfigured,  // no Client ID entered yet
        Invalid,        // the box URL is not one the relay page can return to
    };
    Outcome outcome;
    std::string url;  // set when outcome is Ok
};

// Outcome of Spotify's answer, forwarded by the relay page.
enum class SpotifyCallbackOutcome {
    Connected,
    WrongState,  // no pending connection with this state (forged, reused or expired)
    Denied,      // the Parent cancelled at Spotify
    Failed,      // Spotify rejected the code, or could not be reached
};

// How the box's connection to its Spotify Bridge is doing, while paired.
enum class BridgeConnection {
    Connecting,    // looking for the bridge or talking to it for the first time
    Unreachable,   // not found in the home network, or it does not answer
    WrongCode,     // the bridge has another Pairing Code
    Incompatible,  // the bridge speaks another version of the link
    NotLoggedIn,   // connected; the bridge is not logged in to Spotify
    Ready,         // connected, and the bridge is logged in to Spotify
};

// The same as a Parent sees it: with NotPaired while no code was entered.
enum class BridgeState { NotPaired, Connecting, Unreachable, WrongCode, Incompatible, NotLoggedIn, Ready };

}  // namespace sanja
