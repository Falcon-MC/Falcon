#include "Falcon/Plugin/PluginServerApi.h"

#include "Core/Text/StringUtil.h"
#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/AllowList.h"
#include "Server/BanList.h"
#include "Server/MuteList.h"
#include "Server/PropertiesSettings.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace PluginApiHelpers;

namespace {
    // the limit of /setmaxplayers
    constexpr uint32_t MAX_PLAYERS = 1024;
    constexpr double TICKS_PER_SECOND = 20.0;

    std::string textOf(const char *value) {
        return value == nullptr ? std::string() : std::string(value);
    }

    bool hasText(const char *value) {
        return value != nullptr && *value != '\0';
    }

    const char *nameAt(const std::vector<std::string> &names, uint32_t index) {
        return index < names.size() ? hold(names[index]) : nullptr;
    }

    // after the handler returns: the plugin may be iterating the players when it bans
    void kickBanned(const NetworkIdentifier &id, const ServerPlayer &target, const std::string &reason) {
        const std::string message = reason.empty() ? target.localize("falcon.disconnect.banned")
                                                   : target.localize("falcon.disconnect.bannedReason", {reason});
        owner().postToMainThread([id, message] { owner()._disconnect(id, DisconnectReason::Kicked, message); });
    }

    int serverBan(const char *name, const char *reason, const char *source) {
        if (!hasText(name))
            return 0;

        const std::string why = textOf(reason);
        ServerPlayer *target = owner().getPlayerByExactName(name);
        owner().getBanList().add(name, why, textOf(source), target != nullptr ? target->getXuid() : std::string());
        if (target != nullptr)
            kickBanned(target->getNetworkIdentifier(), *target, why);
        return 1;
    }

    int serverPardon(const char *name) {
        return hasText(name) && owner().getBanList().remove(name) ? 1 : 0;
    }

    int serverIsBanned(const char *name) {
        return hasText(name) && owner().getBanList().find(name) != nullptr ? 1 : 0;
    }

    uint32_t serverBanCount() {
        return (uint32_t) owner().getBanList().getNames().size();
    }

    const char *serverBannedName(uint32_t index) {
        return nameAt(owner().getBanList().getNames(), index);
    }

    int serverMute(const char *name, uint32_t seconds, const char *reason, const char *source) {
        return hasText(name) && owner().getMuteList().mute(name, seconds, textOf(reason), textOf(source)) ? 1 : 0;
    }

    int serverUnmute(const char *name) {
        return hasText(name) && owner().getMuteList().unmute(name) ? 1 : 0;
    }

    int serverIsMuted(const char *name) {
        return hasText(name) && owner().getMuteList().find(name) != nullptr ? 1 : 0;
    }

    uint32_t serverMuteCount() {
        return (uint32_t) owner().getMuteList().active().size();
    }

    const char *serverMutedName(uint32_t index) {
        const auto &entries = owner().getMuteList().active();
        return index < entries.size() ? hold(entries[index].mName) : nullptr;
    }

    int serverBanIp(const char *address, const char *reason, const char *source) {
        if (!hasText(address))
            return 0;

        const std::string why = textOf(reason);
        owner().getIpBanList().add(address, why, textOf(source));
        for (auto &entry: owner().getPlayers()) {
            if (entry.first.getAddress() == address)
                kickBanned(entry.first, entry.second, why);
        }
        return 1;
    }

    int serverPardonIp(const char *address) {
        return hasText(address) && owner().getIpBanList().remove(address) ? 1 : 0;
    }

    int serverIsIpBanned(const char *address) {
        return hasText(address) && owner().getIpBanList().find(address) != nullptr ? 1 : 0;
    }

    uint32_t serverIpBanCount() {
        return (uint32_t) owner().getIpBanList().getNames().size();
    }

    const char *serverBannedIp(uint32_t index) {
        return nameAt(owner().getIpBanList().getNames(), index);
    }

    int serverAllowListAdd(const char *name) {
        return hasText(name) && owner().getAllowList().add(name) ? 1 : 0;
    }

    int serverAllowListRemove(const char *name) {
        if (!hasText(name) || !owner().getAllowList().remove(name))
            return 0;
        owner().postToMainThread([] { owner().kickNotAllowListedPlayers(); });
        return 1;
    }

    uint32_t serverAllowListCount() {
        return (uint32_t) owner().getAllowList().getNames().size();
    }

    const char *serverAllowListName(uint32_t index) {
        return nameAt(owner().getAllowList().getNames(), index);
    }

    int serverAllowListEnabled() {
        return owner().getProperties().getAllowList() ? 1 : 0;
    }

    void serverSetAllowListEnabled(int enabled) {
        owner().setAllowListEnabled(enabled != 0);
    }

    const char *serverMotd() {
        return hold(owner().getMotd());
    }

    void serverSetMotd(const char *motd) {
        if (motd != nullptr)
            owner().setMotd(motd, owner().getAnnouncement().mSubName);
    }

    uint32_t serverMaxPlayers() {
        return (uint32_t) owner().getMaxPlayers();
    }

    // never below the players already in, like /setmaxplayers
    int serverSetMaxPlayers(uint32_t maxPlayers) {
        if (maxPlayers == 0 || maxPlayers > MAX_PLAYERS)
            return 0;

        uint32_t online = 0;
        for (const auto &entry: owner().getPlayers()) {
            if (entry.second.isSpawned())
                ++online;
        }
        owner().setMaxPlayers((int) std::max(maxPlayers, online));
        return 1;
    }

    double serverMillisecondsPerTick() {
        return owner().getMillisecondsPerTick();
    }

    double serverTps() {
        const double milliseconds = owner().getMillisecondsPerTick();
        return milliseconds <= 0.0 ? TICKS_PER_SECOND : std::min(TICKS_PER_SECOND, 1000.0 / milliseconds);
    }

    void serverShutdown() {
        owner().requestStop();
    }

    const LoadedPlugin *pluginNamed(const char *name) {
        if (name == nullptr)
            return nullptr;
        // plugin names are unique whatever their case
        const std::string wanted = StringUtil::toLowerCase(name);
        for (const std::unique_ptr<LoadedPlugin> &loaded: PluginManager::getInstance().getPlugins()) {
            if (StringUtil::toLowerCase(loaded->mDescription.mName) == wanted)
                return loaded.get();
        }
        return nullptr;
    }

    uint32_t serverPluginCount() {
        return (uint32_t) PluginManager::getInstance().getPlugins().size();
    }

    const char *serverPluginName(uint32_t index) {
        const auto &plugins = PluginManager::getInstance().getPlugins();
        return index < plugins.size() ? hold(plugins[index]->mDescription.mName) : nullptr;
    }

    const char *serverPluginVersion(const char *name) {
        const LoadedPlugin *found = pluginNamed(name);
        return found == nullptr ? nullptr : hold(found->mDescription.mVersion);
    }

    int serverPluginEnabled(const char *name) {
        const LoadedPlugin *found = pluginNamed(name);
        return found != nullptr && found->mEnabled ? 1 : 0;
    }
}

void PluginServerApi::fillAdmin(FalconServerApi &api) {
    api.serverBan = FALCON_API_GUARD(serverBan);
    api.serverPardon = FALCON_API_GUARD(serverPardon);
    api.serverIsBanned = FALCON_API_GUARD(serverIsBanned);
    api.serverBanCount = FALCON_API_GUARD(serverBanCount);
    api.serverBannedName = FALCON_API_GUARD(serverBannedName);
    api.serverMute = FALCON_API_GUARD(serverMute);
    api.serverUnmute = FALCON_API_GUARD(serverUnmute);
    api.serverIsMuted = FALCON_API_GUARD(serverIsMuted);
    api.serverMuteCount = FALCON_API_GUARD(serverMuteCount);
    api.serverMutedName = FALCON_API_GUARD(serverMutedName);
    api.serverBanIp = FALCON_API_GUARD(serverBanIp);
    api.serverPardonIp = FALCON_API_GUARD(serverPardonIp);
    api.serverIsIpBanned = FALCON_API_GUARD(serverIsIpBanned);
    api.serverIpBanCount = FALCON_API_GUARD(serverIpBanCount);
    api.serverBannedIp = FALCON_API_GUARD(serverBannedIp);
    api.serverAllowListAdd = FALCON_API_GUARD(serverAllowListAdd);
    api.serverAllowListRemove = FALCON_API_GUARD(serverAllowListRemove);
    api.serverAllowListCount = FALCON_API_GUARD(serverAllowListCount);
    api.serverAllowListName = FALCON_API_GUARD(serverAllowListName);
    api.serverAllowListEnabled = FALCON_API_GUARD(serverAllowListEnabled);
    api.serverSetAllowListEnabled = FALCON_API_GUARD(serverSetAllowListEnabled);
    api.serverMotd = FALCON_API_GUARD(serverMotd);
    api.serverSetMotd = FALCON_API_GUARD(serverSetMotd);
    api.serverMaxPlayers = FALCON_API_GUARD(serverMaxPlayers);
    api.serverSetMaxPlayers = FALCON_API_GUARD(serverSetMaxPlayers);
    api.serverTps = FALCON_API_GUARD(serverTps);
    api.serverMillisecondsPerTick = FALCON_API_GUARD(serverMillisecondsPerTick);
    api.serverShutdown = FALCON_API_GUARD(serverShutdown);
    api.serverPluginCount = FALCON_API_GUARD(serverPluginCount);
    api.serverPluginName = FALCON_API_GUARD(serverPluginName);
    api.serverPluginVersion = FALCON_API_GUARD(serverPluginVersion);
    api.serverPluginEnabled = FALCON_API_GUARD(serverPluginEnabled);
}
