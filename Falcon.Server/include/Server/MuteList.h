#pragma once

#include <cstdint>
#include <string>
#include <vector>

class ServerNetworkHandler;
class ServerPlayer;

struct MuteEntry {
    std::string mName;
    std::string mXuid;
    std::string mReason;
    std::string mSource;
    int64_t mExpiresAt = 0;

    std::string remaining(const std::string &locale) const;
    std::string notice(const ServerPlayer &player) const;
};

class MuteList {
public:
    MuteList(ServerNetworkHandler &owner, const std::string &path);

    bool mute(const std::string &name, uint32_t seconds, const std::string &reason, const std::string &source);
    bool unmute(const std::string &name);
    void bindAccount(const ServerPlayer &player);

    const MuteEntry *find(const ServerPlayer &player);
    const MuteEntry *find(const std::string &name);
    const std::vector<MuteEntry> &active();

private:
    bool _load();
    bool _save(std::vector<MuteEntry> entries);
    const MuteEntry *_find(const std::string &name, const std::string &xuid);

    ServerNetworkHandler &mOwner;
    std::string mPath;
    std::vector<MuteEntry> mEntries;
    int64_t mNextExpiry = 0;
    bool mLoaded = false;
};
