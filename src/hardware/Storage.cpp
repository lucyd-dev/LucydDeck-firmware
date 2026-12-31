// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2024 LucydDev

#include "Storage.hpp"
#include <USB.h>

namespace hardware
{

    Storage::Storage()
    {
    }
    
    Storage::~Storage()
    {
        SPI.end();
    }

    void Storage::begin()
    {
        Serial0.println("Initialize SD Card");
        SPI.setHwCs(false);
        SPI.begin(SD_CLK, SD_MISO, SD_MOSI, SD_SS);
        // SD_CS is 4 (boards/waveshare_esp32s3_touch_lcd_4_3.json), the CH422G expander
        // pin number used by Board::initExpander() for the card's real CS, not a GPIO.
        // SD.begin() passes it to the Arduino SD library as raw GPIO4, which is the GT911
        // INT pin, and reconfigures it as an output driven high. Touch stays on polling
        // (lvgl_v8_port.cpp reads points every LVGL tick) and does not depend on INT.
        // Interrupt-driven touch must not be re-enabled until SD_CS / the expander pin and
        // GT911 INT are separated. Touch input is single-touch: touchpad_read reads only
        // the first point (readPoints(&point, 1, 0)).
        SD.begin(SD_CS);

        uint8_t cardType = SD.cardType();
        if (cardType == CARD_NONE)
        {
            Serial0.println("No SD card attached");
            return;
        }

        uint64_t cardSize = SD.cardSize() / (1024 * 1024);
        Serial0.printf("SD Card Size: %lluMB\n", cardSize);

        // The card is mounted, so nothing holds an open transfer and nothing has rendered yet.
        // Settle whatever an interrupted one left behind before the boot scan reads the card.
        sweepStaleTransferFiles();
    }

    uint32_t Storage::freeSpaceKb()
    {
        return static_cast<uint32_t>((SD.totalBytes() - SD.usedBytes()) / 1024);
    }

    bool Storage::validateName(const String &name)
    {
        if (name.isEmpty())
            return false;
        if (name == "." || name == "..")
            return false;
        for (unsigned int i = 0; i < name.length(); ++i)
        {
            char c = name[i];
            if (c == '/' || c == '\\')
                return false;
            if (c < 0x20)
                return false;
        }
        return true;
    }

    bool Storage::validateEntityName(const String &name)
    {
        // A name that creates a storage entity: 1 to 64 bytes from a fixed ASCII set, no
        // leading or trailing space. Anything outside the set (`:`, `*`, `?`, `"`, `<`, `>`,
        // `|`), a dot, a separator or a non-ASCII byte is rejected, so the name is a valid FAT
        // long name and cannot reach outside its directory.
        if (name.isEmpty() || name.length() > ENTITY_NAME_MAX_LENGTH)
            return false;
        if (name[0] == ' ' || name[name.length() - 1] == ' ')
            return false;

        for (unsigned int i = 0; i < name.length(); ++i)
        {
            char c = name[i];
            bool allowed = (c >= 'A' && c <= 'Z') ||
                           (c >= 'a' && c <= 'z') ||
                           (c >= '0' && c <= '9') ||
                           c == ' ' || c == '-' || c == '_';
            if (!allowed)
                return false;
        }
        return true;
    }

    usb::ErrorCode Storage::parsePageIdentity(const String &identity, PageIdentity &outPage)
    {
        int slash = identity.indexOf('/');
        if (slash <= 0 || slash >= identity.length() - 1)
            return usb::ErrorCode::ERR_INVALID_PATH;

        String profile = identity.substring(0, slash);
        if (!validateName(profile))
            return usb::ErrorCode::ERR_INVALID_PATH;

        std::optional<uint8_t> pageId = parsePageIdValue(identity.substring(slash + 1));
        if (!pageId.has_value())
            return usb::ErrorCode::ERR_INVALID_PAGE_NAME;

        outPage.profile = profile;
        outPage.id = *pageId;
        return usb::ErrorCode::OK;
    }

    bool Storage::isIconIdentity(const String &identity)
    {
        return validateName(identity) && !hasTransferExtension(identity);
    }

    String Storage::pagePath(const PageIdentity &page)
    {
        return PROFILES_DIR + page.profile + "/" + String(static_cast<unsigned int>(page.id)) + ".json";
    }

    String Storage::iconPath(const String &iconName)
    {
        return IMAGE_DIR + iconName + ".png";
    }

    String Storage::profilePath(const String &profile)
    {
        return PROFILES_DIR + profile;
    }

    std::optional<uint8_t> Storage::parsePageId(const String &filename)
    {
        int dot = filename.indexOf('.');
        if (dot <= 0)
            return std::nullopt;

        if (filename.substring(dot) != ".json")
            return std::nullopt;

        return parsePageIdValue(filename.substring(0, dot));
    }

    std::optional<uint8_t> Storage::parsePageIdValue(const String &id)
    {
        if (id.isEmpty() || id.length() > 3)
            return std::nullopt;

        for (unsigned int i = 0; i < id.length(); ++i)
        {
            if (id[i] < '0' || id[i] > '9')
                return std::nullopt;
        }

        long value = id.toInt();
        if (value < 0 || value > 255)
            return std::nullopt;
        return static_cast<uint8_t>(value);
    }

    bool Storage::hasTransferExtension(const String &name)
    {
        // The firmware appends the extension, so an identity that already carries one is a
        // host mistake, not a filename to be taken literally.
        return endsWithIgnoreCase(name, ".json") || endsWithIgnoreCase(name, ".png");
    }

    bool Storage::endsWithIgnoreCase(const String &name, const char *suffix)
    {
        size_t suffixLength = strlen(suffix);
        if (name.length() < suffixLength)
            return false;
        return name.substring(name.length() - suffixLength).equalsIgnoreCase(suffix);
    }

    unsigned int Storage::sweepStaleTransferFiles()
    {
        unsigned int swept = sweepStaleTransferFilesIn(IMAGE_DIR);

        for (const String &profile : listDir(PROFILES_DIR, true))
            swept += sweepStaleTransferFilesIn(profilePath(profile));

        Serial0.printf("Swept %u stale transfer file(s)\n", swept);
        return swept;
    }

    unsigned int Storage::sweepStaleTransferFilesIn(const String &dir)
    {
        String base = dir;
        if (!base.endsWith("/"))
            base += "/";

        // Collect the names first and let the directory handle close before acting: unlinking or
        // renaming while readdir walks the same directory can skip entries.
        std::vector<String> entries = listDir(dir, false);
        unsigned int swept = 0;

        for (const String &name : entries)
        {
            bool isTemp = endsWithIgnoreCase(name, ".tmp");
            bool isBackup = endsWithIgnoreCase(name, ".bak");
            if (!isTemp && !isBackup)
                continue;

            String path = base + name;
            if (dirExists(path))
                continue;

            if (isTemp)
            {
                // The staging file was never verified by a CRC, so there is nothing worth keeping.
                if (!SD.remove(path.c_str()))
                {
                    Serial0.printf("[ERR] Failed to delete stale transfer file: %s\n", path.c_str());
                    continue;
                }
                Serial0.printf("Removed stale transfer file: %s\n", path.c_str());
                swept++;
                continue;
            }

            // A backup whose target is still there is the duplicate left behind after the swap
            // finished. Without a target the swap stopped between the two renames, so the backup
            // is the last good copy and goes back under the target's name.
            String target = path.substring(0, path.length() - 4);
            if (fileExists(target))
            {
                if (!SD.remove(path.c_str()))
                {
                    Serial0.printf("[ERR] Failed to delete stale backup: %s\n", path.c_str());
                    continue;
                }
                Serial0.printf("Removed stale backup: %s\n", path.c_str());
                swept++;
            }
            else if (SD.rename(path.c_str(), target.c_str()))
            {
                Serial0.printf("Restored backup: %s -> %s\n", path.c_str(), target.c_str());
                swept++;
            }
            else
            {
                Serial0.printf("[ERR] Failed to restore backup: %s\n", path.c_str());
            }
        }

        return swept;
    }

    bool Storage::fileExists(const String &path)
    {
        return SD.exists(path.c_str());
    }

    bool Storage::dirExists(const String &path)
    {
        File dir = SD.open(path.c_str());
        if (!dir)
            return false;

        bool isDirectory = dir.isDirectory();
        dir.close();
        return isDirectory;
    }
    
    std::vector<String> Storage::listDir(const String &dir, bool onlyDirs)
    {
        std::vector<String> fileList;
        File root = SD.open(dir.c_str());
        if (!root || !root.isDirectory())
            return fileList;

        File file = root.openNextFile();
        while (file)
        {
            if (!onlyDirs || (onlyDirs && file.isDirectory()))
            {
                fileList.push_back(String(file.name()));
            }
            file = root.openNextFile();
        }
        root.close();
        return fileList;
    }
    
    

    uint32_t Storage::calculateFileCRC(File &file)
    {
        hashCrc.reset();
        uint8_t buffer[FILE_CHUNK_MAX_SIZE];
        while (file.available())
        {
            size_t bytesRead = file.read(buffer, sizeof(buffer));
            hashCrc.update(buffer, bytesRead);
        }
        return hashCrc.finalize();
    }

    File Storage::openFile(const String &path, const char* mode)
    {
        return SD.open(path.c_str(), mode);
    }

    usb::ErrorCode Storage::createDir(const String &path)
    {
        if (SD.exists(path.c_str()))
            return usb::ErrorCode::OK;

        if (!SD.mkdir(path.c_str()))
        {
            Serial0.printf("[ERR] Failed to create dir: %s\n", path.c_str());
            return usb::ErrorCode::ERR_CREATE;
        }

        Serial0.printf("Dir created: %s\n", path.c_str());
        return usb::ErrorCode::OK;
    }
    
    usb::ErrorCode Storage::renameDir(const String &oldPath, const String &newPath)
    {
        if (!SD.exists(oldPath.c_str()))
            return usb::ErrorCode::ERR_PROFILE_NOT_FOUND;

        if (SD.exists(newPath.c_str()))
            return usb::ErrorCode::ERR_PROFILE_EXISTS;

        if (!SD.rename(oldPath.c_str(), newPath.c_str()))
        {
            Serial0.printf("[ERR] Failed to rename dir from %s to %s\n", oldPath.c_str(), newPath.c_str());
            return usb::ErrorCode::ERR_RENAME;
        }

        Serial0.printf("Dir renamed from %s to %s\n", oldPath.c_str(), newPath.c_str());
        return usb::ErrorCode::OK;
    }

    usb::ErrorCode Storage::deleteDirRecursive(const String &path)
    {
        if (!SD.exists(path.c_str()))
            return usb::ErrorCode::ERR_PROFILE_NOT_FOUND;

        File dir = SD.open(path.c_str());
        if (!dir)
            return usb::ErrorCode::ERR_DELETE;
        if (!dir.isDirectory())
        {
            dir.close();
            return usb::ErrorCode::ERR_DELETE;
        }

        File entry = dir.openNextFile();
        while (entry)
        {
            String entryPath = path + "/" + String(entry.name());
            if (entry.isDirectory())
            {
                if (deleteDirRecursive(entryPath) != usb::ErrorCode::OK)
                {
                    dir.close();
                    return usb::ErrorCode::ERR_DELETE;
                }
            }
            else
            {
                if (deleteFile(entryPath) != usb::ErrorCode::OK)
                {
                    dir.close();
                    return usb::ErrorCode::ERR_DELETE;
                }
            }
            entry = dir.openNextFile();
        }
        dir.close();

        if (!SD.rmdir(path.c_str()))
            return usb::ErrorCode::ERR_DELETE;

        Serial0.printf("Dir deleted: %s\n", path.c_str());
        return usb::ErrorCode::OK;
    }

    usb::ErrorCode Storage::deleteFile(const String &path)
    {
        if (!SD.exists(path.c_str()))
            return usb::ErrorCode::ERR_FILE_NOT_FOUND;

        if (!SD.remove(path.c_str()))
        {
            Serial0.printf("[ERR] Failed to delete file: %s\n", path.c_str());
            return usb::ErrorCode::ERR_DELETE;
        }

        Serial0.printf("File deleted: %s\n", path.c_str());
        return usb::ErrorCode::OK;
    }
    
    usb::ErrorCode Storage::writeFile(const String &data)
    {
        if (receivingFile)
        {
            Serial0.println("[ERR] Already receiving file");
            return usb::ErrorCode::ERR_TRANSFER_BUSY;
        }

        if (file)
            file.close();

        // A failed start must not leave the previous transfer's target behind for `end` to use.
        transferTarget = TransferTarget();

        if (data.isEmpty())
            return usb::ErrorCode::ERR_INVALID_TARGET_TYPE;

        auto targetType = static_cast<usb::TargetType>(data[0]);
        if (targetType != usb::TargetType::TARGET_PAGE && targetType != usb::TargetType::TARGET_ICON)
        {
            Serial0.printf("[ERR] Invalid target type: 0x%02X\n", data[0]);
            return usb::ErrorCode::ERR_INVALID_TARGET_TYPE;
        }

        String identity = data.substring(1);
        String targetPath;
        TransferTarget target;
        target.type = targetType;

        if (targetType == usb::TargetType::TARGET_PAGE)
        {
            PageIdentity page;
            usb::ErrorCode error = parsePageIdentity(identity, page);
            if (error != usb::ErrorCode::OK)
                return error;

            if (!dirExists(profilePath(page.profile)))
                return usb::ErrorCode::ERR_PROFILE_NOT_FOUND;

            targetPath = pagePath(page);
            target.profile = page.profile;
            target.pageId = page.id;
        }
        else
        {
            if (!isIconIdentity(identity))
                return usb::ErrorCode::ERR_INVALID_PATH;

            // Replacing an icon that is already on the card introduces no new name, so a name
            // from the older grammar stays writable. A new name has to pass the entity grammar;
            // the path-safety check above already ran either way.
            if (!validateEntityName(identity) && !fileExists(iconPath(identity)))
                return usb::ErrorCode::ERR_INVALID_PATH;

            targetPath = iconPath(identity);
            target.iconName = identity;
        }

        String tempPath = targetPath + ".tmp";
        file = SD.open(tempPath.c_str(), FILE_WRITE);
        if (!file)
        {
            Serial0.printf("[ERR] Failed to open file: %s\n", tempPath.c_str());
            return usb::ErrorCode::ERR_FILE_OPEN;
        }

        receivingFile = true;
        lastFileActivityTime = millis();
        transferBytes = 0;
        currentFilePath = targetPath;
        currentTempPath = tempPath;
        transferTarget = target;
        transferCrc.reset();
        Serial0.printf("Creating new file: %s\n", targetPath.c_str());
        return usb::ErrorCode::OK;
    }

    usb::ErrorCode Storage::handleFileChunk(const uint8_t *data, size_t len)
    {
        if (len > FILE_CHUNK_MAX_SIZE)
        {
            Serial0.println("[ERR] Chunk too large");
            return usb::ErrorCode::ERR_CHUNK_TOO_LARGE;
        }

        if (!receivingFile || !file)
        {
            Serial0.println("[ERR] No file open for writing");
            return usb::ErrorCode::ERR_FILE_NOT_OPEN;
        }

        if (len > FILE_TRANSFER_MAX_BYTES - transferBytes)
        {
            Serial0.println("[ERR] Transfer exceeded size budget");
            String tempPath = currentTempPath;
            closeFile();
            removeFile(tempPath);
            receivingFile = false;

            return usb::ErrorCode::ERR_CHUNK_TOO_LARGE;
        }

        lastFileActivityTime = millis();
        size_t written = file.write(data, len);
        if (written != len)
        {
            Serial0.println("[ERR] Failed to write to file");
            String tempPath = currentTempPath;
            closeFile();
            removeFile(tempPath);

            return usb::ErrorCode::ERR_WRITE;
        }

        transferBytes += static_cast<uint32_t>(len);
        transferCrc.update(data, len);

        return usb::ErrorCode::OK;
    }

    void Storage::loop()
    {
        if (receivingFile && (millis() - lastFileActivityTime > FILE_TRANSFER_TIMEOUT))
        {
            Serial0.println("[ERR] File transfer timeout, aborting receive...");
            String tempPath = currentTempPath;
            closeFile();
            removeFile(tempPath);
        }
    }


    usb::ErrorCode Storage::finishFile(const uint32_t expectedCRC)
    {
        if (!receivingFile)
        {
            Serial0.println("[ERR] No file transfer in progress");
            return usb::ErrorCode::ERR_NO_TRANSFER;
        }

        String targetPath = currentFilePath;
        String tempPath = currentTempPath;
        closeFile();

        uint32_t calculatedCRC = transferCrc.finalize();
        if (calculatedCRC != expectedCRC)
        {
            Serial0.printf("[ERR] CRC mismatch: expected 0x%08X, calculated 0x%08X\n", expectedCRC, calculatedCRC);

            removeFile(tempPath);
            return usb::ErrorCode::ERR_CRC;
        }

        // A FAT rename does not replace an existing target, and sync rewrites
        // files that are already on the card. Move the old file aside, swap the
        // new one in, then drop the backup. On failure, put the old file back.
        String backupPath = targetPath + ".bak";
        bool hadTarget = SD.exists(targetPath.c_str());
        if (hadTarget)
        {
            removeFile(backupPath);
            if (!SD.rename(targetPath.c_str(), backupPath.c_str()))
            {
                Serial0.printf("[ERR] Failed to back up file: %s\n", targetPath.c_str());
                removeFile(tempPath);
                return usb::ErrorCode::ERR_FINALIZE;
            }
        }

        if (!SD.rename(tempPath.c_str(), targetPath.c_str()))
        {
            Serial0.printf("[ERR] Failed to finalize file: %s\n", targetPath.c_str());
            if (hadTarget)
                SD.rename(backupPath.c_str(), targetPath.c_str());
            removeFile(tempPath);
            return usb::ErrorCode::ERR_FINALIZE;
        }

        if (hadTarget)
            removeFile(backupPath);

        Serial0.println("File saved successfully");
        return usb::ErrorCode::OK;
    }

    usb::ErrorCode Storage::cancelFileTransfer()
    {
        if (!receivingFile)
        {
            Serial0.println("[ERR] No file transfer in progress");
            return usb::ErrorCode::ERR_NO_TRANSFER;
        }

        Serial0.println("[WARN] File transfer cancelled");
        String tempPath = currentTempPath;
        closeFile();
        removeFile(tempPath);
        return usb::ErrorCode::OK;
    }

    void Storage::closeFile()
    {
        receivingFile = false;
        currentFilePath = "";
        currentTempPath = "";
        if (file)
        {
            file.close();
            file = File();
        }
    }

    void Storage::removeFile(const String &path)
    {
        if (SD.exists(path.c_str()))
        {
            SD.remove(path.c_str());
            Serial0.printf("Removed file: %s\n", path.c_str());
        }
    }

}
