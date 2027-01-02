#include "Server/VersionChecker.h"

#include "BuildInfo.h"
#include "Core/Debug/BedrockLog.h"
#include "Core/Threading/ThreadName.h"
#include "Core/Net/HttpsClient.h"
#include "Network/ConnectionRequest.h"
#include "Server/AutoUpdater.h"

#include <openssl/crypto.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

    struct AvailableUpdate {
        std::mutex mMutex;
        std::atomic<bool> mReady{false};
        std::string mData;
    };

    const auto &availableUpdate() {
        static const auto update = std::make_shared<AvailableUpdate>();
        return update;
    }

    const char *LATEST_RELEASE_URL = "https://api.github.com/repos/Falcon-MC/Falcon/releases/latest";
    const char *NIGHTLY_RELEASE_URL = "https://api.github.com/repos/Falcon-MC/Falcon/releases/tags/nightly";
    // the tag of the nightly never changes: its version is in the title
    const std::string NIGHTLY_TITLE = "Falcon nightly (";

    std::vector<long long> parseVersion(const std::string &version) {
        std::vector<long long> parts;
        std::string current;

        for (size_t i = 0; i <= version.size(); i++) {
            if (i == version.size() || version[i] == '.') {
                if (!current.empty()) {
                    parts.push_back(strtoll(current.c_str(), nullptr, 10));
                    current.clear();
                }
                continue;
            }

            if (version[i] >= '0' && version[i] <= '9')
                current.push_back(version[i]);
        }

        return parts;
    }

    int compareVersions(const std::vector<long long> &left, const std::vector<long long> &right) {
        const size_t count = left.size() > right.size() ? left.size() : right.size();

        for (size_t i = 0; i < count; i++) {
            const long long leftPart = i < left.size() ? left[i] : 0;
            const long long rightPart = i < right.size() ? right[i] : 0;

            if (leftPart < rightPart)
                return -1;
            if (leftPart > rightPart)
                return 1;
        }

        return 0;
    }

    std::string nightlyVersionOf(const std::string &body) {
        const size_t title = body.find(NIGHTLY_TITLE);
        if (title == std::string::npos)
            return {};
        const size_t start = title + NIGHTLY_TITLE.size();
        const size_t end = body.find(')', start);
        return end == std::string::npos ? std::string() : body.substr(start, end - start);
    }

    std::string releaseVersionOf(const std::string &body) {
        const std::string tag = ConnectionRequest::findJsonString(body, "tag_name");
        return !tag.empty() && (tag[0] == 'v' || tag[0] == 'V') ? tag.substr(1) : tag;
    }

    constexpr std::chrono::hours CHECK_INTERVAL(6);

    // one look at a time: two would write the same files
    std::atomic<bool> gLooking{false};
    // the checks started and not over yet
    std::atomic<int32_t> gChecks{0};

    struct LookingScope {
        const bool mTaken = !gLooking.exchange(true);

        ~LookingScope() {
            if (mTaken)
                gLooking.store(false);
        }
    };

    // a check still running as the process ends would use what the exit has already freed: it is given a moment
    struct ExitWait {
        ~ExitWait() {
            for (int32_t tries = 0; tries < 300 && gChecks.load() > 0; ++tries)
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    };

    void waitAtExit() {
        // OpenSSL frees its own first if it starts after this object
        OPENSSL_init_crypto(OPENSSL_INIT_LOAD_CONFIG, nullptr);
        static const ExitWait wait;
    }

    // asked: someone waits for the answer in the console, even when there is nothing new
    void runCheck(AvailableUpdate &update, VersionChecker::Channel channel, bool install, bool asked) {
        // a nightly is ahead of the latest release: it is compared with the nightly out now
        const bool nightly = channel == VersionChecker::Channel::Nightly
                             || (channel == VersionChecker::Channel::Current
                                 && std::string(FalconBuildInfo::kVersion).find("-nightly") != std::string::npos);
        std::string body;
        if (!HttpsClient::get(nightly ? NIGHTLY_RELEASE_URL : LATEST_RELEASE_URL, body))
            return;

        // what was installed since the start counts as current
        static std::string installed;
        const std::string latest = nightly ? nightlyVersionOf(body) : releaseVersionOf(body);
        const std::vector<long long> latestParts = parseVersion(latest);
        const std::vector<long long> currentParts = parseVersion(installed.empty() ? FalconBuildInfo::kVersion
                                                                                   : installed.c_str());

        if (latestParts.empty())
            return;

        if (compareVersions(latestParts, currentParts) <= 0) {
            if (asked)
                LOG_INFO(LogAreaID::Server, "Falcon %s is the newest %s", latest.c_str(),
                         nightly ? "nightly" : "release");
            return;
        }

        if (nightly)
            LOG_WARN(LogAreaID::Server, "A newer nightly is available: %s (you run %s): "
                                        "https://github.com/Falcon-MC/Falcon/releases/tag/nightly",
                     latest.c_str(), FalconBuildInfo::kVersion);
        else
            LOG_INFO(LogAreaID::Server, "A newer version of Falcon is available: %s (current version is %s)",
                     latest.c_str(), FalconBuildInfo::kVersion);
        const std::string tag = ConnectionRequest::findJsonString(body, "tag_name");
        {
            std::lock_guard lock(update.mMutex);
            update.mData = std::move(body);
            update.mReady.store(true, std::memory_order_release);
        }
        if (install && !tag.empty() && AutoUpdater::update(tag, latest))
            installed = latest;
    }

}

VersionChecker::Channel VersionChecker::channelOf(const std::string &setting) {
    if (setting == "release")
        return Channel::Release;
    return setting == "nightly" ? Channel::Nightly : Channel::Current;
}

void VersionChecker::checkForUpdatesAsync(Channel channel, bool install) {
    waitAtExit();
    ++gChecks;
    std::thread worker([update = availableUpdate(), channel, install]() {
        falcon::setCurrentThreadName("Falcon-Version");
        for (;;) {
            {
                const LookingScope looking;
                if (looking.mTaken)
                    runCheck(*update, channel, install, false);
            }
            --gChecks;
            if (!install)
                return;
            std::this_thread::sleep_for(CHECK_INTERVAL);
            ++gChecks;
        }
    });

    worker.detach();
}

bool VersionChecker::updateNow(Channel channel) {
    if (gLooking.load())
        return false;

    waitAtExit();
    ++gChecks;
    std::thread worker([update = availableUpdate(), channel]() {
        falcon::setCurrentThreadName("Falcon-Version");
        const LookingScope looking;
        if (looking.mTaken)
            runCheck(*update, channel, true, true);
        --gChecks;
    });
    worker.detach();
    return true;
}

std::string VersionChecker::takeAvailableUpdate() {
    AvailableUpdate &update = *availableUpdate();
    if (!update.mReady.load(std::memory_order_acquire))
        return {};

    std::lock_guard lock(update.mMutex);
    update.mReady.store(false, std::memory_order_relaxed);
    return std::exchange(update.mData, {});
}
