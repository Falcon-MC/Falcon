#pragma once

#include "Core/Utility/UUID.h"
#include <falcon/falcon_api.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class ResourcePack {
public:
    Uuid mUuid;
    std::string mUuidString;
    std::string mVersion;
    std::string mName;
    std::string mContentKey;
    std::string mData;
    std::string mSha256;
    std::string mCdnUrl;
    uint64_t mSize = 0;
    std::vector<std::string> mDependencyUuids;
    bool mRequired = false;
};

struct ResourcePackOffer {
    std::vector<ResourcePack> mPacks;
    bool mRequired = false;

    const ResourcePack *findById(const std::string &uuid) const;
};

class ResourcePackManager {
public:
    // every pack loaded from here on without a key gets one, kept in this folder under its uuid; empty: only the packs
    // that come with a key are encrypted
    void encryptAll(const std::string &keyFolder) {
        mKeyFolder = keyFolder;
    }

    void loadFromDirectory(const std::string &directory);

    void loadBundledAddonsFrom(const std::string &directory);

    bool loadCdnConfig(const std::string &path);

    // A plugin brings one pack at the root or one per immediate subfolder.
    void loadPluginFolder(const std::string &path, const std::string &label, bool required);

    const std::vector<ResourcePack> &getPacks() const {
        return mPacks;
    }

    bool replacePluginPacks(const std::string &owner, std::vector<std::pair<std::string, std::string>> archives,
                            bool required);

    std::shared_ptr<const ResourcePackOffer> getOffer(bool serverRequired);

    static std::shared_ptr<const ResourcePackOffer> replaceOffer(
            const ResourcePackOffer &current, const FalconResourcePackOfferEntry *entries, uint32_t count,
            bool required);

    size_t count() const {
        return mPacks.size();
    }

    std::vector<std::string> getLoadedUuids() const;

    size_t pruneUnsatisfied(const std::vector<std::string> &availableUuids);

private:
    bool _loadPackFile(const std::string &path, const std::string &fileName);

    // encrypts a pack that has a .key file beside it, unless it already is. false when it cannot be done: such a pack
    // is not offered at all, rather than readable
    static bool _applyKeyFile(const std::string &keyPath, const std::string &label, std::string &data,
                              std::string &key);

    bool _loadPackBytes(std::string data, const std::string &label, const std::string &contentKey,
                        size_t maxManifestSize = 1024 * 1024);

    static bool _encrypt(std::string &data, const std::string &key);

    // the kept key of a pack, made the first time; empty when it cannot be kept
    std::string _keptKeyOf(const std::string &uuid) const;

    void _loadFolder(const std::string &path, const std::string &label, bool required);

    void _loadAddon(const std::string &data);

    static bool _readWholeFile(const std::string &path, std::string &out, size_t maxBytes = SIZE_MAX);

    static bool _extractZipEntry(const std::string &zip, const std::string &suffix, std::string &out, size_t maxSize);

    static bool _readManifest(const std::string &manifest, std::string &uuid, std::string &version, std::string &name);

    static std::string _sha256(const std::string &data);

    std::string mKeyFolder;
    std::vector<ResourcePack> mPacks;
    std::map<std::string, ResourcePackOffer> mPluginStacks;
    std::shared_ptr<const ResourcePackOffer> mCachedOffer;
};
