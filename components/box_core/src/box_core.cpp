#include "box_core/box_core.hpp"

#include <optional>

#include "bridge_pairing.hpp"
#include "card_registry.hpp"
#include "control_mapping.hpp"
#include "learning.hpp"
#include "led_presenter.hpp"
#include "networking.hpp"
#include "parent_accounts.hpp"
#include "playback.hpp"
#include "power_policy.hpp"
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
// After power-on Wi-Fi and the Spotify Bridge take a few seconds: until then
// a Card with a Spotify Context waits for them.
constexpr std::uint32_t kStartingUpMs = 60 * 1000;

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
          playback(ports.sdFiles, ports.player, ports.storage, ports.spotify ? &ports.spotify->receiver : nullptr,
                   ports.spotify ? &ports.spotify->webApi : nullptr),
          volumePolicy(ports.audioOutput, settings.volume),
          parentAccounts(ports.storage, ports.crypto),
          networking(ports.storage, ports.network),
          spotify(ports.storage, ports.crypto, ports.clock, ports.spotify ? &ports.spotify->accounts : nullptr,
                  settings.spotify),
          bridge(ports.storage, ports.bridge),
          sdFolders(ports.sdFiles),
          power(ledPresenter) {}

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
    BridgePairing bridge;
    Learning learning;
    SdFolders sdFolders;
    PowerPolicy power;
    bool poweredOff = false;
    std::uint32_t bootedAtMs = 0;
    std::optional<CardUid> waitingCard;  // starts once Spotify is ready

    std::uint32_t now() const { return ports.clock.nowMs(); }

    void on(const Booted&) {
        bootedAtMs = now();
        ports.led.setBrightness(settings.led.brightnessPercent);
        ledPresenter.overlay(LedPattern::Boot, now(), kBootAnimationMs);
        ledPresenter.setBase(LedPattern::Idle);
        volumePolicy.boot();
        networking.start(now());
        bridge.start();
        power.booted(now());
    }
    void on(const CardPlaced& e) {
        waitingCard.reset();
        const Card* card = cardRegistry.find(e.uid);
        if (learning.cardPlaced(e.uid, card)) {
            // Held for the Parent to assign; it does not play.
            ledPresenter.overlay(LedPattern::KnownCard, now(), kCardFlashMs);
            return;
        }
        if (card && std::holds_alternative<SpotifyContext>(card->content) && !readyForSpotify()) {
            if (spotifyIsStartingUp()) waitingCard = e.uid;
            ledPresenter.overlay(waitingCard ? LedPattern::KnownCard : LedPattern::CannotPlay, now(), kCardFlashMs);
            showPlayback();
            return;
        }
        ledPresenter.overlay(card ? LedPattern::KnownCard : LedPattern::UnknownCard, now(), kCardFlashMs);
        if (card) playback.cardPlaced(*card);
        showPlayback();
    }
    // Starts the waiting Card once Spotify is ready, or gives up.
    void checkWaitingCard() {
        if (!waitingCard) return;
        const bool ready = readyForSpotify();
        if (!ready && spotifyIsStartingUp()) return;
        const Card* card = cardRegistry.find(*waitingCard);
        waitingCard.reset();
        if (ready && card) {
            playback.cardPlaced(*card);
        } else {
            ledPresenter.overlay(LedPattern::CannotPlay, now(), kCardFlashMs);
        }
        showPlayback();
    }
    // The box has just been switched on, and nothing but time is missing for
    // Spotify: a Parent has set everything up.
    bool spotifyIsStartingUp() const {
        if (now() - bootedAtMs >= kStartingUpMs) return false;
        if (!ports.spotify || spotify.status().state != SpotifyConnectionState::Connected) return false;
        if (networking.ssids().empty()) return false;
        if (ports.bridge == nullptr) return true;
        const std::optional<BridgeConnection> connection = bridge.connection();
        return connection && *connection != BridgeConnection::WrongCode &&
               *connection != BridgeConnection::Incompatible;
    }
    // A Spotify Context needs Wi-Fi, the Child's Spotify Account, the
    // Spotify ports and a receiver that is ready.
    bool readyForSpotify() const {
        return ports.spotify.has_value() &&
               networking.status().state == NetworkState::Connected &&
               spotify.status().state == SpotifyConnectionState::Connected && ports.spotify->receiver.isReady();
    }
    void on(const CardRemoved&) {
        if (settings.playback.pauseOnCardRemoved) {
            waitingCard.reset();
            playback.cardRemoved();
        }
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
        checkWaitingCard();
        learning.tick(now());
        if (power.tick(now(), inUse(), settings.power.autoOffMinutes)) powerOff();
    }
    // The box is in use while it plays and while a Parent works with it:
    // the setup access point is open or a Card is being learned (uploads
    // keep it awake through PowerPolicy::keepAwake()).
    bool inUse() const {
        return playback.isPlaying() || networking.status().setupAccessPointOpen || learning.isRunning();
    }
    // A Parent uses the Web App: the box and its setup access point stay on.
    void parentActive() {
        power.used(now());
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
        if (e.button == Button::PlayPause && playback.mustStartAgain() && !readyForSpotify()) {
            ledPresenter.overlay(LedPattern::CannotPlay, now(), kCardFlashMs);
            return;
        }
        switch (e.button) {
            case Button::PlayPause: playback.playPause(); break;
            case Button::Prev: playback.previous(); break;
            case Button::Next: playback.next(); break;
        }
        showPlayback();
    }
    void on(const ButtonReleased& e) { controlMapping.released(e.button, now()); }
    void on(const TrackProgress& e) {
        playback.trackProgress(e.playId, e.time);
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
        playback.spotifyTrackPlaying(e.trackIndex, e.time);
        showPlayback();
    }
    void on(const SpotifyTakenOver& e) {
        playback.spotifyTakenOver(e.playId);
        showPlayback();
    }
    void on(const SpotifySoundStayedAway&) {
        if (playback.spotifySoundStayedAway()) ledPresenter.overlay(LedPattern::CannotPlay, now(), kCardFlashMs);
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
        if (waitingCard == uid) waitingCard.reset();
        playback.cardForgotten(uid);
        ports.storage.erasePosition(uid);
        showPlayback();
    }

    CardChange saveCard(const Card& card) {
        const Card* known = cardRegistry.find(card.uid);
        const bool reassigned = known == nullptr || known->content != card.content;
        // Without Spotify no Card gets a Spotify Context; one it already has
        // (from an import) stays, so it can still be renamed.
        if (reassigned && !ports.spotify && std::holds_alternative<SpotifyContext>(card.content)) {
            return CardChange::Invalid;
        }
        const CardChange change = cardRegistry.save(card);
        if (change != CardChange::Created && change != CardChange::Updated) return change;
        if (reassigned) forgetPosition(card.uid);
        learning.cardSaved(card.uid);
        return change;
    }

    void on(const EncoderPressed&) { power.encoderPressed(now()); }
    void on(const EncoderReleased&) { power.encoderReleased(now()); }
    void on(const BatteryMeasured& e) {
        if (!power.batteryMeasured(e.millivolts, now())) powerOff();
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
    // and a hint while a Card waits for Spotify or another device has taken
    // the Spotify Context over.
    void showPlayback() {
        ledPresenter.setProgress(playback.progressPerMille());
        if (waitingCard) {
            ledPresenter.setBase(LedPattern::Waiting);
        } else if (playback.isTakenOver()) {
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
    if (isChildInput(event)) impl_->power.used(impl_->now());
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

KeepAwake BoxCore::keepAwake() { return impl_->power.keepAwake(); }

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

std::optional<std::uint8_t> BoxCore::batteryPercent() const { return impl_->power.batteryPercent(); }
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
    impl_->learning.start(impl_->now());
}

void BoxCore::stopLearning() { impl_->learning.stop(); }

LearningStatus BoxCore::learning() const { return impl_->learning.status(); }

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
        if (known == nullptr || known->content != card.content) reassigned.push_back(card.uid);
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

bool BoxCore::spotifyAvailable() const { return impl_->ports.spotify.has_value(); }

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

SpotifyToken BoxCore::spotifyToken() const { return impl_->spotify.token(); }

void BoxCore::spotifyRefreshAnswered(const SpotifyConnection& request, const SpotifyTokenGrant& grant) {
    impl_->spotify.refreshAnswered(request, grant);
}

bool BoxCore::bridgeAvailable() const { return impl_->ports.bridge != nullptr; }

std::optional<BridgeConnection> BoxCore::bridgeConnection() const { return impl_->bridge.connection(); }

std::optional<int> BoxCore::bridgeSoloistDaysLeft() const { return impl_->bridge.soloistDaysLeft(); }

bool BoxCore::pairBridge(const std::string& typedCode) { return impl_->bridge.pair(typedCode); }

void BoxCore::unpairBridge() { impl_->bridge.unpair(); }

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
