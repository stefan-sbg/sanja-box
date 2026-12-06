#pragma once

#include <esp_err.h>
#include <nvs.h>

#include "box_core/ports.hpp"

// The Storage port in the NVS partition of the internal flash. NVS writes
// are atomic per key and wear-levelled, and the partition is not touched by
// firmware updates. Each Card's Position is one blob in the "positions"
// namespace, keyed by the Card's UID.
class NvsStorage : public sanja::Storage {
public:
    // Initialises NVS (erasing it if its format is unusable) and opens the
    // namespace. Without it, Positions are neither loaded nor saved.
    esp_err_t init();

    std::optional<sanja::Position> loadPosition(const sanja::CardUid& card) override;
    void savePosition(const sanja::CardUid& card, const sanja::Position& position) override;
    void erasePosition(const sanja::CardUid& card) override;

private:
    nvs_handle_t positions_ = 0;
    bool open_ = false;
};
