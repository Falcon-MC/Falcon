#include "Core/Archive/ZipArchive.h"
#include "Core/Json/Json.h"
#include "Resources/PackEncryption.h"
#include "Resources/ResourcePackManager.h"

#include <openssl/evp.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>

namespace {
    const std::string KEY = "0123456789abcdefghijklmnopqrstuv";
    const std::string PACK_ID = "3f1e2d4c-5b6a-4978-8f0e-1a2b3c4d5e6f";
    const std::string MANIFEST = "{\"format_version\":2,\"header\":{\"name\":\"Secret\",\"uuid\":\"" + PACK_ID
                                 + "\",\"version\":[1,2,3]}}";

    using Files = std::map<std::string, std::string>;

    const Files PLAIN = {{"manifest.json", MANIFEST},
                         {"pack_icon.png", "icon"},
                         {"texts/en_US.lang", "pack.name=Secret"},
                         {"texts/languages.json", "[\"en_US\"]"},
                         {"textures/blocks/stone.png", std::string(5000, 's')},
                         {"ui/hud_screen.json", "{\"hud\":true}"},
                         {"sounds/empty.fsb", ""},
                         {"subpacks/high/textures/blocks/stone.png", "sharp stone"}};

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    std::string archive(const Files &files, const std::string &folder = std::string()) {
        ZipWriter writer;
        for (const auto &[name, data]: files)
            writer.addFile(folder + name, data);
        return writer.finish();
    }

    Files filesOf(const std::string &zip) {
        std::vector<ZipEntry> entries;
        require(ZipArchive::listEntries(zip, entries), "an archive cannot be read");
        Files files;
        for (const ZipEntry &entry: entries)
            files[entry.mName] = entry.mData;
        return files;
    }

    std::string decrypt(const std::string &data, const std::string &key) {
        EVP_CIPHER_CTX *cipher = EVP_CIPHER_CTX_new();
        const auto *bytes = reinterpret_cast<const unsigned char *>(key.data());
        std::string plain(data.size(), '\0');
        int length = 0;
        const bool done = EVP_DecryptInit_ex(cipher, EVP_aes_256_cfb8(), nullptr, bytes, bytes) == 1
                          && (data.empty()
                              || EVP_DecryptUpdate(cipher, reinterpret_cast<unsigned char *>(plain.data()), &length,
                                                   reinterpret_cast<const unsigned char *>(data.data()),
                                                   (int) data.size())
                                         == 1);
        EVP_CIPHER_CTX_free(cipher);
        require(done, "a file cannot be decrypted");
        return plain;
    }

    // as the game opens a pack: the header, then the list under the key of the pack, then each file under its own
    Files open(const Files &encrypted, const std::string &folder, const std::string &key) {
        const std::string &contents = encrypted.at(folder + "contents.json");
        require(contents.size() > 256 && contents.substr(0, 8) == std::string("\0\0\0\0\xFC\xB9\xCF\x9B", 8),
                "the content list has no signature");
        require((size_t) (unsigned char) contents[16] == PACK_ID.size()
                        && contents.substr(17, PACK_ID.size() + 1) == PACK_ID + '\0',
                "the content list does not name the pack");

        const auto root = json::parse(decrypt(contents.substr(256), key));
        const json::Value *content = root == nullptr ? nullptr : root->get("content");
        require(content != nullptr && content->isArray(), "the content list is no list");
        Files plain;
        for (const auto &entry: content->mArray) {
            const std::string path = entry->get("path")->mString;
            const json::Value *own = entry->get("key");
            const std::string &data = encrypted.at(folder + path);
            require(own == nullptr || own->mString.size() == 32, "a file has a key of another length");
            plain[path] = own == nullptr ? data : decrypt(data, own->mString);
        }
        return plain;
    }

    void theGameReadsItBack() {
        std::string zip;
        require(PackEncryption::encrypt(archive(PLAIN), PACK_ID, KEY, zip), "a pack was not encrypted");
        require(!PackEncryption::isEncrypted(archive(PLAIN)) && PackEncryption::isEncrypted(zip),
                "an encrypted pack is not told from a plain one");

        const Files encrypted = filesOf(zip);
        require(encrypted.size() == PLAIN.size() + 2, "the archive lost or gained files");
        for (const char *readable: {"manifest.json", "pack_icon.png", "texts/en_US.lang", "texts/languages.json"})
            require(encrypted.at(readable) == PLAIN.at(readable), std::string(readable) + " is not readable");
        for (const char *secret: {"textures/blocks/stone.png", "ui/hud_screen.json",
                                  "subpacks/high/textures/blocks/stone.png"})
            require(encrypted.at(secret) != PLAIN.at(secret), std::string(secret) + " is readable");

        Files plain = open(encrypted, "", KEY);
        const Files subpack = open(encrypted, "subpacks/high/", KEY);
        require(subpack.size() == 1 && subpack.at("textures/blocks/stone.png") == "sharp stone", "the subpack is lost");
        plain["subpacks/high/textures/blocks/stone.png"] = subpack.at("textures/blocks/stone.png");
        require(plain == PLAIN, "the pack does not decrypt to what it was");
    }

    void sameFilesSameArchive() {
        std::string first, second, changed, nested;
        require(PackEncryption::encrypt(archive(PLAIN), PACK_ID, KEY, first)
                        && PackEncryption::encrypt(archive(PLAIN), PACK_ID, KEY, second) && first == second,
                "clients would download the pack again after a restart");

        Files other = PLAIN;
        other["ui/hud_screen.json"] = "{\"hud\":false}";
        require(PackEncryption::encrypt(archive(other), PACK_ID, KEY, changed), "a changed pack was not encrypted");
        require(filesOf(first).at("ui/hud_screen.json").substr(0, 7)
                        != filesOf(changed).at("ui/hud_screen.json").substr(0, 7),
                "two versions of a file are under the same key");

        Files beside;
        for (const auto &[name, data]: PLAIN)
            beside["Secret/" + name] = data;
        beside["notes.txt"] = "not in the pack";
        require(PackEncryption::encrypt(archive(beside), PACK_ID, KEY, nested) && nested == first,
                "a pack one folder down is not the same pack");
        require(!PackEncryption::encrypt(archive(Files{{"notes.txt", "alone"}}), PACK_ID, KEY, nested),
                "an archive without a manifest was encrypted");
    }

    void write(const std::filesystem::path &path, const std::string &data) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << data;
    }

    std::string read(const std::filesystem::path &path) {
        std::ifstream file(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }

    void keyFiles(const std::filesystem::path &directory) {
        const auto load = [&](ResourcePackManager &packs) { packs.loadFromDirectory(directory.string()); };

        write(directory / "secret.zip", archive(PLAIN));
        {
            ResourcePackManager packs;
            load(packs);
            require(packs.count() == 1 && packs.getPacks()[0].mContentKey.empty()
                            && packs.getPacks()[0].mData == archive(PLAIN),
                    "a pack without a key was changed");
        }

        write(directory / "secret.key", KEY + "\r\n");
        std::string served;
        {
            ResourcePackManager packs;
            load(packs);
            require(packs.count() == 1 && packs.getPacks()[0].mContentKey == KEY, "the key was not taken");
            served = packs.getPacks()[0].mData;
            require(packs.getPacks()[0].mSize == served.size() && open(filesOf(served), "", KEY).size() == 7,
                    "a pack with a key is not sent encrypted");
            require(read(directory / "secret.zip") == archive(PLAIN), "the pack on the disk was changed");
        }

        // one that is encrypted already goes out as it is
        write(directory / "secret.zip", served);
        {
            ResourcePackManager packs;
            load(packs);
            require(packs.count() == 1 && packs.getPacks()[0].mData == served, "a pack was encrypted twice");
        }

        write(directory / "secret.zip", archive(PLAIN));
        write(directory / "secret.key", "too short");
        {
            ResourcePackManager packs;
            load(packs);
            require(packs.count() == 0, "a pack whose key is no key went out readable");
        }

        write(directory / "secret.key", "");
        {
            ResourcePackManager packs;
            load(packs);
            const std::string made = read(directory / "secret.key");
            require(packs.count() == 1 && made.size() == PackEncryption::KEY_LENGTH + 1
                            && packs.getPacks()[0].mContentKey + "\n" == made,
                    "an empty key file was not given a key");
            open(filesOf(packs.getPacks()[0].mData), "", packs.getPacks()[0].mContentKey);
        }
        std::filesystem::remove(directory / "secret.zip");
        std::filesystem::remove(directory / "secret.key");

        // an empty file of a folder is left out of its pack
        Files filled = PLAIN;
        filled.erase("sounds/empty.fsb");
        for (const auto &[name, data]: filled)
            write(directory / "folder" / name, data);
        write(directory / "folder.key", KEY);
        std::string expected;
        require(PackEncryption::encrypt(archive(filled), PACK_ID, KEY, expected), "a pack was not encrypted");
        {
            ResourcePackManager packs;
            load(packs);
            require(packs.count() == 1 && packs.getPacks()[0].mContentKey == KEY
                            && packs.getPacks()[0].mData == expected,
                    "a folder with a key is not sent encrypted");
        }

        // the packs of plugins: a folder of theirs, or an archive they register
        {
            ResourcePackManager packs;
            packs.loadFolder((directory / "folder").string(), "Plugin");
            require(packs.count() == 1 && packs.getPacks()[0].mData == expected, "a plugin's folder is not encrypted");
        }
        {
            ResourcePackManager packs;
            require(packs.replacePluginPacks("Plugin", {{archive(filled), KEY}}, false), "a plugin's pack was refused");
            const auto offer = packs.getOffer(false);
            require(offer->mPacks.size() == 1 && offer->mPacks[0].mData == expected
                            && offer->mPacks[0].mContentKey == KEY,
                    "a plugin's archive with a key is not encrypted");
        }
    }
}

int main() {
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-packs-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        theGameReadsItBack();
        sameFilesSameArchive();
        keyFiles(directory);
        std::cout << "pack encryption checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
