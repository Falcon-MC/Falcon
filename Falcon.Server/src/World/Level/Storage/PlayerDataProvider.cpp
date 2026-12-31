#include "World/Level/Storage/PlayerDataProvider.h"

#include "World/Level/Storage/SaveJournal.h"
#include "Core/NBT/NbtIo.h"
#include "Core/Text/StringUtil.h"
#include "Core/Utility/BinaryStream.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <system_error>
#include <sys/stat.h>
#include <zlib.h>

#ifdef _WIN32
#include <direct.h>
#define MAKE_DIRECTORY(path) _mkdir(path)
#else
#define MAKE_DIRECTORY(path) mkdir(path, 0755)
#endif

namespace {
    const int GZIP_WINDOW_BITS = 15 + 16;
    const int GZIP_MEMORY_LEVEL = 8;
    const size_t DECOMPRESS_CHUNK_SIZE = 32768;

    struct PlayerDataDeflater {
        z_stream mStream{};
        bool mInitialized = false;

        ~PlayerDataDeflater() {
            if (mInitialized)
                deflateEnd(&mStream);
        }

        bool reset() {
            if (mInitialized)
                return deflateReset(&mStream) == Z_OK;

            mStream = {};
            mInitialized = deflateInit2(&mStream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, GZIP_WINDOW_BITS, GZIP_MEMORY_LEVEL,
                                        Z_DEFAULT_STRATEGY) == Z_OK;
            return mInitialized;
        }
    };

    // the server wrote the file: the packet limits would refuse a player with many unlocked recipes
    const EncodingSettings &saveEncodingSettings() {
        static const EncodingSettings settings = []() {
            EncodingSettings save;
            save.mMaxListSize = 1024 * 1024;
            save.mMaxByteArraySize = 32 * 1024 * 1024;
            // the most a 16-bit length holds
            save.mMaxStringLength = 65535;
            return save;
        }();
        return settings;
    }
}

PlayerDataProvider::PlayerDataProvider(const std::string &directory) : mDirectory(directory) {
    MAKE_DIRECTORY(mDirectory.c_str());
}

bool PlayerDataProvider::validXuid(const std::string &xuid) {
    return !xuid.empty() && xuid.size() <= 20 && xuid.find_first_not_of("0123456789") == std::string::npos;
}

bool PlayerDataProvider::isSafeName(const std::string &name) {
    // client-supplied name: no escaping the directory, no path injection; control bytes rejected (a NUL
    // truncates the path)
    if (name.empty() || name.size() > 64 || name == "." || name == "..")
        return false;

    for (const unsigned char character: name) {
        // ':' opens an alternate stream on windows
        if (character == '/' || character == '\\' || character == ':' || character < 0x20)
            return false;
    }

    if (name.find("..") != std::string::npos)
        return false;

#ifdef _WIN32
    // windows only: characters a file name cannot hold, a trailing dot or space it drops, and device
    // names, which open the device whatever the extension
    if (name.find_first_of("<>\"|?*") != std::string::npos || name.back() == '.' || name.back() == ' ')
        return false;

    const std::string stem = StringUtil::toLowerCase(name.substr(0, name.find('.')));
    static const char *const devices[] = {"con",  "prn",  "aux",  "nul",  "com1", "com2", "com3", "com4",
                                          "com5", "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3",
                                          "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
    for (const char *device: devices) {
        if (stem == device)
            return false;
    }
#endif

    return true;
}

std::string PlayerDataProvider::_getPlayerDataPath(const std::string &name) const {
    return mDirectory + "/" + StringUtil::toLowerCase(name) + ".dat";
}

bool PlayerDataProvider::_gzipCompress(const std::string &input, std::string &output) {
    // Player files have independent gzip streams. Keep the work buffers across saves on this thread.
    static thread_local PlayerDataDeflater deflater;
    if (!deflater.reset())
        return false;

    z_stream &stream = deflater.mStream;
    output.resize(deflateBound(&stream, (uLong) input.size()) + 32);

    stream.next_in = (Bytef *) input.data();
    stream.avail_in = (uInt) input.size();
    stream.next_out = (Bytef *) &output[0];
    stream.avail_out = (uInt) output.size();

    const int result = deflate(&stream, Z_FINISH);
    const size_t written = output.size() - stream.avail_out;

    if (result != Z_STREAM_END)
        return false;

    output.resize(written);
    return true;
}

bool PlayerDataProvider::_gzipDecompress(const std::string &input, std::string &output) {
    z_stream stream;
    std::memset(&stream, 0, sizeof(stream));

    if (inflateInit2(&stream, GZIP_WINDOW_BITS) != Z_OK)
        return false;

    stream.next_in = (Bytef *) input.data();
    stream.avail_in = (uInt) input.size();

    output.clear();
    std::string buffer(DECOMPRESS_CHUNK_SIZE, '\0');

    int result;
    do {
        stream.next_out = (Bytef *) &buffer[0];
        stream.avail_out = (uInt) buffer.size();

        result = inflate(&stream, Z_NO_FLUSH);
        if (result != Z_OK && result != Z_STREAM_END) {
            inflateEnd(&stream);
            return false;
        }

        output.append(buffer.data(), buffer.size() - stream.avail_out);
    } while (result != Z_STREAM_END);

    inflateEnd(&stream);
    return true;
}

bool PlayerDataProvider::hasData(const std::string &name) const {
    if (!isSafeName(name))
        return false;

    const std::string path = _getPlayerDataPath(name);
    if (SaveJournal::readPendingPlayer(path))
        return true;
    struct stat info;
    return stat(path.c_str(), &info) == 0;
}

bool PlayerDataProvider::removeData(const std::string &name) const {
    if (!isSafeName(name))
        return false;

    const std::string path = _getPlayerDataPath(name);
    SaveJournal::waitForPlayer(path);
    std::error_code error;
    return std::filesystem::remove(path, error) && !error;
}

bool PlayerDataProvider::loadData(const std::string &name, Tag &outData) const {
    if (!isSafeName(name))
        return false;

    return _loadDataAt(_getPlayerDataPath(name), outData);
}

bool PlayerDataProvider::_loadDataAt(const std::string &path, Tag &outData) {
    std::string compressed;
    if (std::optional<std::string> pending = SaveJournal::readPendingPlayer(path)) {
        compressed = std::move(*pending);
    } else {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open())
            return false;

        std::ostringstream contents;
        contents << file.rdbuf();
        compressed = contents.str();
    }

    std::string decompressed;
    if (!_gzipDecompress(compressed, decompressed))
        return false;

    try {
        ReadOnlyBinaryStream stream(decompressed);
        stream.setEncodingSettings(saveEncodingSettings());
        outData = NbtIo::readTag(stream, NbtVariant::BigEndian);
    } catch (const std::exception &) {
        return false;
    }

    return true;
}

std::string PlayerDataProvider::_getAccountDataPath(const std::string &xuid) const {
    return mDirectory + "/accounts/" + xuid + ".dat";
}

bool PlayerDataProvider::_indexLegacyAccounts() const {
    if (mIndexedLegacyAccounts)
        return true;

    std::error_code error;
    std::filesystem::directory_iterator entries(mDirectory, error);
    const std::filesystem::directory_iterator end;
    std::unordered_map<std::string, std::vector<std::string>> accounts;
    for (; !error && entries != end; entries.increment(error)) {
        const auto &path = entries->path();
        if (path.extension() != ".dat" || !entries->is_regular_file(error))
            continue;

        Tag data;
        if (_loadDataAt(path.string(), data)) {
            const std::string xuid = data.getString(TAG_OWNER_XUID, std::string());
            if (validXuid(xuid))
                accounts[xuid].push_back(path.string());
        }
    }
    if (error)
        return false;
    mLegacyAccounts = std::move(accounts);
    mIndexedLegacyAccounts = true;
    return true;
}

bool PlayerDataProvider::claimData(const std::string &name, const std::string &xuid) const {
    if (!isSafeName(name))
        return false;

    if (xuid.empty()) {
        Tag data;
        std::error_code error;
        if (!hasData(name) && !std::filesystem::exists(_getPlayerDataPath(name), error))
            return !error;
        return !error && loadData(name, data) && data.getString(TAG_OWNER_XUID, std::string()).empty();
    }

    if (!validXuid(xuid))
        return false;

    const std::string account = _getAccountDataPath(xuid);
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(account).parent_path(), error);
    if (error)
        return false;
    if (SaveJournal::readPendingPlayer(account) || std::filesystem::exists(account, error)) {
        Tag data;
        return !error && loadPlayerData(name, xuid, data);
    }
    if (error || !_indexLegacyAccounts())
        return false;

    auto legacy = mLegacyAccounts.find(xuid);
    if (legacy == mLegacyAccounts.end())
        return true;

    const std::string current = _getPlayerDataPath(name);
    const auto matching = std::find(legacy->second.begin(), legacy->second.end(), current);
    if (matching == legacy->second.end() && legacy->second.size() != 1)
        return false;

    const std::string &source = matching != legacy->second.end() ? *matching : legacy->second.front();
    Tag data;
    if (!_loadDataAt(source, data) || data.getString(TAG_OWNER_XUID, std::string()) != xuid)
        return false;
    SaveJournal::waitForPlayer(source);
    std::filesystem::rename(source, account, error);
    if (error)
        return false;

    mLegacyAccounts.erase(legacy);
    return true;
}

bool PlayerDataProvider::loadPlayerData(const std::string &name, const std::string &xuid, Tag &outData) const {
    if (!isSafeName(name))
        return false;
    if (xuid.empty())
        return loadData(name, outData) && outData.getString(TAG_OWNER_XUID, std::string()).empty();
    return validXuid(xuid) && _loadDataAt(_getAccountDataPath(xuid), outData)
           && outData.getString(TAG_OWNER_XUID, std::string()) == xuid;
}

bool PlayerDataProvider::savePlayerData(const std::string &name, const std::string &xuid, const Tag &data,
                                        SaveTransaction *transaction) const {
    if (!isSafeName(name))
        return false;
    if (xuid.empty())
        return claimData(name, xuid) && _saveDataAt(_getPlayerDataPath(name), data, transaction);
    return validXuid(xuid) && data.getString(TAG_OWNER_XUID, std::string()) == xuid
           && _saveDataAt(_getAccountDataPath(xuid), data, transaction);
}

bool PlayerDataProvider::saveData(const std::string &name, const Tag &data) const {
    return isSafeName(name) && _saveDataAt(_getPlayerDataPath(name), data);
}

bool PlayerDataProvider::_saveDataAt(const std::string &path, const Tag &data, SaveTransaction *transaction) {
    if (transaction == nullptr)
        SaveJournal::waitForPlayer(path);
    BinaryStream stream;

    try {
        NbtIo::writeTag(stream, data, NbtVariant::BigEndian);
    } catch (const std::exception &) {
        return false;
    }

    std::string compressed;
    if (!_gzipCompress(stream.getBuffer(), compressed))
        return false;

    if (transaction != nullptr)
        return transaction->addPlayer(path, std::move(compressed));

    // written beside the save, then renamed over it: a crash mid-write leaves the previous save whole
    const std::string pending = path + ".tmp";
    {
        std::ofstream file(pending, std::ios::binary | std::ios::trunc);
        if (!file.is_open())
            return false;

        file.write(compressed.data(), (std::streamsize) compressed.size());
        file.flush();
        if (!file.good())
            return false;
    }

    std::error_code error;
    std::filesystem::rename(pending, path, error);
    return !error;
}
