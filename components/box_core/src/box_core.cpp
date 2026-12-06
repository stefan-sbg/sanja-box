#include "box_core/box_core.hpp"

#include "led_presenter.hpp"

namespace sanja {

namespace {
constexpr std::uint32_t kBootAnimationMs = 1500;
}  // namespace

struct BoxCore::Impl {
    Impl(Ports ports, std::vector<Card> knownCards)
        : ports(ports), knownCards(std::move(knownCards)), ledPresenter(ports.led) {}

    Ports ports;
    std::vector<Card> knownCards;
    LedPresenter ledPresenter;

    std::uint32_t now() const { return ports.clock.nowMs(); }

    void on(const Booted&) {
        ledPresenter.setBase(LedPattern::Idle);
        ledPresenter.overlay(LedPattern::Boot, now(), kBootAnimationMs);
    }
    void on(const CardPlaced&) {}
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
