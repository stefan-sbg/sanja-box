#include "box_core/box_core.hpp"

#include "card_registry.hpp"
#include "led_presenter.hpp"
#include "networking.hpp"
#include "parent_accounts.hpp"

namespace sanja {

namespace {
constexpr std::uint32_t kBootAnimationMs = 1500;
constexpr std::uint32_t kCardFlashMs = 600;
}  // namespace

struct BoxCore::Impl {
    Impl(Ports ports, std::vector<Card> knownCards)
        : ports(ports),
          cardRegistry(std::move(knownCards)),
          ledPresenter(ports.led),
          parentAccounts(ports.storage, ports.crypto),
          networking(ports.storage, ports.network) {}

    Ports ports;
    CardRegistry cardRegistry;
    LedPresenter ledPresenter;
    ParentAccounts parentAccounts;
    Networking networking;

    std::uint32_t now() const { return ports.clock.nowMs(); }

    void on(const Booted&) {
        ledPresenter.overlay(LedPattern::Boot, now(), kBootAnimationMs);
        ledPresenter.setBase(LedPattern::Idle);
        networking.start();
    }
    void on(const CardPlaced& e) {
        const bool known = cardRegistry.find(e.uid) != nullptr;
        ledPresenter.overlay(known ? LedPattern::KnownCard : LedPattern::UnknownCard, now(), kCardFlashMs);
    }
    void on(const CardRemoved&) {}
    void on(const TimeTick&) {
        ledPresenter.tick(now());
        networking.tick(now());
    }
    void on(const NetworkConnected&) { networking.connected(now()); }
    void on(const NetworkConnectFailed&) { networking.connectFailed(); }
    void on(const NetworkDisconnected&) { networking.disconnected(); }
};

BoxCore::BoxCore(Ports ports, std::vector<Card> knownCards)
    : impl_(new Impl(ports, std::move(knownCards))) {}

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

}  // namespace sanja
