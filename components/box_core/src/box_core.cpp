#include "box_core/box_core.hpp"

#include "card_registry.hpp"
#include "led_presenter.hpp"
#include "networking.hpp"
#include "parent_accounts.hpp"
#include "playback.hpp"
#include "sd_folders.hpp"
#include "volume_policy.hpp"

namespace sanja {

namespace {
constexpr std::uint32_t kBootAnimationMs = 1500;
constexpr std::uint32_t kCardFlashMs = 600;
constexpr std::uint32_t kVolumeShownMs = 2000;  // after the last encoder turn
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
          sdFolders(ports.sdFiles) {}

    Ports ports;
    CardRegistry cardRegistry;
    LedPresenter ledPresenter;
    Playback playback;
    VolumePolicy volumePolicy;
    ParentAccounts parentAccounts;
    Networking networking;
    SdFolders sdFolders;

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
        networking.tick(now());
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

    SdOutcome deleteFromSdFolder(const std::string& folderPath, const std::string& path) {
        playback.releaseSdFolder(folderPath);
        showPlayback();
        return sdFolders.remove(path);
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

std::vector<SdFolderSummary> BoxCore::sdFolders() { return impl_->sdFolders.list(); }

std::optional<std::vector<std::string>> BoxCore::sdFolderFiles(const std::string& folder) {
    return impl_->sdFolders.files(folder);
}

SdOutcome BoxCore::createSdFolder(const std::string& folder) { return impl_->sdFolders.create(folder); }

SdOutcome BoxCore::uploadSdFile(const std::string& folder, const std::string& file, ByteSource& content) {
    return impl_->sdFolders.upload(folder, file, content);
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

bool BoxCore::isContentMissing(const Content& content) {
    const auto* folder = std::get_if<SdFolder>(&content);
    return folder != nullptr && !impl_->sdFolders.hasTracks(folder->path);
}

}  // namespace sanja
