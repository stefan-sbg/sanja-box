#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <esp_err.h>
#include <esp_http_server.h>

#include "audio_player.hpp"
#include "box_core/events.hpp"
#include "box_core/ports.hpp"
#include "spotify_receiver.hpp"

namespace cspot {
class SpircHandler;
struct Context;
class LoginBlob;
}  // namespace cspot

// The SpotifyReceiver port: the box's own Spotify Connect receiver, cspot
// (third_party/cspot, GPL-3.0). It plays the Spotify Context the Web API
// starts on the box through the AudioPlayer's output stage, so the volume
// applies as for SD Folders.
//
// Pairing (once): the Child's Spotify app on the same Wi-Fi selects
// "Sanja Box" (ZeroConf: mDNS _spotify-connect._tcp and the /spotify_info
// endpoint on the box's web server). cspot logs in with that and the stored
// credentials go to NVS; from then on the box logs in by itself.
//
// Reports SpotifyTrackPlaying (track changes and about twice a second),
// SpotifyContextEnded and SpotifyTakenOver (another device took the Child's
// Spotify Account over while the box had a Context). The track index within the Context is counted from the
// index the Context was started at (startingContext()).
class CspotReceiver : public SpotifyReceiverAdapter {
public:
    using EventSink = void (*)(const sanja::Event& event);
    using CredentialsLoader = std::function<std::string()>;
    using CredentialsSaver = std::function<void(const std::string&)>;

    CspotReceiver(AudioPlayer& audio) : audio_(audio) {}

    // Starts the receiver task; it logs in with stored credentials as soon
    // as it can. clientId and clientSecret: a Spotify developer app's
    // credentials, which cspot needs to fetch audio.
    esp_err_t start(EventSink sink, CredentialsLoader load, CredentialsSaver save);
    void setAppCredentials(const std::string& clientId, const std::string& clientSecret);
    // The ZeroConf endpoint, to register on the web server (no login: the
    // Spotify app calls it). Also announces the receiver over mDNS.
    std::vector<httpd_uri_t> zeroconfHandlers();

    bool startingContext(const sanja::SpotifyStart& start) override;

    // Always worth trying: the Web API adapter waits for it to log in.
    bool isReady() const override { return true; }
    bool isRegistered() const override { return registered_.load(); }
    void registerDevice() override;
    void pause() override;
    void resume() override;
    void next() override;
    void previous() override;
    void restartTrack() override;
    void stop() override;

private:
    static esp_err_t onZeroconfGet(httpd_req_t* req);
    static esp_err_t onZeroconfPost(httpd_req_t* req);
    static void taskEntry(void* arg);
    void run();
    bool login(std::shared_ptr<cspot::LoginBlob> blob, bool fromZeroconf);
    void onEvent(int type, std::uint32_t value, std::uint32_t durationMs);
    std::size_t onPcm(std::uint8_t* data, std::size_t bytes, const std::string& identifier);
    void report();

    AudioPlayer& audio_;
    EventSink sink_ = nullptr;
    CredentialsLoader load_;
    CredentialsSaver save_;
    std::string clientId_;
    std::string clientSecret_;

    std::mutex mutex_;  // guards the members below
    std::shared_ptr<cspot::LoginBlob> zeroconfBlob_;  // the ZeroConf answer, until the task logs in with it
    std::shared_ptr<cspot::LoginBlob> blob_;
    std::shared_ptr<cspot::Context> context_;
    std::shared_ptr<cspot::SpircHandler> handler_;

    void* wake_ = nullptr;  // SemaphoreHandle_t: login wanted
    std::atomic<bool> registered_{false};
    std::atomic<bool> paused_{false};
    std::atomic<bool> stopped_{true};

    // Position within the Context (receiver tasks only).
    std::string identifier_;           // of the track whose PCM came last
    std::atomic<std::int32_t> trackIndex_{0};
    std::atomic<std::int32_t> step_{1};  // how the next track change moves the index
    std::atomic<bool> firstTrack_{true};
    std::atomic<std::uint32_t> durationMs_{0};
    std::atomic<std::uint32_t> baseMs_{0};  // where the current track's PCM started
    std::atomic<std::uint64_t> frames_{0};  // PCM frames since then
    std::uint32_t reportedMs_ = 0;
};
