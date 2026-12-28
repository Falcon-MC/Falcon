#pragma once

#include <cstdint>
#include <string>

class NetworkIdentifier;
class PluginManager;
class ServerNetworkHandler;

class PluginPackets {
public:
    static std::string encode(uint32_t header, const std::string &payload);

    static bool onReceive(PluginManager &manager, const NetworkIdentifier &id, std::string &data, bool cancelled);

    // rewritten: set when a plugin changed the bytes
    static bool onSend(PluginManager &manager, const NetworkIdentifier &id, std::string &data,
                       bool *rewritten = nullptr);

    // a packet leaving for this client, once every plugin let it go: the blocks it holds are what the client shows
    // from now on. fromPlugin: a plugin wrote these bytes, the blocks may not be the world's
    static void followBlocks(ServerNetworkHandler &owner, const NetworkIdentifier &id, const std::string &data,
                             bool fromPlugin);

    // a packet of a plugin, header included; false when another plugin held it back
    static bool send(ServerNetworkHandler &owner, const NetworkIdentifier &id, std::string packet);

private:
    static bool _dispatch(PluginManager &manager, uint32_t type, const NetworkIdentifier &id, std::string &data,
                          bool *rewritten, bool cancelled);
};
