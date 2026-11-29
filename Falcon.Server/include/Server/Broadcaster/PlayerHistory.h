#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>

/**
 * When each friend last joined through the broadcaster, so friends who stopped playing can be removed to keep
 * room in the friends list.
 */
class PlayerHistory {
public:
    explicit PlayerHistory(std::string path);

    void load();

    void recordSeen(const std::string &xuid);

    int64_t friendLastActive(const std::string &account, const std::string &xuid);

    void recordFriendAccepted(const std::string &account, const std::string &xuid);

private:
    void _save() const;

    std::string mPath;
    mutable std::mutex mMutex;
    std::map<std::string, int64_t> mLastSeen;
};
