#include "Resources/PackEncryption.h"

#include "Core/Archive/ZipArchive.h"
#include "Core/Json/Json.h"

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

#include <algorithm>
#include <climits>
#include <cstdint>
#include <map>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

namespace {
    // version 0, then the magic number, both in little endian
    constexpr std::string_view SIGNATURE("\x00\x00\x00\x00\xFC\xB9\xCF\x9B", 8);
    constexpr size_t PACK_ID_OFFSET = 16;
    constexpr size_t HEADER_LENGTH = 256;
    constexpr size_t MAX_PACK_ID_LENGTH = 238;

    const std::string MANIFEST = "manifest.json";
    const std::string CONTENTS = "contents.json";
    const std::string SUBPACKS = "subpacks/";

    bool startsWith(const std::string &value, const std::string &prefix) {
        return value.compare(0, prefix.size(), prefix) == 0;
    }

    bool endsWith(const std::string &value, const std::string &suffix) {
        return value.size() >= suffix.size()
               && value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
    }

    // the game reads these before it has the key
    bool staysReadable(const std::string &path) {
        return path == MANIFEST || path == "pack_icon.png" || path == "bug_pack_icon.png"
               || path == "texts/languages.json" || (startsWith(path, "texts/") && endsWith(path, ".lang"));
    }

    // 256 bits, 8 bits of feedback, and the start of the key for a first block
    bool encryptBytes(const std::string &data, const std::string &key, std::string &out) {
        if (data.size() > (size_t) INT_MAX)
            return false;

        const std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> cipher(EVP_CIPHER_CTX_new(),
                                                                                     &EVP_CIPHER_CTX_free);
        const auto *keyBytes = reinterpret_cast<const unsigned char *>(key.data());
        if (cipher == nullptr
            || EVP_EncryptInit_ex(cipher.get(), EVP_aes_256_cfb8(), nullptr, keyBytes, keyBytes) != 1)
            return false;

        out.resize(data.size());
        int written = 0;
        return data.empty()
               || (EVP_EncryptUpdate(cipher.get(), reinterpret_cast<unsigned char *>(out.data()), &written,
                                     reinterpret_cast<const unsigned char *>(data.data()), (int) data.size())
                           == 1
                   && written == (int) data.size());
    }

    // letters and digits: the client hands keys around as text
    std::string keyFrom(const unsigned char *bytes) {
        static constexpr char ALPHABET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
        std::string key(PackEncryption::KEY_LENGTH, '0');
        for (size_t index = 0; index < key.size(); ++index)
            key[index] = ALPHABET[bytes[index] % (sizeof(ALPHABET) - 1)];
        return key;
    }

    // a key never serves two contents: with the same first block, two files would show where they start to differ
    bool fileKey(const std::string &packKey, const std::string &path, const std::string &data, std::string &key) {
        unsigned char digest[SHA256_DIGEST_LENGTH];
        SHA256(reinterpret_cast<const unsigned char *>(data.data()), data.size(), digest);
        std::string subject = path;
        subject.push_back('\0');
        subject.append(reinterpret_cast<const char *>(digest), sizeof(digest));

        unsigned char bytes[EVP_MAX_MD_SIZE];
        unsigned int length = 0;
        if (HMAC(EVP_sha256(), packKey.data(), (int) packKey.size(),
                 reinterpret_cast<const unsigned char *>(subject.data()), subject.size(), bytes, &length)
                    == nullptr
            || length < PackEncryption::KEY_LENGTH)
            return false;
        key = keyFrom(bytes);
        return true;
    }

    // empty key for a file that is not encrypted
    using Keys = std::vector<std::pair<std::string, std::string>>;

    bool contentsOf(const Keys &keys, const std::string &packId, const std::string &packKey, std::string &out) {
        std::string list = "{\"version\":1,\"content\":[";
        for (const auto &[path, key]: keys) {
            if (list.back() != '[')
                list += ',';
            list += "{\"path\":" + json::quote(path);
            if (!key.empty())
                list += ",\"key\":" + json::quote(key);
            list += '}';
        }
        list += "]}";

        std::string encrypted;
        if (!encryptBytes(list, packKey, encrypted))
            return false;

        out.assign(SIGNATURE);
        out.resize(PACK_ID_OFFSET, '\0');
        out += (char) packId.size();
        out += packId;
        out.resize(HEADER_LENGTH, '\0');
        out += encrypted;
        return true;
    }

    // the folder of the manifest, which some archives hold one level down
    bool findRoot(const std::vector<ZipEntry> &files, std::string &root) {
        const ZipEntry *manifest = nullptr;
        for (const ZipEntry &file: files) {
            if ((file.mName == MANIFEST || endsWith(file.mName, "/" + MANIFEST))
                && (manifest == nullptr || file.mName.size() < manifest->mName.size()))
                manifest = &file;
        }
        if (manifest == nullptr)
            return false;
        root = manifest->mName.substr(0, manifest->mName.size() - MANIFEST.size());
        return true;
    }

    // the game opens a subpack as a pack of its own, with its own contents.json
    std::string subpackOf(const std::string &path) {
        if (!startsWith(path, SUBPACKS))
            return std::string();
        const size_t end = path.find('/', SUBPACKS.size());
        return end == std::string::npos ? std::string() : path.substr(0, end + 1);
    }
}

bool PackEncryption::isKey(const std::string &key) {
    return key.size() == KEY_LENGTH
           && std::all_of(key.begin(), key.end(), [](char character) { return character > ' ' && character <= '~'; });
}

std::string PackEncryption::createKey() {
    unsigned char bytes[KEY_LENGTH];
    return RAND_bytes(bytes, (int) sizeof(bytes)) == 1 ? keyFrom(bytes) : std::string();
}

bool PackEncryption::isEncrypted(const std::string &zip) {
    std::vector<ZipEntry> files;
    std::string root;
    if (!ZipArchive::listEntries(zip, files) || !findRoot(files, root))
        return false;

    return std::any_of(files.begin(), files.end(), [&](const ZipEntry &file) {
        return file.mName == root + CONTENTS && file.mData.compare(0, SIGNATURE.size(), SIGNATURE) == 0;
    });
}

bool PackEncryption::encrypt(const std::string &zip, const std::string &packId, const std::string &key,
                             std::string &out) {
    std::vector<ZipEntry> files;
    std::string root;
    if (!isKey(key) || packId.empty() || packId.size() > MAX_PACK_ID_LENGTH || !ZipArchive::listEntries(zip, files)
        || !findRoot(files, root))
        return false;

    // a folder is listed in no order of its own
    std::sort(files.begin(), files.end(),
              [](const ZipEntry &left, const ZipEntry &right) { return left.mName < right.mName; });

    ZipWriter writer;
    std::map<std::string, Keys> keysByPack;
    for (const ZipEntry &file: files) {
        // what lies beside the pack in the archive is none of the game's business
        if (!startsWith(file.mName, root))
            continue;
        const std::string path = file.mName.substr(root.size());
        const std::string pack = subpackOf(path);
        const std::string inPack = path.substr(pack.size());
        if (inPack == CONTENTS)
            continue;

        std::string own;
        if (staysReadable(inPack)) {
            writer.addFile(path, file.mData);
        } else {
            std::string encrypted;
            if (!fileKey(key, path, file.mData, own) || !encryptBytes(file.mData, own, encrypted))
                return false;
            writer.addFile(path, encrypted);
        }
        keysByPack[pack].emplace_back(inPack, own);
    }

    for (const auto &[pack, keys]: keysByPack) {
        std::string contents;
        if (!contentsOf(keys, packId, key, contents))
            return false;
        writer.addFile(pack + CONTENTS, contents);
    }
    out = writer.finish();
    return true;
}
