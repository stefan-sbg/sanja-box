#pragma once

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

enum class AddNetworkOutcome {
    Ok,
    Invalid,  // SSID or password does not meet the Wi-Fi rules
    Full,     // already as many networks saved as the box allows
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

}  // namespace sanja
