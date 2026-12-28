#pragma once

#include <cstdint>
#include <unordered_map>
#include <unordered_set>

class Command;
class ServerNetworkHandler;
class ServerPlayer;

// the command list of each client: sent again at most once a tick, and only to a player who would see another one
class CommandLists {
public:
    explicit CommandLists(ServerNetworkHandler &owner);

    // the commands themselves changed: everyone gets their list again
    void refresh();

    // what this player may run may have changed
    void refresh(const ServerPlayer &player);

    // that player's list just went out
    void sent(const ServerPlayer &player);

    void forgetPlayer(const ServerPlayer &player);

    void tick();

    bool shows(const ServerPlayer &player, const Command &command) const;

private:
    // two lists with the same commands and overloads give the same number
    uint64_t _fingerprint(const ServerPlayer &player) const;

    ServerNetworkHandler &mOwner;
    std::unordered_map<int64_t, uint64_t> mSent;
    std::unordered_set<int64_t> mTouched;
    bool mCommandsChanged = false;
};
