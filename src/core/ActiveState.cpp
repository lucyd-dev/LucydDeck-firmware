// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2024 LucydDev

#include "ActiveState.hpp"
#include <ArduinoJson.h>

namespace core
{
    ActiveState getActiveState(const config::ConfigManager &config)
    {
        return ActiveState{config.getCurrentProfile(), config.getCurrentPageId()};
    }

    String activeStateJson(const ActiveState &state)
    {
        JsonDocument doc;
        doc["profile"] = state.profile;
        if (state.page.has_value())
            doc["page"] = static_cast<unsigned int>(*state.page);
        else
            doc["page"] = nullptr;

        String out;
        serializeJson(doc, out);
        return out;
    }
}
