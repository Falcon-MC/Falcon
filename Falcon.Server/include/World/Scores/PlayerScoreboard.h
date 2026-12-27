#pragma once

#include <string>
#include <vector>

struct LoadedPlugin;
class ServerNetworkHandler;
class ServerPlayer;

// a session's sidebar lives only on that client, outside the world's objectives and identities
class PlayerScoreboard {
public:
    bool active() const {
        return !mObjective.empty();
    }

    const std::string &objective() const {
        return mObjective;
    }

    void show(ServerNetworkHandler &owner, ServerPlayer &player, const LoadedPlugin *plugin, std::string title,
              std::vector<std::string> lines);

    bool remove(ServerNetworkHandler &owner, ServerPlayer &player, const LoadedPlugin *plugin);

    void sync(ServerNetworkHandler &owner, ServerPlayer &player);

private:
    const LoadedPlugin *mPlugin = nullptr;
    std::string mObjective;
    std::string mTitle;
    std::vector<std::string> mLines;
};
