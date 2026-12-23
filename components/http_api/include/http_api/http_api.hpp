#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "box_core/box_core.hpp"
#include "box_core/firmware_update.hpp"

namespace sanja {

// A request to the HTTP API, as the web server received it.
struct HttpRequest {
    std::string method;  // "GET", "POST", ...
    std::string path;    // e.g. "/api/session", percent-encoded, with the query string if any
    std::string cookie;  // the Cookie header, empty if none
    std::string body;
    // Uploads (see HttpApi::streamsBody): the body's length; the body itself
    // is not in `body` but comes later through HttpResponse::receiveBody.
    std::size_t contentLength = 0;
};

// The answer to send back. body is JSON, or empty for no body.
struct HttpResponse {
    int status = 500;
    std::string body;
    std::string setCookie;  // the Set-Cookie header, empty if none
    // Set when an upload was accepted and its body is still to come: call it
    // with the body as a stream, outside the core lock (it does not touch the
    // Box Core), and send what it returns instead of this response.
    std::function<HttpResponse(ByteSource& body)> receiveBody;
    std::string location;   // the Location header of a redirect, empty if none
};

// The HTTP API: a thin JSON adapter over the Box Core's configuration input.
// It owns no state and no rules beyond HTTP itself: routing, JSON, the
// session cookie and "every call except session and first run needs a
// session" (the Spotify callback is authenticated by its state instead).
// The contract it fulfils is api/contract.json.
//
// Not thread-safe: the caller serialises access to the Box Core.
class HttpApi {
public:
    // firmware: where firmware uploads go; without it they are not found.
    explicit HttpApi(BoxCore& core, FirmwareUpdate* firmware = nullptr) : core_(core), firmware_(firmware) {}

    HttpResponse handle(const HttpRequest& request);

    // Is this request an upload, whose body the web server must not read
    // into memory but stream (HttpRequest::contentLength, receiveBody)?
    static bool streamsBody(const std::string& method, const std::string& path);

    struct Call;

private:
    struct Route;
    // The route table: which resource answers a method and path, and what
    // the route's "{}" segments matched, percent-decoded (into params,
    // unless it is null).
    static const Route* findRoute(const std::string& method, const std::string& path,
                                  std::vector<std::string>* params);

    // Resources; the route table in findRoute() maps requests to them.
    HttpResponse getSession(const Call& call);
    HttpResponse login(const Call& call);
    HttpResponse logout(const Call& call);
    HttpResponse firstRun(const Call& call);
    HttpResponse getWifi(const Call& call);
    HttpResponse addNetwork(const Call& call);
    HttpResponse deleteNetwork(const Call& call);
    HttpResponse getParents(const Call& call);
    HttpResponse addParent(const Call& call);
    HttpResponse deleteParent(const Call& call);
    HttpResponse getStatus(const Call& call);
    HttpResponse getSettings(const Call& call);
    HttpResponse putSettings(const Call& call);
    HttpResponse getSpotify(const Call& call);
    HttpResponse setSpotifyClientId(const Call& call);
    HttpResponse authorizeSpotify(const Call& call);
    HttpResponse spotifyCallback(const Call& call);
    HttpResponse disconnectSpotify(const Call& call);
    HttpResponse getSpotifyToken(const Call& call);
    HttpResponse getBridge(const Call& call);
    HttpResponse pairBridge(const Call& call);
    HttpResponse unpairBridge(const Call& call);
    HttpResponse getCards(const Call& call);
    HttpResponse putCard(const Call& call);
    HttpResponse deleteCard(const Call& call);
    HttpResponse getLearning(const Call& call);
    HttpResponse startLearning(const Call& call);
    HttpResponse stopLearning(const Call& call);
    HttpResponse exportCards(const Call& call);
    HttpResponse importCards(const Call& call);
    HttpResponse getSdFolders(const Call& call);
    HttpResponse getFirmware(const Call& call);
    HttpResponse uploadFirmware(const Call& call);
    HttpResponse getSd(const Call& call);
    HttpResponse createSdFolder(const Call& call);
    HttpResponse getSdFolder(const Call& call);
    HttpResponse deleteSdFolder(const Call& call);
    HttpResponse uploadSdFile(const Call& call);
    HttpResponse deleteSdFile(const Call& call);

    BoxCore& core_;
    FirmwareUpdate* firmware_;
};

}  // namespace sanja
