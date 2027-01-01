#include "Server/AutoUpdater.h"

#include "Core/Debug/BedrockLog.h"
#include "Core/Net/HttpsClient.h"
#include "Core/Net/NetStream.h"

#include <openssl/sha.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace {
    const std::string DOWNLOAD_URL = "https://github.com/Falcon-MC/Falcon/releases/download/";
    constexpr int MAX_REDIRECTS = 5;
    constexpr uint32_t DOWNLOAD_TIMEOUT_SECONDS = 600;
    constexpr size_t MAX_BUILD_SIZE = 1024u * 1024u * 1024u;
    constexpr size_t MAX_DIGEST_SIZE = 4096;

    const char *const PENDING = "pending";
    const char *const STARTED = "started";

    std::filesystem::path beside(const std::filesystem::path &executable, const char *suffix) {
        std::filesystem::path path = executable;
        path += suffix;
        return path;
    }

    std::filesystem::path previousOf(const std::filesystem::path &executable) {
        return beside(executable, ".old");
    }

    std::filesystem::path stateOf(const std::filesystem::path &executable) {
        return beside(executable, ".update");
    }

    std::filesystem::path refusedOf(const std::filesystem::path &executable) {
        return beside(executable, ".refused");
    }

    bool writeText(const std::filesystem::path &path, const std::string &text) {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << text;
        file.close();
        return file.good();
    }

    std::string firstLine(const std::filesystem::path &path) {
        std::ifstream file(path);
        std::string line;
        std::getline(file, line);
        return line;
    }

    // a release's file is answered from another host: each hop stays on https
    bool download(std::string url, size_t maxSize, std::string &body) {
        for (int hop = 0; hop <= MAX_REDIRECTS; ++hop) {
            if (url.rfind("https://", 0) != 0)
                return false;

            HttpsClient::Request request;
            request.mUrl = url;
            request.mHeaders = {{"User-Agent", "Falcon"}, {"Accept", "application/octet-stream"}};
            request.mTimeoutSeconds = DOWNLOAD_TIMEOUT_SECONDS;
            request.mMaxResponseBytes = maxSize;
            NetStream stream;
            HttpsClient::Response response = HttpsClient::perform(request, stream);
            if (!response.mCompleted) {
                LOG_WARN(LogAreaID::Server, "Could not download the update: %s", response.mErrorMessage.c_str());
                return false;
            }
            if (response.mStatus == 200) {
                body = std::move(response.mBody);
                return true;
            }
            if (response.mStatus < 300 || response.mStatus > 399) {
                LOG_WARN(LogAreaID::Server, "Could not download the update: status %d", response.mStatus);
                return false;
            }

            url.clear();
            for (const auto &header: response.mHeaders) {
                std::string name = header.first;
                std::transform(name.begin(), name.end(), name.begin(),
                               [](unsigned char c) { return (char) std::tolower(c); });
                if (name == "location")
                    url = header.second;
            }
        }
        return false;
    }

    std::string digestOf(const std::string &data) {
        static const char *const HEX = "0123456789abcdef";
        unsigned char digest[SHA256_DIGEST_LENGTH];
        SHA256(reinterpret_cast<const unsigned char *>(data.data()), data.size(), digest);
        std::string text;
        for (const unsigned char byte: digest) {
            text += HEX[byte >> 4];
            text += HEX[byte & 15];
        }
        return text;
    }
}

std::string AutoUpdater::assetName() {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    return "FalconServer.exe";
#elif defined(__linux__) && !defined(__ANDROID__) && defined(__x86_64__)
    return "FalconServer-linux-x64";
#elif defined(__APPLE__) && defined(__aarch64__)
    return "FalconServer-macos-arm64";
#else
    return {};
#endif
}

std::filesystem::path AutoUpdater::executablePath() {
    std::error_code error;
#if defined(_WIN32)
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), (DWORD) path.size()));
    return path;
#elif defined(__APPLE__)
    std::string path(4096, '\0');
    uint32_t size = (uint32_t) path.size();
    if (_NSGetExecutablePath(path.data(), &size) != 0)
        return {};
    return std::filesystem::canonical(path.c_str(), error);
#else
    return std::filesystem::read_symlink("/proc/self/exe", error);
#endif
}

std::string AutoUpdater::digestIn(const std::string &text) {
    std::string digest = text.substr(0, text.find_first_of(" \t\r\n"));
    std::transform(digest.begin(), digest.end(), digest.begin(),
                   [](unsigned char c) { return (char) std::tolower(c); });
    if (digest.size() != 2 * SHA256_DIGEST_LENGTH || digest.find_first_not_of("0123456789abcdef") != std::string::npos)
        return {};
    return digest;
}

bool AutoUpdater::update(const std::string &tag, const std::string &version) {
    const std::string asset = assetName();
    // before the running file moves: a later update of this process still replaces the same one
    static const std::filesystem::path executable = executablePath();
    if (asset.empty() || executable.empty()) {
        LOG_WARN(LogAreaID::Server, "Falcon cannot update itself on this system");
        return false;
    }
    if (isRefused(executable, version)) {
        LOG_WARN(LogAreaID::Server, "Falcon %s did not start here the last time: it is not installed again",
                 version.c_str());
        return false;
    }

    // the running build got this far: it is the one to come back to
    confirm(executable);
    LOG_INFO(LogAreaID::Server, "Downloading Falcon %s...", version.c_str());
    std::string digest;
    std::string data;
    if (!download(DOWNLOAD_URL + tag + "/" + asset + ".sha256", MAX_DIGEST_SIZE, digest)
        || !download(DOWNLOAD_URL + tag + "/" + asset, MAX_BUILD_SIZE, data))
        return false;

    const std::string expected = digestIn(digest);
    if (expected.empty() || digestOf(data) != expected) {
        LOG_ERROR(LogAreaID::Server, "The download of Falcon %s is damaged or was replaced meanwhile: nothing changed",
                  version.c_str());
        return false;
    }

    std::string error;
    if (!install(executable, data, version, error)) {
        LOG_ERROR(LogAreaID::Server, "Could not install Falcon %s: %s", version.c_str(), error.c_str());
        return false;
    }
    LOG_INFO(LogAreaID::Server, "Falcon %s is installed: restart the server to run it", version.c_str());
    return true;
}

bool AutoUpdater::install(const std::filesystem::path &executable, const std::string &data, const std::string &version,
                          std::string &error) {
    std::error_code failure;
    const std::filesystem::path fresh = beside(executable, ".new");
    const std::filesystem::path previous = previousOf(executable);
    const std::filesystem::perms permissions = std::filesystem::status(executable, failure).permissions();
    if (failure) {
        error = failure.message();
        return false;
    }

    if (!writeText(fresh, data)) {
        std::filesystem::remove(fresh, failure);
        error = "cannot write beside the executable";
        return false;
    }
    std::filesystem::permissions(fresh, permissions, failure);
    if (failure) {
        error = failure.message();
        std::filesystem::remove(fresh, failure);
        return false;
    }

    // a second update of the same process: the running build is the one to come back to, and it is there already
    const bool installedBefore = std::filesystem::exists(stateOf(executable), failure);
    if (!installedBefore) {
        std::filesystem::remove(previous, failure);
        // a running file can be renamed on every system, not always written or removed
        std::filesystem::rename(executable, previous, failure);
        if (failure) {
            error = failure.message();
            std::filesystem::remove(fresh, failure);
            return false;
        }
    }
    std::filesystem::rename(fresh, executable, failure);
    if (failure) {
        error = failure.message();
        if (!installedBefore)
            std::filesystem::rename(previous, executable, failure);
        std::filesystem::remove(fresh, failure);
        return false;
    }
    writeText(stateOf(executable), std::string(PENDING) + "\n" + version + "\n");
    return true;
}

AutoUpdater::Recovery AutoUpdater::recover(const std::filesystem::path &executable) {
    std::ifstream file(stateOf(executable));
    std::string state;
    std::string version;
    if (!std::getline(file, state) || !std::getline(file, version))
        return Recovery::None;
    file.close();

    if (state == PENDING) {
        writeText(stateOf(executable), std::string(STARTED) + "\n" + version + "\n");
        return Recovery::None;
    }

    std::error_code failure;
    const std::filesystem::path previous = previousOf(executable);
    const std::filesystem::path failed = beside(executable, ".failed");
    if (!std::filesystem::exists(previous, failure)) {
        std::filesystem::remove(stateOf(executable), failure);
        return Recovery::None;
    }
    std::filesystem::remove(failed, failure);
    std::filesystem::rename(executable, failed, failure);
    if (failure)
        return Recovery::None;
    std::filesystem::rename(previous, executable, failure);
    if (failure) {
        std::filesystem::rename(failed, executable, failure);
        return Recovery::None;
    }
    writeText(refusedOf(executable), version + "\n");
    std::filesystem::remove(stateOf(executable), failure);
    return Recovery::Restored;
}

void AutoUpdater::confirm(const std::filesystem::path &executable) {
    // an update installed since the start waits for its own start
    if (firstLine(stateOf(executable)) != STARTED)
        return;

    std::error_code failure;
    std::filesystem::remove(stateOf(executable), failure);
}

void AutoUpdater::postpone(const std::filesystem::path &executable) {
    std::ifstream file(stateOf(executable));
    std::string state;
    std::string version;
    if (!std::getline(file, state) || !std::getline(file, version) || state != STARTED)
        return;
    file.close();
    writeText(stateOf(executable), std::string(PENDING) + "\n" + version + "\n");
}

bool AutoUpdater::isRefused(const std::filesystem::path &executable, const std::string &version) {
    return firstLine(refusedOf(executable)) == version;
}

void AutoUpdater::restart(const std::filesystem::path &executable, char **arguments) {
#if defined(_WIN32)
    (void) executable;
    (void) arguments;
#else
    if (arguments != nullptr)
        execv(executable.c_str(), arguments);
#endif
}
