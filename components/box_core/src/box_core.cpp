#include "box_core/box_core.hpp"

#include "card_registry.hpp"
#include "led_presenter.hpp"
#include "networking.hpp"
#include "parent_accounts.hpp"
#include "playback.hpp"
#include "sd_folder.hpp"
#include "volume_policy.hpp"

namespace sanja {

namespace {
constexpr std::uint32_t kBootAnimationMs = 1500;
constexpr std::uint32_t kCardFlashMs = 600;
constexpr std::uint32_t kVolumeShownMs = 2000;  // after the last encoder turn
constexpr std::uint32_t kLearningMs = 5 * 60 * 1000;  // a forgotten "Card hinzufügen" ends

bool sameContent(const Content& a, const Content& b) {
    if (a.index() != b.index()) return false;
    if (const auto* folder = std::get_if<SdFolder>(&a)) return folder->path == std::get<SdFolder>(b).path;
    return std::get<SpotifyContext>(a).uri == std::get<SpotifyContext>(b).uri;
}
}  // namespace

struct BoxCore::Impl {
    Impl(Ports ports, std::vector<Card> knownCards, const Settings& settings)
        : ports(ports),
          cardRegistry(ports.storage, std::move(knownCards)),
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
    LearningStatus learning;
    std::uint32_t learningSinceMs = 0;

    std::uint32_t now() const { return ports.clock.nowMs(); }

    void on(const Booted&) {
        ledPresenter.overlay(LedPattern::Boot, now(), kBootAnimationMs);
        ledPresenter.setBase(LedPattern::Idle);
        volumePolicy.boot();
        networking.start();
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
        if (learning.state != LearningState::Off && now() - learningSinceMs >= kLearningMs) learning = {};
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
