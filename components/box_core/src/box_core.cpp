#include "box_core/box_core.hpp"

#include <atomic>
#include <memory>
#include <optional>

#include "battery_monitor.hpp"
#include "card_registry.hpp"
#include "control_mapping.hpp"
#include "led_presenter.hpp"
#include "networking.hpp"
#include "parent_accounts.hpp"
#include "playback.hpp"
#include "settings_rules.hpp"
#include "spotify_connection.hpp"
#include "sd_folder.hpp"
#include "sd_folders.hpp"
#include "volume_policy.hpp"

namespace sanja {

namespace {
constexpr std::uint32_t kBootAnimationMs = 1500;
constexpr std::uint32_t kCardFlashMs = 600;
constexpr std::uint32_t kVolumeShownMs = 2000;  // after the last encoder turn
constexpr std::uint32_t kAcknowledgeMs = 600;
constexpr std::uint32_t kLearningMs = 5 * 60 * 1000;  // a forgotten "Card hinzufügen" ends

bool sameContent(const Content& a, const Content& b) {
    if (a.index() != b.index()) return false;
    if (const auto* folder = std::get_if<SdFolder>(&a)) return folder->path == std::get<SdFolder>(b).path;
    return std::get<SpotifyContext>(a).uri == std::get<SpotifyContext>(b).uri;
}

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
    Impl(Ports ports, std::vector<Card> knownCards, const Settings& defaults)
        : ports(ports),
          settings(savedOr(ports.storage, defaults)),
          cardRegistry(ports.storage, std::move(knownCards)),
          ledPresenter(ports.led),
          playback(ports.sdFiles, ports.player, ports.storage, ports.spotifyReceiver, ports.spotifyWebApi),
          volumePolicy(ports.audioOutput, settings.volume),
          parentAccounts(ports.storage, ports.crypto),
          networking(ports.storage, ports.network),
          spotify(ports.storage, ports.crypto, ports.clock, ports.spotifyAccounts, settings.spotify),
          sdFolders(ports.sdFiles) {}

    // The Settings a Parent saved, or the defaults if they are missing or
    // no longer valid.
    static Settings savedOr(Storage& storage, const Settings& defaults) {
        const std::optional<Settings> saved = storage.loadSettings();
        return saved && isValid(*saved) ? withParentSettings(defaults, *saved) : defaults;
    }

    Ports ports;
    Settings settings;
    CardRegistry cardRegistry;
    LedPresenter ledPresenter;
    Playback playback;
    VolumePolicy volumePolicy;
    ParentAccounts parentAccounts;
    Networking networking;
    ControlMapping controlMapping;
    SpotifyConnectionKeeper spotify;
    LearningStatus learning;
    std::uint32_t learningSinceMs = 0;
    std::uint32_t activeAtMs = 0;  // when the box was last in use (by the Child, a Parent or playing)
    // Parent work outside the core that keeps the box awake (uploads).
    std::shared_ptr<std::atomic<int>> keepAwakeHolds = std::make_shared<std::atomic<int>>(0);
    SdFolders sdFolders;

    std::uint32_t now() const { return ports.clock.nowMs(); }

    void on(const Booted&) {
        ports.led.setBrightness(settings.led.brightnessPercent);
        ledPresenter.overlay(LedPattern::Boot, now(), kBootAnimationMs);
        ledPresenter.setBase(LedPattern::Idle);
        volumePolicy.boot();
        networking.start(now());
        activeAtMs = now();
    }
    void on(const CardPlaced& e) {
        const Card* card = cardRegistry.find(e.uid);
        if (learning.state != LearningState::Off) {
            // Held for the Parent to assign; it does not play.
            learning.state = LearningState::Placed;
            learning.uid = e.uid;
            learning.knownName = card ? std::optional<std::string>(card->name) : std::nullopt;
            ledPresenter.overlay(LedPattern::KnownCard, now(), kCardFlashMs);
            return;
        }
        if (card && std::holds_alternative<SpotifyContext>(card->content) && !readyForSpotify()) {
            ledPresenter.overlay(LedPattern::CannotPlay, now(), kCardFlashMs);
            return;
        }
        ledPresenter.overlay(card ? LedPattern::KnownCard : LedPattern::UnknownCard, now(), kCardFlashMs);
        if (card) playback.cardPlaced(*card);
        showPlayback();
    }
    // A Spotify Context needs Wi-Fi, the Child's Spotify Account and the
    // Spotify ports.
    bool readyForSpotify() const {
        return ports.spotifyReceiver != nullptr && ports.spotifyWebApi != nullptr &&
               networking.status().state == NetworkState::Connected &&
               spotify.status().state == SpotifyConnectionState::Connected;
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
        if (learning.state != LearningState::Off && now() - learningSinceMs >= kLearningMs) learning = {};
        blinkIfBatteryLow();
        if (encoderPressedAtMs && now() - *encoderPressedAtMs >= kLongPressMs) {
            powerOff();
        } else if (inUse()) {
            activeAtMs = now();
        } else if (settings.power.autoOffMinutes != 0 &&
                   now() - activeAtMs >= std::uint32_t{settings.power.autoOffMinutes} * kMinuteMs) {
            powerOff();
        }
    }
    // The box is in use while it plays and while a Parent works with it:
    // the setup access point is open, a Card is being learned or an upload
    // runs.
    bool inUse() const {
        return playback.isPlaying() || networking.status().setupAccessPointOpen || learning.state != LearningState::Off ||
               *keepAwakeHolds > 0;
    }
    // A Parent uses the Web App: the box and its setup access point stay on.
    void parentActive() {
        activeAtMs = now();
        networking.parentActive(now());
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
    void on(const SpotifyStarted& e) {
        playback.spotifyStarted(e.playId);
        showPlayback();
    }
    void on(const SpotifyStartFailed& e) {
        if (playback.spotifyStartFailed(e.playId)) ledPresenter.overlay(LedPattern::CannotPlay, now(), kCardFlashMs);
        showPlayback();
    }
    void on(const SpotifyTrackPlaying& e) {
        playback.spotifyTrackPlaying(e.trackIndex, e.elapsedMs, e.durationMs);
        showPlayback();
    }
    void on(const SpotifyTakenOver&) {
        playback.spotifyTakenOver();
        showPlayback();
    }
    void on(const SpotifyContextEnded&) {
        playback.spotifyContextEnded();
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

    SdOutcome deleteFromSdFolder(const std::string& folderPath, const std::string& path) {
        playback.releaseSdFolder(folderPath);
        showPlayback();
        return sdFolders.remove(path);
    }

    // The Card's Content changed or the Card is gone: it starts from the
    // beginning, also if it was paused.
    void forgetPosition(const CardUid& uid) {
        playback.cardForgotten(uid);
        ports.storage.erasePosition(uid);
        showPlayback();
    }

    CardChange saveCard(const Card& card) {
        const Card* known = cardRegistry.find(card.uid);
        const bool reassigned = known == nullptr || !sameContent(known->content, card.content);
        const CardChange change = cardRegistry.save(card);
        if (change != CardChange::Created && change != CardChange::Updated) return change;
        if (reassigned) forgetPosition(card.uid);
        if (learning.state == LearningState::Placed && learning.uid == card.uid) learning = {};
        return change;
    }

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

    UpdateSettingsOutcome update(const Settings& changed) {
        if (!isValid(changed)) return UpdateSettingsOutcome::Invalid;
        if (changed == settings) return UpdateSettingsOutcome::Ok;  // spare the flash
        settings = withParentSettings(settings, changed);
        ports.storage.saveSettings(settings);
        volumePolicy.update(settings.volume);
        ports.led.setBrightness(settings.led.brightnessPercent);
        return UpdateSettingsOutcome::Ok;
    }

    // The one way off: the Position is kept before the power goes.
    void powerOff() {
        if (ports.power == nullptr) return;
        poweredOff = true;
        playback.powerOff();
        ledPresenter.off();
        ports.power->powerOff();
    }

    // The ring shows the track progress while a track is playing or paused,
    // and a hint while another device has taken the Spotify Context over.
    void showPlayback() {
        ledPresenter.setProgress(playback.progressPerMille());
        if (playback.isTakenOver()) {
            ledPresenter.setBase(LedPattern::TakenOver);
        } else {
            ledPresenter.setBase(playback.hasTrack() ? LedPattern::Progress : LedPattern::Idle);
        }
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

NowPlaying BoxCore::nowPlaying() const {
    NowPlaying now = impl_->playback.nowPlaying();
    if (now.state != NowPlaying::State::Stopped) {
        if (const Card* card = impl_->cardRegistry.find(impl_->playback.card())) now.cardName = card->name;
    }
    return now;
}

bool BoxCore::isFirstRun() const { return impl_->parentAccounts.isFirstRun(); }

SessionResult BoxCore::createFirstParent(const std::string& name, const std::string& password) {
    SessionResult result = impl_->parentAccounts.createFirst(name, password);
    if (result.outcome == SessionResult::Outcome::Ok) impl_->parentActive();
    return result;
}

SessionResult BoxCore::login(const std::string& name, const std::string& password) {
    SessionResult result = impl_->parentAccounts.login(name, password);
    if (result.outcome == SessionResult::Outcome::Ok) impl_->parentActive();
    return result;
}

void BoxCore::logout(const std::string& token) { impl_->parentAccounts.logout(token); }

AddParentOutcome BoxCore::addParent(const std::string& name, const std::string& password) {
    return impl_->parentAccounts.add(name, password);
}

DeleteParentOutcome BoxCore::deleteParent(const std::string& name) { return impl_->parentAccounts.remove(name); }

std::vector<std::string> BoxCore::parentNames() const { return impl_->parentAccounts.names(); }

std::optional<std::string> BoxCore::parentOfSession(const std::string& token) const {
    return impl_->parentAccounts.parentOfSession(token);
}

std::optional<std::string> BoxCore::useSession(const std::string& token) {
    std::optional<std::string> parent = impl_->parentAccounts.parentOfSession(token);
    if (parent) impl_->parentActive();
    return parent;
}

KeepAwake BoxCore::keepAwake() { return KeepAwake(impl_->keepAwakeHolds); }

AddNetworkOutcome BoxCore::addNetwork(const std::string& ssid, const std::string& password) {
    return impl_->networking.add(ssid, password);
}

DeleteNetworkOutcome BoxCore::deleteNetwork(const std::string& ssid) {
    return impl_->networking.remove(ssid, impl_->now());
}

std::vector<std::string> BoxCore::savedNetworks() const { return impl_->networking.ssids(); }

NetworkStatus BoxCore::networkStatus() const { return impl_->networking.status(); }

Settings BoxCore::settings() const { return impl_->settings; }

UpdateSettingsOutcome BoxCore::updateSettings(const Settings& settings) { return impl_->update(settings); }

std::optional<std::uint8_t> BoxCore::batteryPercent() const { return impl_->battery.percent(); }
std::vector<CardStatus> BoxCore::cards() {
    std::vector<CardStatus> cards;
    for (const Card& card : impl_->cardRegistry.all()) {
        bool missing = false;
        if (const auto* folder = std::get_if<SdFolder>(&card.content)) {
            missing = tracksOf(*folder, impl_->ports.sdFiles.list(folder->path)).empty();
        }
        cards.push_back(CardStatus{card, missing});
    }
    return cards;
}

void BoxCore::startLearning() {
    impl_->learning = LearningStatus{LearningState::Waiting, CardUid{}, std::nullopt};
    impl_->learningSinceMs = impl_->now();
}

void BoxCore::stopLearning() { impl_->learning = {}; }

LearningStatus BoxCore::learning() const { return impl_->learning; }

CardChange BoxCore::saveCard(const Card& card) { return impl_->saveCard(card); }

bool BoxCore::deleteCard(const CardUid& uid) {
    if (!impl_->cardRegistry.remove(uid)) return false;
    impl_->forgetPosition(uid);
    return true;
}

CardChange BoxCore::importCards(const std::vector<Card>& cards) {
    std::vector<CardUid> reassigned;
    for (const Card& card : cards) {
        const Card* known = impl_->cardRegistry.find(card.uid);
        if (known == nullptr || !sameContent(known->content, card.content)) reassigned.push_back(card.uid);
    }
    const CardChange change = impl_->cardRegistry.import(cards);
    if (change != CardChange::Updated) return change;
    for (const CardUid& uid : reassigned) impl_->forgetPosition(uid);
    return change;
}

std::vector<std::string> BoxCore::sdFolders() { return playableFolders(impl_->ports.sdFiles); }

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

std::optional<std::string> BoxCore::spotifyValidAccessToken() const { return impl_->spotify.validAccessToken(); }

std::optional<SpotifyConnection> BoxCore::spotifyRefreshRequest() const { return impl_->spotify.refreshRequest(); }

void BoxCore::spotifyRefreshAnswered(const SpotifyConnection& request, const SpotifyTokenGrant& grant) {
    impl_->spotify.refreshAnswered(request, grant);
}

std::vector<SdFolderSummary> BoxCore::sdFolderSummaries() { return impl_->sdFolders.list(); }

std::optional<std::vector<std::string>> BoxCore::sdFolderFiles(const std::string& folder) {
    return impl_->sdFolders.files(folder);
}

SdOutcome BoxCore::createSdFolder(const std::string& folder) { return impl_->sdFolders.create(folder); }

SdUploadStart BoxCore::startSdUpload(const std::string& folder, const std::string& file, std::size_t size) {
    return impl_->sdFolders.startUpload(folder, file, size, keepAwake());
}

std::uint64_t BoxCore::sdFreeBytes() { return impl_->sdFolders.freeBytes(); }

SdOutcome BoxCore::deleteSdFile(const std::string& folder, const std::string& file) {
    const auto path = impl_->sdFolders.filePath(folder, file);
    if (!path) return SdOutcome::NotFound;
    return impl_->deleteFromSdFolder(*impl_->sdFolders.folderPath(folder), *path);
}

SdOutcome BoxCore::deleteSdFolder(const std::string& folder) {
    const auto path = impl_->sdFolders.folderPath(folder);
    if (!path) return SdOutcome::NotFound;
    return impl_->deleteFromSdFolder(*path, *path);
}

}  // namespace sanja
