// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2024 LucydDev

#pragma once

#include <Arduino.h>
#include "config/ConfigManager.hpp"
#include "display/DisplayManager.hpp"
#include "usb/Errors.hpp"
#include "ActiveState.hpp"

namespace usb
{
    class UsbManager;
}

namespace core
{
    class DeckController
    {
    public:
        DeckController(config::ConfigManager &config, display::DisplayManager &display, usb::UsbManager &usbManager);
        usb::ErrorCode setActiveProfile(const String &profileName);
        usb::ErrorCode setActivePage(uint8_t pageId);
        void refreshDisplayedPage();
        void onIconChanged(const String &iconName);
        bool handleInternal(const config::actions::ActionData &action);
        void onProfileRenamed(const String &oldName, const String &newName);
        void onProfileDeleted(const String &name);
        void onPageDeleted(const String &profileName, uint8_t pageId);
        void render();

    private:
        config::ConfigManager &config;
        display::DisplayManager &display;
        usb::UsbManager &usbManager;

        void emitActiveStateIfChanged(const ActiveState &before);
    };
}
