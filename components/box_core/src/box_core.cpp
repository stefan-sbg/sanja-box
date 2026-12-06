#include "box_core/box_core.hpp"

#include "card_registry.hpp"
#include "control_mapping.hpp"
#include "led_presenter.hpp"
#include "networking.hpp"
#include "parent_accounts.hpp"
#include "playback.hpp"
#include "volume_policy.hpp"

namespace sanja {

namespace {
constexpr std::uint32_t kBootAnimationMs = 1500;
constexpr std::uint32_t kCardFlashMs = 600;
constexpr std::uint32_t kVolumeShownMs = 2000;  // after the last encoder turn
constexpr std::uint32_t kAcknowledgeMs = 600;
}  // namespace

struct BoxCore::Impl {
    Impl(Ports ports, std::vector<Card> knownCards, const Settings& settings)
        : ports(ports),
          cardRegistry(std::move(knownCards)),
          ledPresenter(ports.led),
          playback(ports.sdFiles, ports.player, ports.storage),
          volumePolicy(ports.audioOutput, settings.volume),
          parentAccounts(ports.storage, ports.crypto),
          networking(ports.storage, ports.network) {}

    Ports ports;
    CardRegistry cardRegistry;
    LedPresenter ledPresenter;
    Playback playback;
    VolumePolicy volumePolicy;
    ParentAccounts parentAccounts;
    Networking networking;
    ControlMapping controlMapping;

    std::uint32_t now() const { return ports.clock.nowMs(); }

    void on(const Booted&) {
        ledPresenter.overlay(LedPattern::Boot, now(), kBootAnimationMs);
        ledPresenter.setBase(LedPattern::Idle);
        volumePolicy.boot();
        networking.start();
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
        switch (controlMapping.tick(now())) {
            case ControlMapping::Gesture::OpenAccessPoint:
                networking.openAccessPointOnDemand(now());
                acknowledge();
                break;
            case ControlMapping::Gesture::ResetParentAccounts:
                parentAccounts.reset();
                acknowledge();
                break;
            case ControlMapping::Gesture::None: break;
        }
        networking.tick(now());
    }
    // Shows the Parent that a button combination took effect.
    void acknowledge() { ledPresenter.overlay(LedPattern::Acknowledge, now(), kAcknowledgeMs); }
    void on(const TrackEnded& e) {
        playback.trackEnded(e.playId);
        showPlayback();
    }
    void on(const ButtonPressed& e) {
        if (!controlMapping.pressed(e.button, now())) return;
        switch (e.button) {
            case Button::PlayPause: playback.playPause(); break;
            case Button::Prev: playback.previous(); break;
            case Button::Next: playback.next(); break;
        }
        showPlayback();
    }
    void on(const ButtonReleased& e) { controlMapping.released(e.button, now()); }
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
    std::visit([this](const auto& e) { impl_->on(e); }, event);
}

NowPlaying BoxCore::nowPlaying() const {
    NowPlaying now = impl_->playback.nowPlaying();
    if (now.state != NowPlaying::State::Stopped) {
        if (const Card* card = impl_->cardRegistry.find(impl_->playback.card())) now.cardName = card->name;
    }
    return now;
}

bool BoxCore::isFirstRun() const { return impl_->parentAccounts.isFirstRun(); }

SessionResult BoxCore::createFirstParent(const std::string& name, const std::string& password) {
    return impl_->parentAccounts.createFirst(name, password);
}

SessionResult BoxCore::login(const std::string& name, const std::string& password) {
    return impl_->parentAccounts.login(name, password);
}

void BoxCore::logout(const std::string& token) { impl_->parentAccounts.logout(token); }

AddParentOutcome BoxCore::addParent(const std::string& name, const std::string& password) {
    return impl_->parentAccounts.add(name, password);
}

std::vector<std::string> BoxCore::parentNames() const { return impl_->parentAccounts.names(); }

std::optional<std::string> BoxCore::parentOfSession(const std::string& token) const {
    return impl_->parentAccounts.parentOfSession(token);
}

AddNetworkOutcome BoxCore::addNetwork(const std::string& ssid, const std::string& password) {
    return impl_->networking.add(ssid, password);
}

std::vector<std::string> BoxCore::savedNetworks() const { return impl_->networking.ssids(); }

NetworkStatus BoxCore::networkStatus() const { return impl_->networking.status(); }

}  // namespace sanja
