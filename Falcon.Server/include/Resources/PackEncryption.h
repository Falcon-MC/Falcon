#pragma once

#include <cstddef>
#include <string>

// the encryption the game reads packs in: every file under a key of its own, all of them listed in a contents.json
// that is itself under the key of the pack
class PackEncryption {
public:
    static constexpr size_t KEY_LENGTH = 32;

    static bool isKey(const std::string &key);

    // empty when the system gives no random bytes
    static std::string createKey();

    static bool isEncrypted(const std::string &zip);

    // the same files and the same key give the same archive, so that a client keeps the copy it has. false for an
    // archive that has no manifest or cannot be read
    static bool encrypt(const std::string &zip, const std::string &packId, const std::string &key, std::string &out);
};
