// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2024 LucydDev

#pragma once

#include <Arduino.h>
#include <optional>
#include "config/ConfigManager.hpp"

namespace core
{
    // The profile/page the deck is currently displaying. Runtime-only: never persisted to SD.
    struct ActiveState
    {
        String profile;
        std::optional<uint8_t> page;

        bool operator==(const ActiveState &other) const
        {
            return profile == other.profile && page == other.page;
        }
    };

    ActiveState getActiveState(const config::ConfigManager &config);
    String activeStateJson(const ActiveState &state);
}
