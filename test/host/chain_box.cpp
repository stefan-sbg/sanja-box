// The box in the test of the whole chain (scripts/test-bridge-chain.sh): the
// firmware's link and stream code (components/bridge_link) on a PC, with a
// socket, and an output that plays in real time like the I2S DMA does.
//
// Usage: chain_box PORT CODE FILE. Every sample frame that is heard goes into
// FILE. Commands come on standard input, one per line: "play URI INDEX
// OFFSET_MS", "pause", "resume", "stop", "next", "previous", "restart"; what the BridgeReceiver would tell the
// Box Core goes to standard output.

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "bridge_link/box_link.hpp"
#include "bridge_link/sound_stream.hpp"

namespace {

constexpr std::size_t kBufferFrames = 99225;  // these as in the firmware
constexpr std::size_t kDmaFrames = 4096;
constexpr std::size_t kBlockFrames = 512;
constexpr int kReceiveWindow = 24480;

double seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
std::uint32_t nowMs() { return static_cast<std::uint32_t>(static_cast<std::uint64_t>(seconds() * 1000)); }

// Plays sample frames at 44.1 kHz and writes down what was heard.
class Output {
public:
    explicit Output(std::FILE* file) : file_(file), playedUntil_(seconds()) {}

    void play() {
        const double now = seconds();
        const std::size_t due = static_cast<std::size_t>((now - playedUntil_) * 44100);
        playedUntil_ += due / 44100.0;
        const std::size_t frames = std::min(due, held());
        std::fwrite(samples_.data(), 4, frames, file_);
        std::fflush(file_);
        samples_.erase(samples_.begin(), samples_.begin() + static_cast<std::ptrdiff_t>(frames * 2));
    }
    void put(const std::int16_t* pcm, std::size_t frames) { samples_.insert(samples_.end(), pcm, pcm + frames * 2); }
    std::size_t held() const { return samples_.size() / 2; }
    std::size_t silence() {
        const std::size_t dropped = held();
        samples_.clear();
        return dropped;
    }

private:
    std::FILE* file_;
    double playedUntil_;
    std::vector<std::int16_t> samples_;
};

void say(const std::string& line) {
    std::printf("%u %s\n", nowMs(), line.c_str());
    std::fflush(stdout);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 4) return 2;
    const int link = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(link, SOL_SOCKET, SO_RCVBUF, &kReceiveWindow, sizeof(kReceiveWindow));
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<std::uint16_t>(std::atoi(argv[1])));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(link, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) return 3;
    fcntl(link, F_SETFL, O_NONBLOCK);
    fcntl(STDIN_FILENO, F_SETFL, O_NONBLOCK);

    sanja::LinkNonce nonce;
    std::random_device random;
    for (auto& byte : nonce) byte = static_cast<std::uint8_t>(random());
    std::vector<std::uint8_t> memory(kBufferFrames * sanja::SoundStream::kFrameBytes);
    sanja::SoundStream stream(memory.data(), kBufferFrames);
    sanja::BoxLink box(argv[2], nonce, nowMs());
    box.setSoundReceiver(&stream);
    std::FILE* file = std::fopen(argv[3], "wb");
    if (file == nullptr) return 4;
    Output output(file);

    bool open = false, ready = false;
    std::string typed;
    std::vector<std::uint8_t> received(4096);
    std::int16_t block[kBlockFrames * 2];
    while (true) {
        output.play();
        box.tick(nowMs());
        if (box.end()) {
            say("link-over");
            return 1;
        }
        if (box.isOpen() && !open) {
            open = true;
            stream.linkOpened();
        }
        if (box.spotifyLoggedIn().value_or(false) != ready) {
            ready = !ready;
            say(ready ? "ready" : "not-ready");
        }

        char input[256];
        const ssize_t got = read(STDIN_FILENO, input, sizeof(input));
        if (got == 0) return 0;
        if (got > 0) typed.append(input, static_cast<std::size_t>(got));
        for (std::size_t end; (end = typed.find('\n')) != std::string::npos; typed.erase(0, end + 1)) {
            std::istringstream line(typed.substr(0, end));
            std::string command, uri;
            std::uint32_t index = 0, offsetMs = 0;
            line >> command >> uri >> index >> offsetMs;
            // As in BridgeSound.
            if (command == "play" || command == "stop") {
                stream.stop(nowMs());
                output.silence();
                if (command == "play") {
                    stream.start(sanja::playRequest(uri, index, offsetMs), nowMs());
                    stream.expectSound(nowMs());
                }
            } else if (command == "next" || command == "previous" || command == "restart") {
                if (stream.skip(command, nowMs())) output.silence();
            } else if (command == "pause" && stream.pause(nowMs())) {
                stream.silenced(output.silence());
            } else if (command == "resume") {
                stream.resume();
            }
        }

        while (output.held() + kBlockFrames <= kDmaFrames) {
            const std::size_t frames = stream.read(block, kBlockFrames, output.held(), nowMs());
            if (frames == 0) break;
            output.put(block, frames);
        }
        const bool away = stream.soundStaysAway(nowMs());
        while (const auto marker = stream.nextHeard()) {
            if (marker->takenOver) {
                output.silence();
                say("taken-over");
                continue;
            }
            const auto& track = marker->track;
            say(marker->end ? "ended"
                            : "track " + std::to_string(track.index) + " " + std::to_string(track.offsetMs) + " " +
                                  std::to_string(track.durationMs));
        }
        if (const auto track = stream.nextProgress()) {
            say("progress " + std::to_string(track->index) + " " + std::to_string(track->offsetMs));
        }

        if (away) {  // the Box Core stops it then
            say("away");
            stream.stop(nowMs());
        }

        for (const sanja::LinkFrame& frame : stream.takeFrames(nowMs(), -50)) {
            if (frame.payload.find("\"stats\"") != std::string::npos) say("stats " + frame.payload);
            box.send(frame);
        }
        const std::string out = box.takeOutput();
        if (!out.empty() && send(link, out.data(), out.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(out.size())) {
            say("link-over");
            return 1;
        }
        ssize_t n;
        while ((n = recv(link, received.data(), received.size(), 0)) > 0) {
            box.received(received.data(), static_cast<std::size_t>(n), nowMs());
        }
        if (n == 0) {
            say("link-over");
            return 1;
        }
        usleep(2000);
    }
}
