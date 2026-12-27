#pragma once

#include <string>

class CommandOrigin;
class ServerNetworkHandler;
class ServerPlayer;

class ChatHandler {
public:
    static bool canSend(ServerNetworkHandler &owner, CommandOrigin &sender);

    static bool canTranslate(const std::string &name, const std::string &message);

    static bool broadcastChat(ServerNetworkHandler &owner, ServerPlayer &player, const std::string &message);
};
