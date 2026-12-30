#include "Server/VersionChecker.h"

#include "BuildInfo.h"
#include "Core/Debug/BedrockLog.h"
#include "Core/Threading/ThreadName.h"
#include "Core/Net/HttpsClient.h"
#include "Network/ConnectionRequest.h"

#include <atomic>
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

    void runCheck(AvailableUpdate &update) {
        // a nightly is ahead of the latest release: it is compared with the nightly out now
        const bool nightly = std::string(FalconBuildInfo::kVersion).find("-nightly") != std::string::npos;
        std::string body;
        if (!HttpsClient::get(nightly ? NIGHTLY_RELEASE_URL : LATEST_RELEASE_URL, body))
            return;

        const std::string latest = nightly ? nightlyVersionOf(body) : releaseVersionOf(body);
        const std::vector<long long> latestParts = parseVersion(latest);
        const std::vector<long long> currentParts = parseVersion(FalconBuildInfo::kVersion);

        if (latestParts.empty())
            return;

        if (compareVersions(latestParts, currentParts) > 0) {
            if (nightly)
                LOG_WARN(LogAreaID::Server, "A newer nightly is available: %s (you run %s): "
                                            "https://github.com/Falcon-MC/Falcon/releases/tag/nightly",
                         latest.c_str(), FalconBuildInfo::kVersion);
            else
                LOG_INFO(LogAreaID::Server, "A newer version of Falcon is available: %s (current version is %s)",
                         latest.c_str(), FalconBuildInfo::kVersion);
            std::lock_guard lock(update.mMutex);
            update.mData = std::move(body);
            update.mReady.store(true, std::memory_order_release);
        }
    }

}

void VersionChecker::checkForUpdatesAsync() {
    std::thread worker([update = availableUpdate()]() {
        falcon::setCurrentThreadName("Falcon-Version");
        runCheck(*update);
    });

    worker.detach();
}

std::string VersionChecker::takeAvailableUpdate() {
    AvailableUpdate &update = *availableUpdate();
    if (!update.mReady.load(std::memory_order_acquire))
        return {};

    std::lock_guard lock(update.mMutex);
    update.mReady.store(false, std::memory_order_relaxed);
    return std::exchange(update.mData, {});
}
