#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class ServerNetworkHandler;
class ServerPlayer;
struct LoadedPlugin;
struct Translatable;

// named audiences: a channel reaches the players that hold its permission and those added to it, and a player may
// chat in one instead of with everybody. Each keeps the list of its players: sending walks that list alone, which is
// made again only after a right changed or somebody came or left
class MessageChannels {
public:
    explicit MessageChannels(ServerNetworkHandler &owner);

    // prefix goes before the names in its chat; without a permission it only reaches the players added to it. False
    // for an empty or taken name. The channel goes with the plugin that made it
    bool add(const std::string &name, const std::string &permission, const std::string &prefix = "",
             const LoadedPlugin *plugin = nullptr);

    // false for an unknown channel or the one of another plugin
    bool remove(const std::string &name, const LoadedPlugin *plugin = nullptr);

    void clearPlugin(const LoadedPlugin &plugin);

    void forgetPlayer(const ServerPlayer &player);

    std::vector<std::string> names() const;

    // until the player leaves the server; false for an unknown channel
    bool addPlayer(const std::string &name, const ServerPlayer &player);

    // false for a player that was not added; one that holds the permission is still reached
    bool removePlayer(const std::string &name, const ServerPlayer &player);

    bool reaches(const std::string &name, const ServerPlayer &player) const;

    // good until the next change of rights or players: copy it to keep it through a plugin's code
    const std::vector<ServerPlayer *> &audience(const std::string &name);

    // a player spawned, or became or stopped being an operator
    void refresh();

    // how many players it reached; nothing for an unknown channel
    std::optional<size_t> send(const std::string &name, const std::string &message);

    std::optional<size_t> send(const std::string &name, const Translatable &message);

    // where the player's chat goes from now on, an empty name for the public chat; false for a channel that does not
    // reach the player
    bool setChat(const ServerPlayer &player, const std::string &name);

    // empty for the public chat. The name stays after the channel is gone or shuts the player out: ChatHandler tells
    // them, so that what they meant for a few is never said to everybody
    std::string chatOf(const ServerPlayer &player) const;

    std::string prefixOf(const std::string &name) const;

private:
    struct Channel {
        std::string mPermission;
        std::string mPrefix;
        const LoadedPlugin *mPlugin = nullptr;
        std::unordered_set<int64_t> mAdded;
        std::vector<ServerPlayer *> mAudience;
        uint64_t mPermissionRevision = 0;
        uint64_t mPlayerRevision = 0;
    };

    bool _reaches(const Channel &channel, const ServerPlayer &player) const;

    ServerNetworkHandler &mOwner;
    std::map<std::string, Channel> mChannels;
    std::unordered_map<int64_t, std::string> mChats;
    // starts above the one of a new channel, whose list is still to be made
    uint64_t mPlayerRevision = 1;
};
