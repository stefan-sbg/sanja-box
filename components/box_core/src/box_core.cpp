#include "box_core/box_core.hpp"

#include "card_registry.hpp"
#include "led_presenter.hpp"

namespace sanja {

namespace {
constexpr std::uint32_t kBootAnimationMs = 1500;
constexpr std::uint32_t kCardFlashMs = 600;
}  // namespace

struct BoxCore::Impl {
    Impl(Ports ports, std::vector<Card> knownCards)
        : ports(ports), cardRegistry(std::move(knownCards)), ledPresenter(ports.led) {}

    Ports ports;
    CardRegistry cardRegistry;
    LedPresenter ledPresenter;

    std::uint32_t now() const { return ports.clock.nowMs(); }

    void on(const Booted&) {
        ledPresenter.overlay(LedPattern::Boot, now(), kBootAnimationMs);
        ledPresenter.setBase(LedPattern::Idle);
    }
    void on(const CardPlaced& e) {
        const bool known = cardRegistry.find(e.uid) != nullptr;
        ledPresenter.overlay(known ? LedPattern::KnownCard : LedPattern::UnknownCard, now(), kCardFlashMs);
    }
    void on(const CardRemoved&) {}
    void on(const TimeTick&) { ledPresenter.tick(now()); }
};

BoxCore::BoxCore(Ports ports, std::vector<Card> knownCards)
    : impl_(new Impl(ports, std::move(knownCards))) {}

BoxCore::~BoxCore() = default;

void BoxCore::handle(const Event& event) {
    std::visit([this](const auto& e) { impl_->on(e); }, event);
}

}  // namespace sanja
