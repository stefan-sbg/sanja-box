#pragma once

#include <functional>
#include <optional>
#include <string>

#include <esp_err.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include "box_core/events.hpp"
#include "box_core/ports.hpp"
#include "spotify_receiver.hpp"

// The SpotifyWebApi port: api.spotify.com over TLS (esp_http_client with the
// certificate bundle), in its own task so the Box Core never waits for
// Spotify. Starting a Context: look the receiver up among the Child's Spotify
// Connect devices by name (waiting a little for the receiver to log in),
// PUT /me/player/play with the context URI, the track offset and the
// position, then shuffle and repeat off. Answers with SpotifyStarted or
// SpotifyStartFailed.
class EspSpotifyWebApi : public sanja::SpotifyWebApi {
public:
    using EventSink = void (*)(const sanja::Event& event);
    // A valid access token for the Child's Spotify Account, or nothing; may
    // block while Spotify's accounts service answers (not holding the core).
    using TokenSource = std::function<std::optional<std::string>()>;

    explicit EspSpotifyWebApi(SpotifyReceiverAdapter& receiver) : receiver_(receiver) {}

    esp_err_t start(EventSink sink, TokenSource tokens);

    void startContext(const sanja::SpotifyStart& start) override;

private:
    struct Request;

    static void taskEntry(void* arg);
    void run();
    // Reports SpotifyStarted itself; false if the Context did not start.
    bool play(const Request& request);
    std::optional<std::string> deviceId(const std::string& token);

    SpotifyReceiverAdapter& receiver_;
    EventSink sink_ = nullptr;
    TokenSource tokens_;
    QueueHandle_t requests_ = nullptr;
};
