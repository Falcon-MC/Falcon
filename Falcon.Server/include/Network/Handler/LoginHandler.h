#pragma once

#include "Core/Utility/UUID.h"
#include "Protocol/Types/PlayerAbilityData.h"

#include <string>

class ServerNetworkHandler;
class ServerPlayer;
class NetworkIdentifier;
class RequestNetworkSettingsPacket;
class LoginPacket;
class ResourcePackClientResponsePacket;
class ResourcePackChunkRequestPacket;

class LoginHandler {
public:
    static void handleRequestNetworkSettings(ServerNetworkHandler &owner, const NetworkIdentifier &id,
                                             const RequestNetworkSettingsPacket &packet);

    static void handleLogin(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player,
                            const LoginPacket &packet);

    static void handleClientToServerHandshake(ServerNetworkHandler &owner, const NetworkIdentifier &id,
                                              ServerPlayer &player);

    static void encryptionEnabled(ServerPlayer &player, bool usesAccountKey);

    // a signed login proves its account only through the handshake: without it, whoever once received the
    // same login could present it again
    static bool requiresEncryption(bool configured, bool signedLogin) {
        return configured || signedLogin;
    }

    static void startEncryption(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player,
                                const std::string &clientPublicKey);

    // reads nothing of a player before the save of its last leave: goes on over the next ticks when it has to wait
    static void claimSave(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player);

    // middlewares, then scripts may hold it first
    static void completeLogin(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player);

    // login success and the resource packs
    static void _finishLogin(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player);

    static void handleResourcePackClientResponse(ServerNetworkHandler &owner, const NetworkIdentifier &id,
                                                 ServerPlayer &player, const ResourcePackClientResponsePacket &packet);

    static void handleResourcePackChunkRequest(ServerNetworkHandler &owner, const NetworkIdentifier &id,
                                               const ResourcePackChunkRequestPacket &packet);

    static void handleSetLocalPlayerAsInitialized(ServerNetworkHandler &owner, ServerPlayer &player);

    static void sendStartGame(ServerNetworkHandler &owner, ServerPlayer &player);

    static void sendAbilities(ServerNetworkHandler &owner, ServerPlayer &player);

    static PlayerAbilityData buildAbilities(ServerNetworkHandler &owner, const ServerPlayer &player);

    // player-list UUID; AddPlayer must reuse it
    static Uuid playerListUuid(const ServerPlayer &player);

    static void sendBiomeDefinitions(ServerNetworkHandler &owner, ServerPlayer &player);

    static void sendItemComponents(ServerNetworkHandler &owner, ServerPlayer &player);

    static void sendActorIdentifiers(ServerNetworkHandler &owner, ServerPlayer &player);

    static void sendCameraPresets(ServerNetworkHandler &owner, ServerPlayer &player);

    static void buildCraftingData(ServerNetworkHandler &owner);

    static void sendCraftingData(ServerNetworkHandler &owner, ServerPlayer &player);

    static void buildCreativeContent(ServerNetworkHandler &owner);

    static void sendCreativeContent(ServerNetworkHandler &owner, ServerPlayer &player);

    static void sendAttributes(ServerNetworkHandler &owner, ServerPlayer &player, bool movementChange = true);

    static void sendAvailableCommands(ServerNetworkHandler &owner, ServerPlayer &player);

    static void addToPlayerList(ServerNetworkHandler &owner, ServerPlayer &player);

    static void removeFromPlayerList(ServerNetworkHandler &owner, ServerPlayer &player);

    static void checkTerrainReady(ServerNetworkHandler &owner, ServerPlayer &player);

    static void registerVanillaDefinitions(ServerNetworkHandler &owner);

private:
    static void admitLogin(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player,
                           bool accountKeyProven);

    static void holdForScripts(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player);

    static void sendPlayerSpawn(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player);
};
