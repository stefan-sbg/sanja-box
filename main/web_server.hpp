#pragma once

#include <functional>
#include <vector>

#include <esp_err.h>
#include <esp_http_server.h>

#include "http_api/http_api.hpp"

// The box's web server on port 80:
// - /api/... goes to the HTTP API (through apiHandler, which serialises
//   access to the Box Core); uploads (firmware, SD files) stream their body through
//   the API's receiveBody outside that lock,
// - extra handlers (e.g. Spotify Connect's ZeroConf endpoint) for their paths,
// - everything else is the Web App, served gzipped from the app image
//   (components/web_app),
// - requests for foreign hosts (captive-portal probes on the setup access
//   point) are redirected to the Web App.
class WebServer {
public:
    using ApiHandler = std::function<sanja::HttpResponse(const sanja::HttpRequest&)>;

    // Starts the server; extraHandlers are matched before the Web App's files.
    esp_err_t start(ApiHandler apiHandler, const std::vector<httpd_uri_t>& extraHandlers = {});

private:
    static esp_err_t onApi(httpd_req_t* req);
    static esp_err_t onFile(httpd_req_t* req);

    ApiHandler apiHandler_;
    httpd_handle_t server_ = nullptr;
};
