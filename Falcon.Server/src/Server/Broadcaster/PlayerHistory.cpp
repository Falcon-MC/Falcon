#include "Server/Broadcaster/PlayerHistory.h"

#include "Core/Debug/BedrockLog.h"
#include "Core/Json/Json.h"
#include "Network/JsonText.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <utility>

namespace {

    int64_t nowMillis() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
    }


    std::string friendKey(const std::string &account, const std::string &xuid) {
        return "friend:" + xuid + ':' + account;
    }

}

PlayerHistory::PlayerHistory(std::string path) : mPath(std::move(path)) {
}

void PlayerHistory::load() {
    std::lock_guard<std::mutex> guard(mMutex);
    mLastSeen.clear();

    std::ifstream input(mPath, std::ios::binary);
    if (!input)
        return;

    std::stringstream text;
    text << input.rdbuf();
    const std::unique_ptr<json::Value> root = json::parse(text.str());
    if (root == nullptr || !root->isObject()) {
        LOG_WARN(LogAreaID::Network, "Ignoring the unreadable player history in %s", mPath.c_str());
        return;
    }

    for (const std::string &xuid: root->mKeys) {
        const json::Value *value = root->get(xuid);
        if (value != nullptr && value->isNumber())
            mLastSeen[xuid] = (int64_t) value->number();
    }
}

void PlayerHistory::recordSeen(const std::string &xuid) {
    std::lock_guard<std::mutex> guard(mMutex);
    mLastSeen[xuid] = nowMillis();
    _save();
}

int64_t PlayerHistory::friendLastActive(const std::string &account, const std::string &xuid) {
    std::lock_guard<std::mutex> guard(mMutex);
    const auto seen = mLastSeen.find(xuid);
    const int64_t lastJoin = seen == mLastSeen.end() ? 0 : seen->second;
    const auto [accepted, inserted] = mLastSeen.try_emplace(friendKey(account, xuid),
                                                          lastJoin > 0 ? lastJoin : nowMillis());
    if (inserted)
        _save();
    return std::max(lastJoin, accepted->second);
}

void PlayerHistory::recordFriendAccepted(const std::string &account, const std::string &xuid) {
    std::lock_guard<std::mutex> guard(mMutex);
    mLastSeen[friendKey(account, xuid)] = nowMillis();
    _save();
}

void PlayerHistory::_save() const {
    std::error_code ignored;
    const std::filesystem::path parent = std::filesystem::path(mPath).parent_path();
    if (!parent.empty())
        std::filesystem::create_directories(parent, ignored);

    std::ostringstream json;
    json << "{";
    bool first = true;
    for (const auto &entry: mLastSeen) {
        json << (first ? "\n  " : ",\n  ") << JsonText::quote(entry.first) << ": " << entry.second;
        first = false;
    }
    json << "\n}\n";

    const std::string temporary = mPath + ".tmp";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) {
            LOG_WARN(LogAreaID::Network, "Could not write the player history to %s", mPath.c_str());
            return;
        }
        output << json.str();
    }
    std::filesystem::rename(temporary, mPath, ignored);
}
