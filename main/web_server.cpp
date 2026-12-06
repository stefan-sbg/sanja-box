#include "web_server.hpp"

#include <cstdio>
#include <cstring>
#include <string>

#include <esp_littlefs.h>
#include <esp_log.h>

namespace {

constexpr const char* kTag = "web_server";
constexpr const char* kWebRoot = "/www";
constexpr const char* kPartition = "littlefs";
constexpr const char* kHostname = "sanja-box.local";
constexpr const char* kAccessPointUrl = "http://192.168.4.1/";
constexpr std::size_t kMaxApiBody = 16384;  // a Cards import of 100 Cards fits
constexpr std::size_t kChunk = 2048;

std::string header(httpd_req_t* req, const char* name) {
    const std::size_t length = httpd_req_get_hdr_value_len(req, name);
    if (length == 0) return "";
    std::string value(length + 1, '\0');
    if (httpd_req_get_hdr_value_str(req, name, value.data(), value.size()) != ESP_OK) return "";
    value.resize(length);
    return value;
}

const char* statusLine(int status) {
    switch (status) {
        case 200: return "200 OK";
        case 201: return "201 Created";
        case 204: return "204 No Content";
        case 302: return "302 Found";
        case 400: return "400 Bad Request";
        case 401: return "401 Unauthorized";
        case 404: return "404 Not Found";
        case 409: return "409 Conflict";
        case 413: return "413 Payload Too Large";
        default: return "500 Internal Server Error";
    }
}

const char* methodName(int method) {
    switch (method) {
        case HTTP_GET: return "GET";
        case HTTP_POST: return "POST";
        case HTTP_PUT: return "PUT";
        case HTTP_DELETE: return "DELETE";
        default: return "OTHER";
    }
}

const char* contentType(const std::string& path) {
    auto endsWith = [&](const char* suffix) {
        const std::size_t n = std::strlen(suffix);
        return path.size() >= n && path.compare(path.size() - n, n, suffix) == 0;
    };
    if (endsWith(".html")) return "text/html; charset=utf-8";
    if (endsWith(".js")) return "text/javascript";
    if (endsWith(".css")) return "text/css";
    if (endsWith(".svg")) return "image/svg+xml";
    if (endsWith(".png")) return "image/png";
    if (endsWith(".json") || endsWith(".webmanifest")) return "application/manifest+json";
    return "application/octet-stream";
}

// Requests for our own name or an IP address are for the Web App. Anything
// else (captive.apple.com, ...) comes through the captive-portal DNS.
bool isForeignHost(std::string host) {
    host = host.substr(0, host.find(':'));
    if (host.empty() || host == kHostname) return false;
    return host.find_first_not_of("0123456789.") != std::string::npos;
}

esp_err_t redirect(httpd_req_t* req, const char* location) {
    httpd_resp_set_status(req, statusLine(302));
    httpd_resp_set_hdr(req, "Location", location);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, nullptr, 0);
}

}  // namespace

esp_err_t WebServer::start(ApiHandler apiHandler, const std::vector<httpd_uri_t>& extraHandlers) {
    apiHandler_ = std::move(apiHandler);

    esp_vfs_littlefs_conf_t fs = {};
    fs.base_path = kWebRoot;
    fs.partition_label = kPartition;
    fs.format_if_mount_failed = false;  // the image comes from the build (webapp/dist)
    fs.read_only = true;
    esp_err_t err = esp_vfs_littlefs_register(&fs);
    if (err != ESP_OK) ESP_LOGE(kTag, "Web App partition not mounted: %s", esp_err_to_name(err));

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.uri_match_fn = httpd_uri_match_wildcard;
    // Password hashing, JSON and the TLS request to Spotify's accounts
    // service (connecting Spotify) run in this task.
    config.stack_size = 12288;
    config.max_open_sockets = 7;
    config.lru_purge_enable = true;  // phones keep idle connections open
    config.max_uri_handlers = 8 + extraHandlers.size();
    err = httpd_start(&server_, &config);
    if (err != ESP_OK) return err;

    for (const httpd_method_t method : {HTTP_GET, HTTP_POST, HTTP_PUT, HTTP_DELETE}) {
        const httpd_uri_t api = {.uri = "/api/*", .method = method, .handler = &WebServer::onApi, .user_ctx = this};
        httpd_register_uri_handler(server_, &api);
    }
    for (const httpd_uri_t& handler : extraHandlers) httpd_register_uri_handler(server_, &handler);
    const httpd_uri_t files = {.uri = "/*", .method = HTTP_GET, .handler = &WebServer::onFile, .user_ctx = this};
    httpd_register_uri_handler(server_, &files);
    return ESP_OK;
}

esp_err_t WebServer::onApi(httpd_req_t* req) {
    auto* self = static_cast<WebServer*>(req->user_ctx);
    sanja::HttpResponse response;

    if (req->content_len > kMaxApiBody) {
        response.status = 413;
        response.body = R"({"error":"too-large"})";
    } else {
        sanja::HttpRequest request;
        request.method = methodName(req->method);
        request.path = req->uri;
        request.cookie = header(req, "Cookie");
        request.body.resize(req->content_len);
        std::size_t received = 0;
        while (received < req->content_len) {
            const int n = httpd_req_recv(req, request.body.data() + received, req->content_len - received);
            if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
            if (n <= 0) return ESP_FAIL;
            received += n;
        }
        response = self->apiHandler_(request);
    }

    httpd_resp_set_status(req, statusLine(response.status));
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (!response.setCookie.empty()) httpd_resp_set_hdr(req, "Set-Cookie", response.setCookie.c_str());
    if (!response.location.empty()) httpd_resp_set_hdr(req, "Location", response.location.c_str());
    if (response.body.empty()) return httpd_resp_send(req, nullptr, 0);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, response.body.data(), response.body.size());
}

esp_err_t WebServer::onFile(httpd_req_t* req) {
    if (isForeignHost(header(req, "Host"))) return redirect(req, kAccessPointUrl);

    std::string path = req->uri;
    path = path.substr(0, path.find('?'));
    if (path == "/") path = "/index.html";
    if (path.find("..") != std::string::npos) return redirect(req, "/");

    const std::string file = std::string(kWebRoot) + path + ".gz";
    FILE* f = std::fopen(file.c_str(), "rb");
    if (f == nullptr && path == "/index.html") {
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Web App missing: flash the LittleFS image");
    }
    if (f == nullptr) return redirect(req, "/");  // unknown page: the Web App has only one

    httpd_resp_set_type(req, contentType(path));
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    // Built assets carry a content hash in their name and never change.
    httpd_resp_set_hdr(req, "Cache-Control",
                       path.rfind("/assets/", 0) == 0 ? "public, max-age=31536000, immutable" : "no-cache");

    char chunk[kChunk];
    std::size_t n;
    esp_err_t err = ESP_OK;
    while (err == ESP_OK && (n = std::fread(chunk, 1, sizeof(chunk), f)) > 0) {
        err = httpd_resp_send_chunk(req, chunk, n);
    }
    std::fclose(f);
    if (err != ESP_OK) return err;
    return httpd_resp_send_chunk(req, nullptr, 0);
}
