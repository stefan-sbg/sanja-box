#include "captive_dns.hpp"

#include <cstdint>
#include <cstring>

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/inet.h>
#include <lwip/sockets.h>

namespace {

constexpr const char* kTag = "captive_dns";
constexpr std::uint16_t kDnsPort = 53;
constexpr const char* kAccessPointIp = "192.168.4.1";  // ESP-IDF's default soft-AP address
constexpr std::size_t kMaxPacket = 512;
constexpr std::size_t kHeaderSize = 12;
constexpr std::size_t kAnswerSize = 16;

// Turns a query in buf (length bytes) into the answer in place. Returns the
// answer's length, or 0 to send nothing.
std::size_t answer(std::uint8_t* buf, std::size_t length, std::uint32_t ip) {
    if (length < kHeaderSize || (buf[2] & 0x80) != 0) return 0;  // too short, or not a query
    const std::uint16_t questions = (buf[4] << 8) | buf[5];
    if (questions != 1) return 0;

    // Skip the queried name (a sequence of labels) to the type and class.
    std::size_t pos = kHeaderSize;
    while (pos < length && buf[pos] != 0) pos += buf[pos] + 1;
    pos += 1;
    if (pos + 4 > length) return 0;
    const std::uint16_t type = (buf[pos] << 8) | buf[pos + 1];
    const std::size_t questionEnd = pos + 4;

    buf[2] = 0x81;  // response, recursion desired
    buf[3] = 0x80;  // recursion available, no error
    buf[6] = 0;     // answer count, set below
    buf[7] = 0;
    std::memset(buf + 8, 0, 4);  // no authority or additional records
    if (type != 1 /* A */ || questionEnd + kAnswerSize > kMaxPacket) return questionEnd;

    buf[7] = 1;
    std::uint8_t* a = buf + questionEnd;
    a[0] = 0xC0;  // name: pointer to the question's name
    a[1] = kHeaderSize;
    a[2] = 0;  // type A
    a[3] = 1;
    a[4] = 0;  // class IN
    a[5] = 1;
    a[6] = 0;  // TTL 60 s
    a[7] = 0;
    a[8] = 0;
    a[9] = 60;
    a[10] = 0;  // 4 bytes of address
    a[11] = 4;
    std::memcpy(a + 12, &ip, 4);  // already in network byte order
    return questionEnd + kAnswerSize;
}

}  // namespace

void CaptiveDns::start() {
    running_ = true;
    // A task still winding down after stop() simply keeps serving.
    if (!taskAlive_.exchange(true)) xTaskCreate(&CaptiveDns::task, "captive_dns", 3072, this, 5, nullptr);
}

void CaptiveDns::stop() { running_ = false; }

void CaptiveDns::task(void* arg) {
    auto* self = static_cast<CaptiveDns*>(arg);
    for (;;) {
        self->serve();
        self->taskAlive_ = false;
        // start() may have come in between serve() ending and the line above.
        if (!self->running_ || self->taskAlive_.exchange(true)) break;
    }
    vTaskDelete(nullptr);
}

void CaptiveDns::serve() {
    const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(kTag, "no socket");
        running_ = false;
        return;
    }
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_port = htons(kDnsPort);
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    timeval timeout = {.tv_sec = 1, .tv_usec = 0};  // wake up regularly to notice stop()
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    if (bind(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        ESP_LOGE(kTag, "bind failed");
        close(sock);
        running_ = false;
        return;
    }

    const std::uint32_t ip = inet_addr(kAccessPointIp);
    std::uint8_t buf[kMaxPacket];
    while (running_) {
        sockaddr_in client = {};
        socklen_t clientLength = sizeof(client);
        const int received =
            recvfrom(sock, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&client), &clientLength);
        if (received <= 0) continue;
        const std::size_t length = answer(buf, static_cast<std::size_t>(received), ip);
        if (length > 0) sendto(sock, buf, length, 0, reinterpret_cast<sockaddr*>(&client), clientLength);
    }
    close(sock);
}
