#include "bridge_client.hpp"

#include <algorithm>
#include <cerrno>
#include <optional>

#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_vfs_eventfd.h>
#include <fcntl.h>
#include <mdns.h>
#include <unistd.h>

namespace {

constexpr const char* kTag = "bridge";
constexpr const char* kServiceType = "_sanja-bridge";
constexpr std::uint32_t kSearchMs = 3000;
constexpr std::size_t kMaxBridges = 4;
constexpr int kConnectTimeoutS = 3;
constexpr int kSendTimeoutS = 5;
constexpr int kReceiveWaitMs = 200;  // then heartbeats and a changed pairing get their turn
constexpr std::size_t kReceiveBytes = 4096;
constexpr TickType_t kIdleWait = pdMS_TO_TICKS(500);

std::uint32_t nowMs() { return static_cast<std::uint32_t>(esp_timer_get_time() / 1000); }

// A TCP socket, closed at the end of the scope.
class Socket {
public:
    Socket() : fd_(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)) {}
    ~Socket() {
        if (fd_ >= 0) close(fd_);
    }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    // lwIP's own timeout for connecting is over a minute, so do not block.
    bool connectTo(const sockaddr_in& address) {
        if (fd_ < 0) return false;
        const int flags = fcntl(fd_, F_GETFL, 0);
        fcntl(fd_, F_SETFL, flags | O_NONBLOCK);
        if (connect(fd_, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
            if (errno != EINPROGRESS) return false;
            fd_set writable;
            FD_ZERO(&writable);
            FD_SET(fd_, &writable);
            timeval timeout{kConnectTimeoutS, 0};
            if (select(fd_ + 1, nullptr, &writable, nullptr, &timeout) != 1) return false;
            int error = 0;
            socklen_t length = sizeof(error);
            if (getsockopt(fd_, SOL_SOCKET, SO_ERROR, &error, &length) != 0 || error != 0) return false;
        }
        fcntl(fd_, F_SETFL, flags);
        const timeval sendWait{kSendTimeoutS, 0};
        const int on = 1;
        return setsockopt(fd_, SOL_SOCKET, SO_SNDTIMEO, &sendWait, sizeof(sendWait)) == 0 &&
               setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on)) == 0;
    }

    bool sendAll(const std::string& data) {
        std::size_t sent = 0;
        while (sent < data.size()) {
            const int n = send(fd_, data.data() + sent, data.size() - sent, 0);
            if (n <= 0) return false;
            sent += n;
        }
        return true;
    }

    // The number of bytes received, 0 if none came for a while or something
    // was written to wakeFd, -1 if the connection is over.
    int receive(std::uint8_t* buffer, std::size_t capacity, int wakeFd) {
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(fd_, &readable);
        if (wakeFd >= 0) FD_SET(wakeFd, &readable);
        timeval timeout{0, kReceiveWaitMs * 1000};
        const int ready = select(std::max(fd_, wakeFd) + 1, &readable, nullptr, nullptr, &timeout);
        if (ready < 0) return -1;
        if (ready > 0 && wakeFd >= 0 && FD_ISSET(wakeFd, &readable)) {
            std::uint64_t wakes;
            read(wakeFd, &wakes, sizeof(wakes));
        }
        if (ready == 0 || !FD_ISSET(fd_, &readable)) return 0;
        const int n = recv(fd_, buffer, capacity, MSG_DONTWAIT);
        if (n > 0) return n;
        return n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -1;
    }

private:
    int fd_;
};

const char* nameOf(sanja::LinkEnd end) {
    switch (end) {
        case sanja::LinkEnd::NotFound: return "not found";
        case sanja::LinkEnd::Lost: return "connection lost";
        case sanja::LinkEnd::WrongCode: return "wrong code";
        case sanja::LinkEnd::Incompatible: return "it speaks another version of the link";
        case sanja::LinkEnd::TooManyAttempts: return "too many attempts, waiting";
    }
    return "?";
}

}  // namespace

esp_err_t BridgeClient::start(std::function<void()> onOpened) {
    onOpened_ = std::move(onOpened);
    esp_vfs_eventfd_config_t eventfds = ESP_VFS_EVENTD_CONFIG_DEFAULT();
    eventfds.max_fds = 1;
    // Without it commands just wait for up to kReceiveWaitMs.
    if (esp_vfs_eventfd_register(&eventfds) == ESP_OK) wakeFd_ = eventfd(0, 0);
    if (wakeFd_ < 0) ESP_LOGW(kTag, "no eventfd");
    // JSON, HMAC and mDNS queries; no TLS.
    return xTaskCreatePinnedToCore(&BridgeClient::taskEntry, "bridge", 6144, this, 3, &task_, 0) == pdPASS
               ? ESP_OK
               : ESP_ERR_NO_MEM;
}

void BridgeClient::wake() {
    const std::uint64_t one = 1;
    if (wakeFd_ >= 0) write(wakeFd_, &one, sizeof(one));
}

void BridgeClient::connect(const std::string& code) { setCode(code); }

void BridgeClient::disconnect() { setCode(""); }

void BridgeClient::setCode(const std::string& code) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        code_ = code;
        ++generation_;
        keeper_.start(nowMs());
    }
    if (task_ != nullptr) xTaskNotifyGive(task_);
}

sanja::BridgeConnection BridgeClient::status() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return keeper_.status();
}

std::optional<int> BridgeClient::soloistDaysLeft() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return keeper_.soloistDaysLeft();
}

bool BridgeClient::isCurrent(std::uint32_t generation) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return generation == generation_;
}

void BridgeClient::taskEntry(void* arg) { static_cast<BridgeClient*>(arg)->run(); }

void BridgeClient::run() {
    std::optional<sanja::LinkEnd> lastEnd;
    for (;;) {
        std::string code;
        std::uint32_t generation;
        bool due;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            code = code_;
            generation = generation_;
            due = !code.empty() && keeper_.isDue(nowMs());
        }
        if (!due) {
            ulTaskNotifyTake(pdTRUE, kIdleWait);
            continue;
        }

        sanja::LinkEnd end = sanja::LinkEnd::NotFound;
        std::uint32_t retryAfterMs = 0;
        for (const sockaddr_in& address : findBridges()) {
            end = talkTo(address, code, generation, retryAfterMs);
            // Another home may have its own bridge: go on to the next one
            // unless this one was, or may be, the right one.
            if (end != sanja::LinkEnd::WrongCode && end != sanja::LinkEnd::NotFound) break;
        }

        std::lock_guard<std::mutex> lock(mutex_);
        if (generation != generation_) continue;  // another code meanwhile: it starts afresh
        // Away from home it is not found every few seconds: say so once.
        if (end != lastEnd) ESP_LOGI(kTag, "Spotify Bridge: %s", nameOf(end));
        lastEnd = end;
        keeper_.ended(end, retryAfterMs, nowMs());
    }
}

std::vector<sockaddr_in> BridgeClient::findBridges() {
    std::vector<sockaddr_in> bridges;
    mdns_result_t* results = nullptr;
    if (mdns_query_ptr(kServiceType, "_tcp", kSearchMs, kMaxBridges, &results) != ESP_OK) return bridges;
    for (const mdns_result_t* result = results; result != nullptr; result = result->next) {
        for (const mdns_ip_addr_t* ip = result->addr; ip != nullptr; ip = ip->next) {
            if (ip->addr.type != ESP_IPADDR_TYPE_V4) continue;
            sockaddr_in address = {};
            address.sin_family = AF_INET;
            address.sin_port = htons(result->port);
            address.sin_addr.s_addr = ip->addr.u_addr.ip4.addr;
            bridges.push_back(address);
        }
    }
    mdns_query_results_free(results);
    return bridges;
}

sanja::LinkEnd BridgeClient::talkTo(const sockaddr_in& address, const std::string& code, std::uint32_t generation,
                                    std::uint32_t& retryAfterMs) {
    Socket socket;
    if (!socket.connectTo(address)) return sanja::LinkEnd::NotFound;

    sanja::LinkNonce nonce;
    esp_fill_random(nonce.data(), nonce.size());
    sanja::BoxLink link(code, nonce, nowMs());
    link.setSoundReceiver(&sound_);
    std::vector<std::uint8_t> buffer(kReceiveBytes);
    bool wasOpen = false;
    // Whatever way the connection ends, the sound learns of it.
    struct LinkGuard {
        BridgeSound& sound;
        ~LinkGuard() { sound.linkClosed(); }
    } guard{sound_};
    while (isCurrent(generation)) {
        link.tick(nowMs());
        if (link.isOpen()) {
            if (!wasOpen) {
                ESP_LOGI(kTag, "connected to the Spotify Bridge");
                wasOpen = true;
                sound_.linkOpened();
                if (onOpened_) onOpened_();
            }
            for (const sanja::LinkFrame& frame : sound_.takeFrames()) link.send(frame);
        }
        if (!socket.sendAll(link.takeOutput())) return sanja::LinkEnd::Lost;
        if (link.end()) {
            retryAfterMs = link.retryAfterMs();
            return *link.end();
        }
        const int received = socket.receive(buffer.data(), buffer.size(), wakeFd_);
        if (received < 0) return sanja::LinkEnd::Lost;
        if (received > 0) link.received(buffer.data(), received, nowMs());
        if (link.isOpen() && link.spotifyLoggedIn()) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (generation == generation_) keeper_.connected(*link.spotifyLoggedIn(), link.soloistDaysLeft());
        }
    }
    return sanja::LinkEnd::Lost;
}
