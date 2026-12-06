#pragma once

#include <cstddef>
#include <string>

#include "box_core/box_core.hpp"

namespace sanja {

// A request to the HTTP API, as the web server received it.
struct HttpRequest {
    std::string method;  // "GET", "POST", ...
    std::string path;    // e.g. "/api/session", percent-encoded, with the query string if any
    std::string cookie;  // the Cookie header, empty if none
    // The body, either whole in body or, from the web server, as a stream in
    // bodySource (then body is empty). Upload routes read the stream piece
    // by piece; for every other route the HTTP API reads it into memory, up
    // to kMaxBodyBytes.
    std::string body;
    ByteSource* bodySource = nullptr;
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
// Routes may have path parameters ("/api/sd/folders/{}"), which reach the
// handler percent-decoded. A route that streams its body (an upload) gets it
// as a ByteSource and never holds it whole.
//
// Not thread-safe: the caller serialises access to the Box Core.
class HttpApi {
public:
    // Largest body of a route that does not stream (JSON).
    static constexpr std::size_t kMaxBodyBytes = 16384;  // a Cards import of 100 Cards fits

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
    HttpResponse getSd(const Call& call);
    HttpResponse createSdFolder(const Call& call);
    HttpResponse getSdFolder(const Call& call);
    HttpResponse deleteSdFolder(const Call& call);
    HttpResponse uploadSdFile(const Call& call);
    HttpResponse deleteSdFile(const Call& call);

    BoxCore& core_;
};

}  // namespace sanja
