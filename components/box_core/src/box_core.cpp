#include "box_core/box_core.hpp"

#include <optional>

#include "battery_monitor.hpp"
#include "card_registry.hpp"
#include "led_presenter.hpp"
#include "networking.hpp"
#include "parent_accounts.hpp"
#include "playback.hpp"
#include "spotify_connection.hpp"
#include "volume_policy.hpp"

namespace sanja {

namespace {
constexpr std::uint32_t kBootAnimationMs = 1500;
constexpr std::uint32_t kCardFlashMs = 600;
constexpr std::uint32_t kVolumeShownMs = 2000;  // after the last encoder turn
constexpr std::uint32_t kLongPressMs = 2000;    // holding the encoder this long powers off
constexpr std::uint32_t kBatteryShownMs = 3000;  // after a tap on the encoder
constexpr std::uint32_t kLowBatteryBlinkMs = 3000;   // the ring blinks orange this long ...
constexpr std::uint32_t kLowBatteryEveryMs = 60000;  // ... once a minute while the battery is low

constexpr std::uint32_t kMinuteMs = 60 * 1000;

// What the Child does with the box: each restarts the idle time.
bool isChildInput(const Event& event) {
    return std::holds_alternative<CardPlaced>(event) || std::holds_alternative<CardRemoved>(event) ||
           std::holds_alternative<ButtonPressed>(event) || std::holds_alternative<EncoderTurned>(event) ||
           std::holds_alternative<EncoderPressed>(event) || std::holds_alternative<EncoderReleased>(event);
}
}  // namespace

struct BoxCore::Impl {
    Impl(Ports ports, std::vector<Card> knownCards, const Settings& settings)
        : ports(ports),
          cardRegistry(std::move(knownCards)),
          ledPresenter(ports.led),
          playback(ports.sdFiles, ports.player, ports.storage),
          volumePolicy(ports.audioOutput, settings.volume),
          parentAccounts(ports.storage, ports.crypto),
          networking(ports.storage, ports.network),
          spotify(ports.storage, ports.crypto, ports.clock, ports.spotifyAccounts, settings.spotify),
          powerSettings(settings.power) {}

    Ports ports;
    CardRegistry cardRegistry;
    LedPresenter ledPresenter;
    Playback playback;
    VolumePolicy volumePolicy;
    ParentAccounts parentAccounts;
    Networking networking;
    SpotifyConnectionKeeper spotify;
    PowerSettings powerSettings;
    std::uint32_t activeAtMs = 0;  // when the box last played or the Child last used it

    std::uint32_t now() const { return ports.clock.nowMs(); }

    void on(const Booted&) {
        ledPresenter.overlay(LedPattern::Boot, now(), kBootAnimationMs);
        ledPresenter.setBase(LedPattern::Idle);
        volumePolicy.boot();
        networking.start();
        activeAtMs = now();
    }
    void on(const CardPlaced& e) {
        const Card* card = cardRegistry.find(e.uid);
        ledPresenter.overlay(card ? LedPattern::KnownCard : LedPattern::UnknownCard, now(), kCardFlashMs);
        if (card) playback.cardPlaced(*card);
        showPlayback();
    }
    void on(const CardRemoved&) {
        playback.cardRemoved();
        showPlayback();
    }
    void on(const TimeTick&) {
        ledPresenter.tick(now());
        networking.tick(now());
        blinkIfBatteryLow();
        if (encoderPressedAtMs && now() - *encoderPressedAtMs >= kLongPressMs) {
            powerOff();
        } else if (playback.isPlaying()) {
            activeAtMs = now();
        } else if (powerSettings.autoOffMinutes != 0 &&
                   now() - activeAtMs >= std::uint32_t{powerSettings.autoOffMinutes} * kMinuteMs) {
            powerOff();
        }
    }
    void on(const TrackEnded& e) {
        playback.trackEnded(e.playId);
        showPlayback();
    }
    void on(const ButtonPressed& e) {
        switch (e.button) {
            case Button::PlayPause: playback.playPause(); break;
            case Button::Prev: playback.previous(); break;
            case Button::Next: playback.next(); break;
        }
        showPlayback();
    }
    void on(const TrackProgress& e) {
        playback.trackProgress(e.playId, e.elapsedMs, e.durationMs);
        showPlayback();
    }
    void on(const NetworkConnected&) { networking.connected(now()); }
    void on(const NetworkConnectFailed&) { networking.connectFailed(); }
    void on(const NetworkDisconnected&) { networking.disconnected(); }

    void on(const EncoderTurned& e) {
        volumePolicy.turn(e.detents);
        ledPresenter.overlayVolume(volumePolicy.volume(), volumePolicy.limit(), now(), kVolumeShownMs);
    }
    void on(const HeadphonesPlugged&) { volumePolicy.setHeadphones(true); }
    void on(const HeadphonesUnplugged&) { volumePolicy.setHeadphones(false); }

    std::optional<std::uint32_t> encoderPressedAtMs;  // while the encoder button is held
    bool poweredOff = false;

    BatteryMonitor battery;

    void on(const EncoderPressed&) { encoderPressedAtMs = now(); }
    void on(const EncoderReleased&) {
        if (!encoderPressedAtMs) return;  // held since boot: the press that woke the box
        encoderPressedAtMs.reset();
        if (const auto percent = battery.percent()) ledPresenter.overlayBattery(*percent, now(), kBatteryShownMs);
    }
    std::optional<std::uint32_t> lowBatteryBlinkAtMs;  // next orange blink while the battery is low

    void on(const BatteryMeasured& e) {
        battery.measured(e.millivolts);
        switch (battery.charge()) {
            case BatteryMonitor::Charge::Critical: powerOff(); return;
            case BatteryMonitor::Charge::Low:
                if (!lowBatteryBlinkAtMs) lowBatteryBlinkAtMs = now();
                break;
            case BatteryMonitor::Charge::Ok: lowBatteryBlinkAtMs.reset(); break;
        }
        blinkIfBatteryLow();
    }

    void blinkIfBatteryLow() {
        if (!lowBatteryBlinkAtMs || static_cast<std::int32_t>(now() - *lowBatteryBlinkAtMs) < 0) return;
        ledPresenter.overlay(LedPattern::BatteryLow, now(), kLowBatteryBlinkMs);
        *lowBatteryBlinkAtMs = now() + kLowBatteryEveryMs;
    }

    // The one way off: the Position is kept before the power goes.
    void powerOff() {
        if (ports.power == nullptr) return;
        poweredOff = true;
        playback.powerOff();
        ledPresenter.off();
        ports.power->powerOff();
    }

    // The ring shows the track progress while a track is playing or paused.
    void showPlayback() {
        ledPresenter.setProgress(playback.progressPerMille());
        ledPresenter.setBase(playback.hasTrack() ? LedPattern::Progress : LedPattern::Idle);
    }
};

BoxCore::BoxCore(Ports ports, std::vector<Card> knownCards, Settings settings)
    : impl_(new Impl(ports, std::move(knownCards), settings)) {}

BoxCore::~BoxCore() = default;

void BoxCore::handle(const Event& event) {
    if (impl_->poweredOff) return;
    if (isChildInput(event)) impl_->activeAtMs = impl_->now();
    std::visit([this](const auto& e) { impl_->on(e); }, event);
}

bool BoxCore::isFirstRun() const { return impl_->parentAccounts.isFirstRun(); }

SessionResult BoxCore::createFirstParent(const std::string& name, const std::string& password) {
    return impl_->parentAccounts.createFirst(name, password);
}

SessionResult BoxCore::login(const std::string& name, const std::string& password) {
    return impl_->parentAccounts.login(name, password);
}

void BoxCore::logout(const std::string& token) { impl_->parentAccounts.logout(token); }

std::optional<std::string> BoxCore::parentOfSession(const std::string& token) const {
    return impl_->parentAccounts.parentOfSession(token);
}

AddNetworkOutcome BoxCore::addNetwork(const std::string& ssid, const std::string& password) {
    return impl_->networking.add(ssid, password);
}

std::vector<std::string> BoxCore::savedNetworks() const { return impl_->networking.ssids(); }

NetworkStatus BoxCore::networkStatus() const { return impl_->networking.status(); }

}  // namespace sanja

namespace sanja {

bool BoxCore::setSpotifyClientId(const std::string& clientId) { return impl_->spotify.setClientId(clientId); }

SpotifyStatus BoxCore::spotifyStatus() const { return impl_->spotify.status(); }

std::string BoxCore::spotifyRedirectUri() const { return impl_->spotify.redirectUri(); }

SpotifyAuthorization BoxCore::startSpotifyAuthorization(const std::string& boxUrl) {
    return impl_->spotify.startAuthorization(boxUrl);
}

SpotifyCallbackOutcome BoxCore::finishSpotifyAuthorization(const std::string& state, const std::string& code) {
    return impl_->spotify.finishAuthorization(state, code);
}

void BoxCore::disconnectSpotify() { impl_->spotify.disconnect(); }

std::optional<std::string> BoxCore::spotifyAccessToken() { return impl_->spotify.accessToken(); }

}  // namespace sanja
