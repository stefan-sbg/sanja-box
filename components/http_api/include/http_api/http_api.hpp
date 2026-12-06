#pragma once

#include <string>

#include "box_core/box_core.hpp"

namespace sanja {

// A request to the HTTP API, as the web server received it.
struct HttpRequest {
    std::string method;  // "GET", "POST", ...
    std::string path;    // e.g. "/api/session", with the query string if any
    std::string cookie;  // the Cookie header, empty if none
    std::string body;
};

// The answer to send back. body is JSON, or empty for no body.
struct HttpResponse {
    int status = 500;
    std::string body;
    std::string setCookie;  // the Set-Cookie header, empty if none
    std::string location;   // the Location header of a redirect, empty if none
};

// The HTTP API: a thin JSON adapter over the Box Core's configuration input.
// It owns no state and no rules beyond HTTP itself: routing, JSON, the
// session cookie and "every call except session and first-run needs a
// login" (the Spotify callback is authenticated by its state instead). The contract it fulfils is api/contract.json.
//
// Not thread-safe: the caller serialises access to the Box Core.
class HttpApi {
public:
    explicit HttpApi(BoxCore& core) : core_(core) {}

    HttpResponse handle(const HttpRequest& request);

    struct Call;

private:
    // Resources; the route table in handle() maps requests to them.
    HttpResponse getSession(const Call& call);
    HttpResponse login(const Call& call);
    HttpResponse logout(const Call& call);
    HttpResponse firstRun(const Call& call);
    HttpResponse getWifi(const Call& call);
    HttpResponse addNetwork(const Call& call);
    HttpResponse getParents(const Call& call);
    HttpResponse addParent(const Call& call);
    HttpResponse getStatus(const Call& call);
    HttpResponse getSettings(const Call& call);
    HttpResponse putSettings(const Call& call);
    HttpResponse getSpotify(const Call& call);
    HttpResponse setSpotifyClientId(const Call& call);
    HttpResponse authorizeSpotify(const Call& call);
    HttpResponse spotifyCallback(const Call& call);
    HttpResponse disconnectSpotify(const Call& call);
    HttpResponse getCards(const Call& call);
    HttpResponse putCard(const Call& call);
    HttpResponse deleteCard(const Call& call);
    HttpResponse getLearning(const Call& call);
    HttpResponse startLearning(const Call& call);
    HttpResponse stopLearning(const Call& call);
    HttpResponse exportCards(const Call& call);
    HttpResponse importCards(const Call& call);
    HttpResponse getSdFolders(const Call& call);

    BoxCore& core_;
};

}  // namespace sanja
