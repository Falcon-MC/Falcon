#pragma once

#include "Core/NBT/Tag.h"

#include <string>
#include <unordered_map>
#include <vector>

class SaveTransaction;

// one .dat file per player: gzipped big endian NBT
class PlayerDataProvider {
public:
    explicit PlayerDataProvider(const std::string &directory);

    bool hasData(const std::string &name) const;

    bool loadData(const std::string &name, Tag &outData) const;

    bool saveData(const std::string &name, const Tag &data) const;

    bool removeData(const std::string &name) const;

    // xuid a save was written for, kept inside it
    static constexpr const char *TAG_OWNER_XUID = "FalconOwnerXuid";

    // world folders can be replaced while their player files remain
    static constexpr const char *TAG_LEVEL_SEED = "FalconLevelSeed";

    bool claimData(const std::string &name, const std::string &xuid) const;
    bool loadPlayerData(const std::string &name, const std::string &xuid, Tag &outData) const;
    bool savePlayerData(const std::string &name, const std::string &xuid, const Tag &data,
                        SaveTransaction *transaction = nullptr) const;

    // no path separators, no traversal; every name used as a file goes through it
    static bool isSafeName(const std::string &name);
    static bool validXuid(const std::string &xuid);

private:
    std::string _getPlayerDataPath(const std::string &name) const;
    std::string _getAccountDataPath(const std::string &xuid) const;
    bool _indexLegacyAccounts() const;
    static bool _loadDataAt(const std::string &path, Tag &outData);
    static bool _saveDataAt(const std::string &path, const Tag &data, SaveTransaction *transaction = nullptr);

    static bool _gzipCompress(const std::string &input, std::string &output);

    static bool _gzipDecompress(const std::string &input, std::string &output);

    std::string mDirectory;
    mutable std::unordered_map<std::string, std::vector<std::string>> mLegacyAccounts;
    mutable bool mIndexedLegacyAccounts = false;
};
