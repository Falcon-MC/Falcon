#include "Falcon/Plugin/PluginServerApi.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "BuildInfo.h"
#include "Server/Commands/CommandOrigin.h"
#include "Core/Debug/BedrockLog.h"
#include "Network/ServerNetworkHandler.h"
#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginEvent.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Protocol/Packets/TransferPacket.h"

#include <atomic>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

using namespace PluginApiHelpers;

namespace {
    // script forms count up from 1; plugin forms start far above: both share a player's callbacks
    constexpr uint32_t PLUGIN_FORM_ID_BASE = 0x40000000u;
    std::mutex pendingFormsMutex;
    std::unordered_map<NetworkIdentifier, std::unordered_set<uint32_t>, NetworkIdentifier::Hasher> pendingForms;

    ServerPlayer *spawnedPlayerAt(uint32_t index) {
        uint32_t current = 0;
        for (auto &entry: owner().getPlayers()) {
            if (!entry.second.isSpawned())
                continue;
            if (current == index)
                return &entry.second;
            current++;
        }
        return nullptr;
    }

    const char *serverVersion() {
        return FalconBuildInfo::kVersion;
    }

    void logMessage(FalconPlugin *source, FalconLogLevel level, const char *message) {
        const char *name = plugin(source)->mDescription.mName.c_str();
        const char *text = message == nullptr ? "" : message;
        if (level == FALCON_LOG_ERROR)
            LOG_ERROR(LogAreaID::Server, "[%s] %s", name, text);
        else if (level == FALCON_LOG_WARNING)
            LOG_WARN(LogAreaID::Server, "[%s] %s", name, text);
        else
            LOG_INFO(LogAreaID::Server, "[%s] %s", name, text);
    }

    const char *pluginName(FalconPlugin *source) {
        return plugin(source)->mDescription.mName.c_str();
    }

    const char *pluginDataFolder(FalconPlugin *source) {
        return plugin(source)->mDataFolder.c_str();
    }

    uint32_t onlinePlayerCount() {
        uint32_t count = 0;
        for (auto &entry: owner().getPlayers()) {
            if (entry.second.isSpawned())
                count++;
        }
        return count;
    }

    FalconPlayer *onlinePlayer(uint32_t index) {
        return toHandle(spawnedPlayerAt(index));
    }

    FalconPlayer *findPlayer(const char *name) {
        if (name == nullptr)
            return nullptr;
        return toHandle(owner().getPlayerByName(name));
    }

    const char *playerName(FalconPlayer *target) {
        return hold(player(target)->getName());
    }

    int playerIsOperator(FalconPlayer *target) {
        return player(target)->isOp() ? 1 : 0;
    }

    void playerSendMessage(FalconPlayer *target, const char *message) {
        if (message != nullptr)
            player(target)->sendMessage(message);
    }

    void dispatchFormResponse(ServerPlayer &responder, uint32_t formId, const std::string &response,
                              ServerNetworkHandler::ModalFormOutcome outcome) {
        if (outcome == ServerNetworkHandler::ModalFormOutcome::PlayerQuit)
            return;
        PluginManager *plugins = PluginManager::findWithSubscribers(FALCON_EVENT_PLAYER_FORM_RESPONSE);
        if (plugins == nullptr)
            return;

        PluginEvent answer;
        answer.mType = FALCON_EVENT_PLAYER_FORM_RESPONSE;
        answer.mPlayer = &responder;
        answer.mFormId = formId;
        answer.mFormResponse = response;
        answer.mState = outcome != ServerNetworkHandler::ModalFormOutcome::Answered;
        plugins->dispatch(answer);
    }

    uint32_t playerSendForm(FalconPlayer *target, const char *formJson) {
        static std::atomic<uint32_t> nextFormId{PLUGIN_FORM_ID_BASE};
        if (target == nullptr || formJson == nullptr || *formJson == '\0')
            return 0;

        const uint32_t formId = nextFormId.fetch_add(1);
        const NetworkIdentifier id = player(target)->getNetworkIdentifier();
        const std::string form(formJson);
        std::lock_guard lock(pendingFormsMutex);
        pendingForms[id].insert(formId);
        owner().postToMainThread([id, formId, form] {
            bool pending = false;
            {
                std::lock_guard lock(pendingFormsMutex);
                const auto queued = pendingForms.find(id);
                if (queued != pendingForms.end()) {
                    pending = queued->second.erase(formId) != 0;
                    if (queued->second.empty())
                        pendingForms.erase(queued);
                }
            }

            auto found = owner().getPlayers().find(id);
            if (found == owner().getPlayers().end())
                return;
            if (!pending) {
                dispatchFormResponse(found->second, formId, {}, ServerNetworkHandler::ModalFormOutcome::UserClosed);
                return;
            }

            owner().sendModalForm(found->second, formId, form,
                                  [formId](ServerPlayer &responder, const std::string &response,
                                           ServerNetworkHandler::ModalFormOutcome outcome) {
                                      dispatchFormResponse(responder, formId, response, outcome);
                                  });
        });
        return formId;
    }

    int playerCloseForms(FalconPlayer *target) {
        if (target == nullptr)
            return 0;
        const NetworkIdentifier id = player(target)->getNetworkIdentifier();
        std::lock_guard lock(pendingFormsMutex);
        // Bedrock can queue an unopened request even if a close follows in the same batch.
        pendingForms.erase(id);
        owner().postToMainThread([id] {
            auto &players = owner().getPlayers();
            const auto found = players.find(id);
            if (found != players.end())
                owner().closeAllForms(found->second);
        });
        return 1;
    }

    int playerSetNameTag(FalconPlayer *target, const char *nameTag) {
        if (target == nullptr || nameTag == nullptr)
            return 0;
        owner().updatePlayerNameTag(*player(target), nameTag);
        return 1;
    }

    int playerPing(FalconPlayer *target) {
        return target == nullptr ? -1 : owner().getNetworkHandler().getAveragePing(player(target)->getNetworkIdentifier());
    }

    int playerTransfer(FalconPlayer *target, const char *address, uint32_t port) {
        if (address == nullptr || *address == '\0' || port == 0 || port > 65535)
            return 0;

        const NetworkIdentifier id = player(target)->getNetworkIdentifier();
        TransferPacket packet;
        packet.mAddress = address;
        packet.mPort = (uint16_t) port;
        owner().postToMainThread([id, packet] { owner().sendPacketTo(id, packet); });
        return 1;
    }

    PlayerBossBars::Color bossBarColor(uint32_t color) {
        return color > (uint32_t) PlayerBossBars::Color::White ? PlayerBossBars::Color::Purple
                                                               : (PlayerBossBars::Color) color;
    }

    uint32_t playerAddBossBar(FalconPlayer *target, const char *title, float percent, uint32_t color) {
        return player(target)->getBossBars().add(title == nullptr ? "" : title, percent, bossBarColor(color));
    }

    int playerUpdateBossBar(FalconPlayer *target, uint32_t bar, const char *title, float percent, uint32_t color) {
        return player(target)->getBossBars().update(bar, title == nullptr ? "" : title, percent, bossBarColor(color))
                       ? 1
                       : 0;
    }

    int playerRemoveBossBar(FalconPlayer *target, uint32_t bar) {
        return player(target)->getBossBars().remove(bar) ? 1 : 0;
    }

    void playerKick(FalconPlayer *target, const char *reason) {
        const NetworkIdentifier id = player(target)->getNetworkIdentifier();
        const std::string text = reason == nullptr ? std::string() : std::string(reason);
        owner().postToMainThread([id, text] { owner()._disconnect(id, DisconnectReason::Kicked, text); });
    }

    void broadcastMessage(const char *message) {
        if (message != nullptr)
            owner().broadcastSystemMessage(message);
    }

    uint64_t subscribe(FalconPlugin *source, FalconEventType type, FalconEventPriority priority, int ignoreCancelled,
                       FalconEventHandler handler, void *userData) {
        return PluginManager::getInstance().subscribe(*plugin(source), type, priority, ignoreCancelled != 0, handler,
                                                      userData);
    }

    void unsubscribe(uint64_t subscription) {
        if (!PluginManager::getInstance().unsubscribe(subscription, PluginApiGuard::current()))
            PluginApiGuard::refuse("unsubscribe", PluginApiGuard::Refusal::NotOwner);
    }

    int registerCommand(FalconPlugin *source, const FalconCommandDescriptor *descriptor) {
        if (descriptor == nullptr)
            return 0;
        return PluginManager::getInstance().registerCommand(*plugin(source), *descriptor) ? 1 : 0;
    }

    const char *senderName(FalconCommandSender *source) {
        return hold(sender(source)->getSenderName());
    }

    FalconPlayer *senderPlayer(FalconCommandSender *source) {
        return toHandle(sender(source)->asPlayer());
    }

    void senderSendMessage(FalconCommandSender *source, const char *message) {
        if (message != nullptr)
            sender(source)->sendMessage(message);
    }

    uint64_t scheduleTask(FalconPlugin *source, FalconTask task, void *userData, uint64_t delayTicks,
                          uint64_t periodTicks) {
        if (task == nullptr)
            return 0;
        return PluginManager::getInstance().getScheduler().schedule(*plugin(source), task, userData, delayTicks,
                                                                    periodTicks);
    }

    uint64_t runAsync(FalconPlugin *source, FalconTask work, FalconTask done, void *userData) {
        if (work == nullptr)
            return 0;
        return PluginManager::getInstance().getScheduler().runAsync(*plugin(source), work, done, userData);
    }

    void cancelTask(uint64_t task) {
        if (!PluginManager::getInstance().getScheduler().cancel(task, PluginApiGuard::current()))
            PluginApiGuard::refuse("cancelTask", PluginApiGuard::Refusal::NotOwner);
    }

    FalconServerApi build() {
        FalconServerApi api{};
        api.size = (uint32_t) sizeof(FalconServerApi);
        api.versionMajor = FALCON_API_VERSION_MAJOR;
        api.versionMinor = FALCON_API_VERSION_MINOR;
        PluginServerApi::fillCore(api);
        PluginServerApi::fillEvents(api);
        PluginServerApi::fillEntities(api);
        PluginServerApi::fillPlayers(api);
        PluginServerApi::fillWorld(api);
        PluginServerApi::fillItems(api);
        PluginServerApi::fillPermissions(api);
        PluginServerApi::fillPackets(api);
        PluginServerApi::fillContent(api);
        PluginServerApi::fillServices(api);
        PluginServerApi::fillMaps(api);
        PluginServerApi::fillEffects(api);
        PluginServerApi::fillScoreboard(api);
        PluginServerApi::fillContainers(api);
        PluginServerApi::fillData(api);
        PluginServerApi::fillCommands(api);
        PluginServerApi::fillWorldQueries(api);
        PluginServerApi::fillActors(api);
        PluginServerApi::fillAdmin(api);
        PluginServerApi::fillPresentation(api);
        PluginServerApi::fillMessages(api);
        PluginServerApi::fillMiddlewares(api);
        PluginServerApi::fillConfig(api);
        return api;
    }
}

void PluginServerApi::fillCore(FalconServerApi &api) {
    api.serverVersion = FALCON_API_ANY_THREAD(serverVersion);
    api.log = FALCON_API_ANY_THREAD(logMessage);
    api.pluginName = FALCON_API_ANY_THREAD(pluginName);
    api.pluginDataFolder = FALCON_API_ANY_THREAD(pluginDataFolder);
    api.onlinePlayerCount = FALCON_API_GUARD(onlinePlayerCount);
    api.onlinePlayer = FALCON_API_GUARD(onlinePlayer);
    api.findPlayer = FALCON_API_GUARD(findPlayer);
    api.playerName = FALCON_API_GUARD(playerName);
    api.playerIsOperator = FALCON_API_GUARD(playerIsOperator);
    api.playerSendMessage = FALCON_API_GUARD(playerSendMessage);
    api.playerKick = FALCON_API_GUARD(playerKick);
    api.playerSendForm = FALCON_API_GUARD(playerSendForm);
    api.playerCloseForms = FALCON_API_GUARD(playerCloseForms);
    api.playerSetNameTag = FALCON_API_GUARD(playerSetNameTag);
    api.playerPing = FALCON_API_GUARD_OR(playerPing, -1);
    api.playerTransfer = FALCON_API_GUARD(playerTransfer);
    api.playerAddBossBar = FALCON_API_GUARD(playerAddBossBar);
    api.playerUpdateBossBar = FALCON_API_GUARD(playerUpdateBossBar);
    api.playerRemoveBossBar = FALCON_API_GUARD(playerRemoveBossBar);
    api.broadcastMessage = FALCON_API_GUARD(broadcastMessage);
    api.subscribe = FALCON_API_GUARD(subscribe);
    api.unsubscribe = FALCON_API_GUARD(unsubscribe);
    api.registerCommand = FALCON_API_GUARD(registerCommand);
    api.senderName = FALCON_API_GUARD(senderName);
    api.senderPlayer = FALCON_API_GUARD(senderPlayer);
    api.senderSendMessage = FALCON_API_GUARD(senderSendMessage);
    api.scheduleTask = FALCON_API_ANY_THREAD(scheduleTask);
    api.runAsync = FALCON_API_ANY_THREAD(runAsync);
    api.cancelTask = FALCON_API_ANY_THREAD(cancelTask);
}

const FalconServerApi &PluginServerApi::get() {
    static const FalconServerApi api = build();
    return api;
}
