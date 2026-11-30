#include "Network/NetherNet/NetherNetIdentity.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace {
    const char *const TEST_DOMAIN = "test.falcon";

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    std::string readAll(const std::filesystem::path &path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    // no key yet: one is generated and saved, and the next startup loads the same key
    void savedAcrossRestarts(const std::filesystem::path &directory) {
        const std::string keyPath = (directory / "identity.pem").string();
        bool saved = false;
        nethernet::Identity first;
        require(first.loadOrGenerate(TEST_DOMAIN, keyPath, saved), "no key generated for a missing file");
        require(saved, "the generated key was not saved");
        const std::string written = readAll(keyPath);
        require(!written.empty(), "the saved key file is empty");

        nethernet::Identity second;
        require(second.loadOrGenerate(TEST_DOMAIN, keyPath, saved) && saved, "the saved key did not load");
        require(second.fingerprint() == first.fingerprint(), "the restart got a different key");
        require(readAll(keyPath) == written, "loading the saved key rewrote it");
        for (const auto &entry: std::filesystem::directory_iterator(directory))
            require(entry.path().filename().string().find(".tmp-") == std::string::npos,
                    "the temporary key file was left behind");
    }

    // a key file that can't be read as a key is left untouched, never replaced by a new key
    void unreadableKeyKept(const std::filesystem::path &directory) {
        const std::filesystem::path keyPath = directory / "damaged.pem";
        {
            std::ofstream out(keyPath, std::ios::binary);
            out << "not a key";
        }
        bool saved = true;
        nethernet::Identity identity;
        require(!identity.loadOrGenerate(TEST_DOMAIN, keyPath.string(), saved), "a damaged key file was accepted");
        require(!saved, "a damaged key file reported saved");
        require(readAll(keyPath) == "not a key", "a damaged key file was overwritten");
    }

    // a read that fails for any reason but a missing file (here: the path is a directory) generates nothing and
    // writes nothing
    void failedReadIsNotMissing(const std::filesystem::path &directory) {
        const std::filesystem::path keyPath = directory / "folder.pem";
        std::filesystem::create_directories(keyPath);
        bool saved = true;
        nethernet::Identity identity;
        require(!identity.loadOrGenerate(TEST_DOMAIN, keyPath.string(), saved), "a failed read generated a key");
        require(!saved, "a failed read reported saved");
        require(std::filesystem::is_directory(keyPath), "a failed read replaced what was at the key path");
    }
}

int main() {
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-nethernet-identity-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        savedAcrossRestarts(directory);
        unreadableKeyKept(directory);
        failedReadIsNotMissing(directory);
    } catch (const std::exception &error) {
        std::clog << "NetherNet identity regression failed: " << error.what() << '\n';
        result = 1;
    }
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
