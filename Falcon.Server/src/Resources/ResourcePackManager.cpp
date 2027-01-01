#include "Resources/ResourcePackManager.h"

#include "Core/Archive/ZipArchive.h"
#include "Core/Debug/BedrockLog.h"
#include "Core/Json/Json.h"
#include "Resources/PackDependencies.h"
#include "Resources/PackEncryption.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>

#include <openssl/sha.h>

namespace {

    uint16_t readU16(const std::string &data, size_t offset) {
        return (uint16_t) ((unsigned char) data[offset] | ((unsigned char) data[offset + 1] << 8));
    }

    uint32_t readU32(const std::string &data, size_t offset) {
        return (uint32_t) ((unsigned char) data[offset] | ((unsigned char) data[offset + 1] << 8)
                           | ((unsigned char) data[offset + 2] << 16) | ((unsigned char) data[offset + 3] << 24));
    }

    std::string findJsonString(const std::string &json, const std::string &key) {
        const std::string pattern = "\"" + key + "\"";

        size_t position = json.find(pattern);
        if (position == std::string::npos)
            return std::string();

        position = json.find(':', position + pattern.size());
        if (position == std::string::npos)
            return std::string();

        position = json.find('"', position);
        if (position == std::string::npos)
            return std::string();

        std::string value;
        for (size_t i = position + 1; i < json.size(); i++) {
            if (json[i] == '"')
                return value;
            value.push_back(json[i]);
        }

        return std::string();
    }

    std::string extractObject(const std::string &json, const std::string &key) {
        const std::string pattern = "\"" + key + "\"";
        size_t position = json.find(pattern);
        if (position == std::string::npos)
            return std::string();

        position = json.find('{', position + pattern.size());
        if (position == std::string::npos)
            return std::string();

        int depth = 0;
        for (size_t i = position; i < json.size(); i++) {
            if (json[i] == '{')
                depth++;
            else if (json[i] == '}') {
                depth--;
                if (depth == 0)
                    return json.substr(position, i - position + 1);
            }
        }

        return std::string();
    }

    std::string extractVersion(const std::string &header) {
        const std::string pattern = "\"version\"";
        size_t position = header.find(pattern);
        if (position == std::string::npos)
            return "1.0.0";

        position = header.find('[', position + pattern.size());
        if (position == std::string::npos)
            return "1.0.0";

        const size_t end = header.find(']', position);
        if (end == std::string::npos)
            return "1.0.0";

        std::string numbers;
        std::string current;
        for (size_t i = position + 1; i < end; i++) {
            const char c = header[i];
            if (c >= '0' && c <= '9') {
                current.push_back(c);
            } else if (!current.empty()) {
                numbers += (numbers.empty() ? "" : ".") + current;
                current.clear();
            }
        }
        if (!current.empty())
            numbers += (numbers.empty() ? "" : ".") + current;

        return numbers.empty() ? "1.0.0" : numbers;
    }

}

bool ResourcePackManager::_readWholeFile(const std::string &path, std::string &out, size_t maxBytes) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open())
        return false;

    const std::streamsize size = file.tellg();
    if (size <= 0 || (uint64_t) size > maxBytes)
        return false;

    out.resize((size_t) size);
    file.seekg(0);
    file.read(&out[0], size);
    return file.good();
}

bool ResourcePackManager::_extractZipEntry(const std::string &zip, const std::string &suffix, std::string &out,
                                           size_t maxSize) {
    if (zip.size() < 22)
        return false;

    size_t eocd = std::string::npos;
    const size_t minOffset = zip.size() - std::min<size_t>(zip.size(), 22 + 65535);
    for (size_t i = zip.size() - 22;; --i) {
        if (readU32(zip, i) == 0x06054b50 && readU16(zip, i + 20) == zip.size() - i - 22) {
            eocd = i;
            break;
        }
        if (i == minOffset)
            break;
    }

    if (eocd == std::string::npos)
        return false;

    const uint16_t entryCount = readU16(zip, eocd + 10);
    size_t offset = readU32(zip, eocd + 16);

    for (uint16_t entry = 0; entry < entryCount; entry++) {
        if (offset > eocd || eocd - offset < 46 || readU32(zip, offset) != 0x02014b50)
            return false;

        const uint16_t method = readU16(zip, offset + 10);
        const uint32_t compressedSize = readU32(zip, offset + 20);
        const uint32_t uncompressedSize = readU32(zip, offset + 24);
        const uint16_t nameLength = readU16(zip, offset + 28);
        const uint16_t extraLength = readU16(zip, offset + 30);
        const uint16_t commentLength = readU16(zip, offset + 32);
        const size_t localOffset = readU32(zip, offset + 42);
        if (nameLength + extraLength + commentLength > eocd - offset - 46)
            return false;

        const std::string name = zip.substr(offset + 46, nameLength);
        offset += 46 + nameLength + extraLength + commentLength;

        const bool matches = name.size() >= suffix.size()
                             && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
        if (!matches)
            continue;
        if (uncompressedSize > maxSize || (method == 0 && compressedSize > maxSize))
            return false;

        if (localOffset > eocd || eocd - localOffset < 30 || readU32(zip, localOffset) != 0x04034b50)
            return false;

        const uint16_t localNameLength = readU16(zip, localOffset + 26);
        const uint16_t localExtraLength = readU16(zip, localOffset + 28);
        const size_t dataStart = localOffset + 30 + localNameLength + localExtraLength;

        if (dataStart > eocd || compressedSize > eocd - dataStart)
            return false;

        return ZipArchive::readEntry(std::string_view(zip.data() + dataStart, compressedSize), method,
                                     uncompressedSize, maxSize, out);
    }

    return false;
}

bool ResourcePackManager::_readManifest(const std::string &manifest, std::string &uuid, std::string &version,
                                        std::string &name) {
    const std::string header = extractObject(manifest, "header");
    if (header.empty())
        return false;

    uuid = findJsonString(header, "uuid");
    std::transform(uuid.begin(), uuid.end(), uuid.begin(), [](unsigned char c) { return (char) std::tolower(c); });
    if (uuid != Uuid::fromString(uuid).toString())
        return false;
    version = extractVersion(header);
    name = findJsonString(header, "name");
    return true;
}

std::string ResourcePackManager::_sha256(const std::string &data) {
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char *>(data.data()), data.size(), digest);
    return std::string(reinterpret_cast<const char *>(digest), SHA256_DIGEST_LENGTH);
}

std::string ResourcePackManager::_keptKeyOf(const std::string &uuid) const {
    // the uuid comes from the pack and becomes a file name
    if (uuid.size() != 36 || uuid.find_first_not_of("0123456789abcdefABCDEF-") != std::string::npos)
        return {};
    const std::filesystem::path path = std::filesystem::path(mKeyFolder) / (uuid + ".key");
    std::string key;
    std::error_code error;
    if (std::filesystem::exists(path, error)) {
        if (!_readWholeFile(path.string(), key))
            return {};
        while (!key.empty() && std::isspace((unsigned char) key.back()))
            key.pop_back();
        return PackEncryption::isKey(key) ? key : std::string();
    }

    key = PackEncryption::createKey();
    std::filesystem::create_directories(mKeyFolder, error);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << key << '\n';
    file.close();
    return file ? key : std::string();
}

bool ResourcePackManager::_loadPackBytes(std::string data, const std::string &label, const std::string &givenKey,
                                         size_t maxManifestSize) {
    std::string manifest;
    if (!_extractZipEntry(data, "manifest.json", manifest, maxManifestSize)) {
        LOG_WARN(LogAreaID::Resource, "Resource pack %s has no readable manifest.json", label.c_str());
        return false;
    }

    std::string uuid;
    std::string version;
    std::string name;
    if (!_readManifest(manifest, uuid, version, name)) {
        LOG_WARN(LogAreaID::Resource, "Resource pack %s manifest is missing a header uuid", label.c_str());
        return false;
    }

    for (const ResourcePack &existing: mPacks) {
        if (existing.mUuidString == uuid) {
            LOG_WARN(LogAreaID::Resource, "Skipping duplicate resource pack %s (uuid %s already loaded)", label.c_str(),
                     uuid.c_str());
            return false;
        }
    }

    std::string contentKey = givenKey;
    if (!mKeyFolder.empty() && contentKey.empty() && !PackEncryption::isEncrypted(data)) {
        contentKey = _keptKeyOf(uuid);
        if (contentKey.empty() || !_encrypt(data, contentKey)) {
            LOG_ERROR(LogAreaID::Resource, "Could not encrypt resource pack %s with a key of %s: it is not offered",
                      label.c_str(), mKeyFolder.c_str());
            return false;
        }
    }

    ResourcePack pack;
    pack.mDependencyUuids = collectPackDependencyUuids(manifest);
    pack.mUuidString = uuid;
    pack.mUuid = Uuid::fromString(uuid);
    pack.mVersion = version;
    pack.mName = name.empty() ? label : name;
    pack.mData = std::move(data);
    pack.mSize = pack.mData.size();
    pack.mSha256 = _sha256(pack.mData);
    pack.mContentKey = contentKey;

    if (!contentKey.empty())
        LOG_INFO(LogAreaID::Resource, "Resource pack %s is encrypted", pack.mName.c_str());

    mPacks.push_back(std::move(pack));
    mCachedOffer.reset();
    return true;
}

bool ResourcePackManager::_loadPackFile(const std::string &path, const std::string &fileName) {
    std::string data;
    if (!_readWholeFile(path, data, ZipArchive::MAX_ARCHIVE_BYTES)) {
        LOG_WARN(LogAreaID::Resource, "Could not read resource pack %s", fileName.c_str());
        return false;
    }

    std::filesystem::path keyPath = std::filesystem::path(path);
    keyPath.replace_extension(".key");

    std::string key;
    return _applyKeyFile(keyPath.string(), fileName, data, key) && _loadPackBytes(std::move(data), fileName, key);
}

bool ResourcePackManager::_applyKeyFile(const std::string &keyPath, const std::string &label, std::string &data,
                                        std::string &key) {
    key.clear();
    std::error_code error;
    if (!std::filesystem::exists(keyPath, error))
        return true;
    if (std::filesystem::file_size(keyPath, error) != 0 && !_readWholeFile(keyPath, key)) {
        LOG_ERROR(LogAreaID::Resource, "Could not read the key of resource pack %s: it is not offered", label.c_str());
        return false;
    }
    while (!key.empty() && std::isspace((unsigned char) key.back()))
        key.pop_back();

    if (PackEncryption::isEncrypted(data)) {
        if (key.empty())
            LOG_ERROR(LogAreaID::Resource, "Resource pack %s is encrypted and its key is missing: it is not offered",
                      label.c_str());
        return !key.empty();
    }

    if (key.empty()) {
        key = PackEncryption::createKey();
        std::ofstream file(keyPath, std::ios::binary | std::ios::trunc);
        file << key << '\n';
        file.close();
        if (key.empty() || !file) {
            LOG_ERROR(LogAreaID::Resource, "Could not write a key for resource pack %s: it is not offered",
                      label.c_str());
            return false;
        }
        LOG_INFO(LogAreaID::Resource, "Wrote a new key for resource pack %s", label.c_str());
    }
    if (!PackEncryption::isKey(key)) {
        LOG_ERROR(LogAreaID::Resource,
                  "The key of resource pack %s must have %zu characters and no space, or an empty file for a new one: "
                  "it is not offered",
                  label.c_str(), PackEncryption::KEY_LENGTH);
        return false;
    }

    if (!_encrypt(data, key)) {
        LOG_ERROR(LogAreaID::Resource, "Could not encrypt resource pack %s: it is not offered", label.c_str());
        return false;
    }
    return true;
}

bool ResourcePackManager::_encrypt(std::string &data, const std::string &key) {
    std::string manifest, uuid, version, name, encrypted;
    if (!_extractZipEntry(data, "manifest.json", manifest, 1024 * 1024) || !_readManifest(manifest, uuid, version, name)
        || !PackEncryption::encrypt(data, uuid, key, encrypted))
        return false;
    data = std::move(encrypted);
    return true;
}

void ResourcePackManager::_loadFolder(const std::string &path, const std::string &label, bool required) {
    std::error_code error;
    if (!std::filesystem::exists(std::filesystem::path(path) / "manifest.json", error))
        return;

    ZipWriter writer;
    const std::filesystem::path base(path);

    for (const std::filesystem::directory_entry &entry: std::filesystem::recursive_directory_iterator(base, error)) {
        if (!entry.is_regular_file() || entry.path().extension() == ".key")
            continue;

        std::string content;
        if (!_readWholeFile(entry.path().string(), content))
            continue;

        const std::string relative = std::filesystem::relative(entry.path(), base, error).generic_string();
        writer.addFile(relative, content);
    }

    std::string data = writer.finish();
    std::string key;
    if (_applyKeyFile(path + ".key", label, data, key) && _loadPackBytes(std::move(data), label, key))
        mPacks.back().mRequired = required;
}

void ResourcePackManager::loadPluginFolder(const std::string &path, const std::string &label, bool required) {
    namespace fs = std::filesystem;
    std::error_code error;
    if (!fs::is_directory(path, error))
        return;

    const auto report = [&](size_t before) {
        if (mPacks.size() == before)
            return false;
        LOG_INFO(LogAreaID::Resource, "Plugin %s: loaded resource pack %s %s", label.c_str(),
                 mPacks.back().mName.c_str(), mPacks.back().mVersion.c_str());
        return true;
    };

    // A root manifest owns the whole tree, including its subpacks.
    if (fs::exists(fs::path(path) / "manifest.json", error)) {
        const size_t before = mPacks.size();
        _loadFolder(path, label, required);
        report(before);
        return;
    }

    std::vector<fs::path> found;
    for (fs::directory_iterator it(path, error), end; !error && it != end; it.increment(error)) {
        const std::string extension = it->path().extension().string();
        if (it->is_directory(error) || extension == ".zip" || extension == ".mcpack")
            found.push_back(it->path());
    }
    std::sort(found.begin(), found.end());
    if (found.empty())
        LOG_WARN(LogAreaID::Resource, "Plugin %s: no pack in %s, it needs a manifest.json, a folder with one, a .zip or "
                                      "a .mcpack", label.c_str(), path.c_str());

    for (const fs::path &pack: found) {
        const std::string name = pack.filename().string();
        const size_t before = mPacks.size();
        if (!fs::is_directory(pack, error)) {
            if (_loadPackFile(pack.string(), label + "/" + name))
                mPacks.back().mRequired = required;
        } else if (fs::exists(pack / "manifest.json", error)) {
            _loadFolder(pack.string(), label + "/" + name, required);
        } else {
            LOG_WARN(LogAreaID::Resource, "Plugin %s: %s is no resource pack, it has no manifest.json at its root",
                     label.c_str(), name.c_str());
            continue;
        }
        if (!report(before))
            LOG_WARN(LogAreaID::Resource, "Plugin %s: resource pack %s was not loaded", label.c_str(), name.c_str());
    }
}

void ResourcePackManager::loadBundledAddonsFrom(const std::string &directory) {
    std::error_code error;
    const std::filesystem::path root(directory);
    if (!std::filesystem::exists(root, error))
        return;

    for (const std::filesystem::directory_entry &entry: std::filesystem::directory_iterator(root, error)) {
        if (!entry.is_regular_file())
            continue;

        if (entry.path().extension().string() != ".mcaddon")
            continue;

        std::string data;
        if (_readWholeFile(entry.path().string(), data, ZipArchive::MAX_ARCHIVE_BYTES))
            _loadAddon(data);
    }
}

void ResourcePackManager::_loadAddon(const std::string &data) {
    std::vector<ZipEntry> entries;
    if (!ZipArchive::listEntries(data, entries))
        return;

    std::vector<std::string> packRoots;
    for (const ZipEntry &entry: entries) {
        const std::string suffix = "manifest.json";
        if (entry.mName.size() < suffix.size()
            || entry.mName.compare(entry.mName.size() - suffix.size(), suffix.size(), suffix) != 0)
            continue;

        const size_t slash = entry.mName.find_last_of('/');
        packRoots.push_back(slash == std::string::npos ? std::string() : entry.mName.substr(0, slash + 1));
    }

    for (const std::string &packRoot: packRoots) {
        std::string manifest;
        for (const ZipEntry &entry: entries) {
            if (entry.mName == packRoot + "manifest.json") {
                manifest = entry.mData;
                break;
            }
        }

        if (manifest.find("\"resources\"") == std::string::npos)
            continue;

        ZipWriter writer;
        for (const ZipEntry &entry: entries) {
            if (packRoot.empty() || entry.mName.compare(0, packRoot.size(), packRoot) == 0)
                writer.addFile(entry.mName.substr(packRoot.size()), entry.mData);
        }

        _loadPackBytes(writer.finish(), "addon:" + packRoot, std::string());
    }
}

void ResourcePackManager::loadFromDirectory(const std::string &directory) {
    mPacks.clear();
    mCachedOffer.reset();

    std::error_code error;
    if (!std::filesystem::exists(directory, error)) {
        std::filesystem::create_directories(directory, error);
        return;
    }

    for (const std::filesystem::directory_entry &entry: std::filesystem::directory_iterator(directory, error)) {
        if (entry.is_directory()) {
            _loadFolder(entry.path().string(), entry.path().filename().string(), false);
            continue;
        }

        if (!entry.is_regular_file())
            continue;

        const std::string extension = entry.path().extension().string();

        if (extension == ".zip" || extension == ".mcpack") {
            _loadPackFile(entry.path().string(), entry.path().filename().string());
        } else if (extension == ".mcaddon") {
            std::string data;
            if (_readWholeFile(entry.path().string(), data, ZipArchive::MAX_ARCHIVE_BYTES))
                _loadAddon(data);
        }
    }

    LOG_TRACE(LogAreaID::Resource, "Resource pack manager loaded %zu pack(s)", mPacks.size());
}

bool ResourcePackManager::loadCdnConfig(const std::string &path) {
    std::string source;
    if (!_readWholeFile(path, source))
        return false;

    const std::unique_ptr<json::Value> root = json::parse(source);
    const json::Value *entries = root == nullptr ? nullptr : root->get("resource_packs");
    if (entries == nullptr || !entries->isArray()) {
        LOG_ERROR(LogAreaID::Resource, "Failed to parse CDN config");
        return false;
    }

    for (const std::unique_ptr<json::Value> &entry: entries->mArray) {
        if (!entry->isObject())
            continue;

        const json::Value *packId = entry->get("pack_id");
        const json::Value *url = entry->get("url");
        if (packId == nullptr || url == nullptr || !packId->isString() || !url->isString())
            continue;

        const json::Value *version = entry->get("version");
        const std::string wantedVersion = version == nullptr ? std::string() : version->string();

        auto pack = std::find_if(mPacks.begin(), mPacks.end(), [&](const ResourcePack &candidate) {
            return candidate.mUuidString == packId->mString
                   && (wantedVersion.empty() || candidate.mVersion == wantedVersion);
        });

        if (pack == mPacks.end()) {
            LOG_WARN(LogAreaID::Resource, "Mismatch detected between CDN config and required resource packs: %s",
                     packId->mString.c_str());
            continue;
        }

        pack->mCdnUrl = url->mString;
        mCachedOffer.reset();
        LOG_INFO(LogAreaID::Resource, "CDN URL for resource pack %s: %s", pack->mName.c_str(), pack->mCdnUrl.c_str());
    }

    return true;
}

const ResourcePack *ResourcePackOffer::findById(const std::string &uuid) const {
    for (const ResourcePack &pack: mPacks) {
        if (pack.mUuidString == uuid)
            return &pack;
    }
    return nullptr;
}

bool ResourcePackManager::replacePluginPacks(const std::string &owner,
                                             std::vector<std::pair<std::string, std::string>> archives,
                                             bool required) {
    ResourcePackManager staged;
    staged.mKeyFolder = mKeyFolder;
    for (auto &[data, key]: archives) {
        if (PackEncryption::isKey(key) && !PackEncryption::isEncrypted(data) && !_encrypt(data, key))
            return false;
        if (!staged._loadPackBytes(std::move(data), owner, key, 1024 * 1024))
            return false;
    }

    for (const auto &pack: staged.mPacks) {
        const auto conflicts = [&](const ResourcePack &active) {
            return active.mUuid == pack.mUuid
                   && (active.mSha256 != pack.mSha256 || active.mContentKey != pack.mContentKey);
        };
        if (std::any_of(mPacks.begin(), mPacks.end(), conflicts))
            return false;
        for (const auto &[source, stack]: mPluginStacks) {
            if (source != owner && std::any_of(stack.mPacks.begin(), stack.mPacks.end(), conflicts))
                return false;
        }
    }

    if (staged.mPacks.empty() && !required)
        mPluginStacks.erase(owner);
    else
        mPluginStacks.insert_or_assign(owner, ResourcePackOffer{std::move(staged.mPacks), required});
    mCachedOffer.reset();
    return true;
}

std::shared_ptr<const ResourcePackOffer> ResourcePackManager::getOffer(bool serverRequired) {
    // Bedrock has one acceptance flag for the entire offer.
    const bool required = serverRequired
                          || std::any_of(mPacks.begin(), mPacks.end(), [](const auto &pack) { return pack.mRequired; })
                          || std::any_of(mPluginStacks.begin(), mPluginStacks.end(),
                                         [](const auto &stack) { return stack.second.mRequired; });
    if (mCachedOffer != nullptr && mCachedOffer->mRequired == required)
        return mCachedOffer;

    auto offer = std::make_shared<ResourcePackOffer>(ResourcePackOffer{mPacks, required});
    for (const auto &[source, stack]: mPluginStacks) {
        for (const auto &pack: stack.mPacks) {
            if (offer->findById(pack.mUuidString) == nullptr)
                offer->mPacks.push_back(pack);
        }
    }
    // the client uses the CDN only when every pack it is missing has a url
    const auto isHosted = [](const ResourcePack &pack) { return !pack.mCdnUrl.empty(); };
    if (std::any_of(offer->mPacks.begin(), offer->mPacks.end(), isHosted)) {
        for (const ResourcePack &pack: offer->mPacks) {
            if (!isHosted(pack))
                LOG_WARN(LogAreaID::Resource,
                         "Resource pack %s has no CDN URL: players missing it download every pack from the server",
                         pack.mName.c_str());
        }
    }
    mCachedOffer = offer;
    return offer;
}

std::shared_ptr<const ResourcePackOffer> ResourcePackManager::replaceOffer(
        const ResourcePackOffer &current, const FalconResourcePackOfferEntry *entries, uint32_t count, bool required) {
    constexpr size_t MAX_ARCHIVE_BYTES = 128 * 1024 * 1024;
    constexpr size_t MAX_MANIFEST_BYTES = 1024 * 1024;
    auto offer = std::make_shared<ResourcePackOffer>();
    offer->mRequired = required;
    offer->mPacks.reserve(count);

    size_t total = 0;
    ResourcePackManager archives;
    for (uint32_t i = 0; i < count; ++i) {
        const auto &entry = entries[i];
        const auto &archive = entry.archive;
        const std::string key = archive.contentKey != nullptr ? archive.contentKey : "";
        ResourcePack pack;
        if (archive.size == 0) {
            const auto *existing = entry.id != nullptr ? current.findById(entry.id) : nullptr;
            if (existing == nullptr)
                return nullptr;
            pack = *existing;
            // kept as it was offered: without its key an encrypted pack does not open
            if (!key.empty())
                pack.mContentKey = key;
        } else {
            if (archive.data == nullptr || archive.size > MAX_ARCHIVE_BYTES - total)
                return nullptr;
            total += archive.size;
            if (!archives._loadPackBytes(std::string(archive.data, archive.size), "login offer", key,
                                         MAX_MANIFEST_BYTES))
                return nullptr;
            pack = std::move(archives.mPacks.back());
            archives.mPacks.pop_back();
            if (entry.id != nullptr && pack.mUuidString != entry.id)
                return nullptr;
        }
        if (offer->findById(pack.mUuidString) != nullptr)
            return nullptr;
        offer->mRequired = offer->mRequired || pack.mRequired;
        offer->mPacks.push_back(std::move(pack));
    }
    return offer;
}

std::vector<std::string> ResourcePackManager::getLoadedUuids() const {
    std::vector<std::string> uuids;
    uuids.reserve(mPacks.size());
    for (const ResourcePack &pack: mPacks)
        uuids.push_back(pack.mUuidString);
    return uuids;
}

size_t ResourcePackManager::pruneUnsatisfied(const std::vector<std::string> &availableUuids) {
    size_t removed = 0;

    for (size_t i = 0; i < mPacks.size();) {
        bool satisfied = true;
        for (const std::string &dependency: mPacks[i].mDependencyUuids) {
            if (std::find(availableUuids.begin(), availableUuids.end(), dependency) == availableUuids.end()) {
                satisfied = false;
                break;
            }
        }

        if (satisfied) {
            ++i;
            continue;
        }

        mPacks.erase(mPacks.begin() + (long) i);
        removed++;
    }

    if (removed != 0)
        mCachedOffer.reset();
    return removed;
}
