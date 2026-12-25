#include "Core/Event/EventBus.h"
#include "Core/Event/GameEvents.h"
#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/Handler/ChatHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/MessageChannels.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    const char *const CHANNEL = "factions:12";
    const char *const PERMISSION = "factions.12.chat";

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Channels", "", 1};
        const FalconServerApi &mApi = PluginServerApi::get();
        LoadedPlugin mPlugin;
        FalconPlugin *mHandle = PluginManager::toHandle(mPlugin);

        Arena() {
            mPlugin.mDescription.mName = "Factions";
            mPlugin.mEnabled = true;
        }

        ServerPlayer &join(const std::string &name, uint64_t guid) {
            const NetworkIdentifier id(name, (uint16_t) guid);
            ServerPlayer &player = mOwner.getPlayers().try_emplace(id, id, guid).first->second;
            player.setName(name);
            player.moveToLevel(mOwner.getWorlds().getDefault().getOverworld());
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            mOwner.getChannels().refresh();
            return player;
        }

        static FalconPlayer *handle(ServerPlayer &player) {
            return reinterpret_cast<FalconPlayer *>(&player);
        }
    };

    struct Said {
        int mCount = 0;
        std::string mChannel;
        std::vector<ServerPlayer *> mTargets;
    };

    void onChat(FalconEvent *event, void *userData) {
        const char *channel = PluginServerApi::get().eventChatChannel(event);
        *static_cast<std::string *>(userData) = channel == nullptr ? "public" : channel;
    }

    bool hears(const std::vector<ServerPlayer *> &players, const ServerPlayer &player) {
        return std::find(players.begin(), players.end(), &player) != players.end();
    }

    void audiences(Arena &arena, ServerPlayer &member, ServerPlayer &guest, ServerPlayer &stranger) {
        const FalconServerApi &api = arena.mApi;
        MessageChannels &channels = arena.mOwner.getChannels();
        require(api.registerPermission(arena.mHandle, PERMISSION, FALCON_PERMISSION_DEFAULT_FALSE) == 1
                        && api.registerChannel(arena.mHandle, CHANNEL, PERMISSION, "[Reds] ") == 1,
                "the channel was refused");
        require(api.registerChannel(arena.mHandle, CHANNEL, PERMISSION, nullptr) == 0, "a name was given twice");
        require(channels.audience(CHANNEL).empty(), "a new channel has players");

        api.playerSetPermission(arena.mHandle, Arena::handle(member), PERMISSION, 1);
        require(api.channelAddPlayer(CHANNEL, Arena::handle(guest)) == 1, "a player could not be added");
        require(channels.audience(CHANNEL).size() == 2 && hears(channels.audience(CHANNEL), member)
                        && hears(channels.audience(CHANNEL), guest) && !hears(channels.audience(CHANNEL), stranger),
                "the channel does not reach those it should");
        require(api.channelSendMessage(CHANNEL, "hello") == 2 && api.channelSendMessage("nowhere", "hello") == -1,
                "the number of players reached is wrong");

        api.playerUnsetPermission(arena.mHandle, Arena::handle(member), PERMISSION);
        require(channels.audience(CHANNEL).size() == 1, "the channel kept a player that lost the permission");
        api.playerSetPermission(arena.mHandle, Arena::handle(member), PERMISSION, 1);
        require(api.channelRemovePlayer(CHANNEL, Arena::handle(guest)) == 1
                        && api.channelRemovePlayer(CHANNEL, Arena::handle(guest)) == 0
                        && api.channelRemovePlayer(CHANNEL, Arena::handle(member)) == 0
                        && channels.audience(CHANNEL).size() == 1,
                "taking a player back is wrong");
    }

    void chat(Arena &arena, ServerPlayer &member, ServerPlayer &stranger) {
        const FalconServerApi &api = arena.mApi;
        Said said;
        const uint32_t hook = arena.mOwner.getEventBus().before().mChatSend.subscribe(
                [&said](PlayerChatBeforeEvent &event) {
                    ++said.mCount;
                    said.mChannel = event.mChannel;
                    said.mTargets = event.mTargets == nullptr ? std::vector<ServerPlayer *>() : *event.mTargets;
                });
        std::string told;
        const uint64_t subscription = api.subscribe(arena.mHandle, FALCON_EVENT_PLAYER_CHAT, FALCON_PRIORITY_NORMAL, 0,
                                                    &onChat, &told);

        ChatHandler::broadcastChat(arena.mOwner, member, "to all");
        require(said.mCount == 1 && said.mChannel.empty() && said.mTargets.empty() && told == "public",
                "the public chat changed");

        require(api.playerSetChatChannel(Arena::handle(stranger), CHANNEL) == 0, "a stranger chats in the channel");
        require(api.playerSetChatChannel(Arena::handle(member), CHANNEL) == 1
                        && api.playerChatChannel(Arena::handle(member)) == std::string(CHANNEL),
                "a member cannot chat in the channel");
        ChatHandler::broadcastChat(arena.mOwner, member, "to the reds");
        require(said.mCount == 2 && said.mChannel == CHANNEL && told == CHANNEL && said.mTargets.size() == 1
                        && hears(said.mTargets, member),
                "the message did not go to the channel alone");

        // out of the faction: what was meant for it is said to nobody, then the chat is public again
        api.playerUnsetPermission(arena.mHandle, Arena::handle(member), PERMISSION);
        ChatHandler::broadcastChat(arena.mOwner, member, "a secret");
        require(said.mCount == 2 && api.playerChatChannel(Arena::handle(member)) == nullptr,
                "a message for a closed channel was said");
        ChatHandler::broadcastChat(arena.mOwner, member, "to all again");
        require(said.mCount == 3 && said.mChannel.empty(), "the chat did not become public again");

        api.unsubscribe(subscription);
        arena.mOwner.getEventBus().before().mChatSend.unsubscribe(hook);
    }

    void translations(Arena &arena, ServerPlayer &player) {
        const FalconServerApi &api = arena.mApi;
        const char *const english = "factions.joined=%1$s joined %2$s\nfactions.reds=the Reds\n";
        const char *const french = "factions.joined=%1$s a rejoint %2$s\n";
        require(api.registerTranslations(arena.mHandle, "en_US", english) == 1
                        && api.registerTranslations(arena.mHandle, "fr_FR", french) == 1,
                "the texts were refused");
        const FalconMessagePart parts[] = {{FALCON_MESSAGE_PART_KEY, 2, "factions.joined"},
                                           {FALCON_MESSAGE_PART_TEXT, 0, "Alex"},
                                           {FALCON_MESSAGE_PART_KEY, 0, "factions.reds"}};
        require(api.translate("fr_FR", parts, 3) == std::string("Alex a rejoint the Reds"),
                "the message was not put together in the language");
        require(api.playerSendTranslated(Arena::handle(player), parts, 3) == 1 && api.broadcastTranslated(parts, 3) == 1
                        && api.channelSendTranslated("nowhere", parts, 3) == -1,
                "a valid message was refused, or an unknown channel taken");
        require(api.translate("fr_FR", parts, 2) == nullptr && api.translate("fr_FR", parts + 1, 1) == nullptr
                        && api.translate("fr_FR", nullptr, 0) == nullptr,
                "a message without all its parts, without a key or without anything was taken");
        const FalconMessagePart endless[] = {{FALCON_MESSAGE_PART_KEY, UINT32_MAX, "factions.joined"}};
        require(api.playerSendTranslated(Arena::handle(player), endless, 1) == 0,
                "a wrong number of parameters was taken");
    }

    void leaves(Arena &arena, ServerPlayer &guest) {
        MessageChannels &channels = arena.mOwner.getChannels();
        require(channels.addPlayer(CHANNEL, guest) && channels.setChat(guest, CHANNEL), "the guest is not in");
        const NetworkIdentifier id = guest.getNetworkIdentifier();
        arena.mOwner.erasePlayer(id);
        require(channels.audience(CHANNEL).empty(), "the channel kept a player that left");

        channels.clearPlugin(arena.mPlugin);
        require(channels.names().empty(), "the channel outlived its plugin");
    }
}

int main() {
    try {
        Arena arena;
        ServerPlayer &member = arena.join("Member", 7301);
        ServerPlayer &guest = arena.join("Guest", 7302);
        ServerPlayer &stranger = arena.join("Stranger", 7303);
        audiences(arena, member, guest, stranger);
        chat(arena, member, stranger);
        translations(arena, member);
        leaves(arena, guest);
    } catch (const std::exception &error) {
        std::cout << "FAILED: " << error.what() << std::endl;
        return 1;
    }

    std::cout << "message channel tests passed" << std::endl;
    return 0;
}
