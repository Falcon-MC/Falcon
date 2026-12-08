#include "World/Actor/Player/ServerPlayer.h"
#include "Server/Commands/CommandOrigin.h"
#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginPermissions.h"
#include "Falcon/Plugin/PluginServerApi.h"

using namespace PluginApiHelpers;

namespace {
    PluginPermissions &permissions() {
        return PluginManager::getInstance().getPermissions();
    }

    int registerPermission(FalconPlugin *source, const char *node, FalconPermissionDefault defaultValue) {
        if (source == nullptr || node == nullptr)
            return 0;
        return permissions().registerPermission(node, defaultValue, plugin(source)) ? 1 : 0;
    }

    int playerHasPermission(FalconPlayer *target, const char *node) {
        if (target == nullptr || node == nullptr)
            return 0;
        return permissions().hasPermission(*player(target), node) ? 1 : 0;
    }

    int playerPermissionOverride(FalconPlayer *target, const char *node) {
        if (target == nullptr || node == nullptr || *node == '\0')
            return 0;
        const auto decision = permissions().permissionOverride(*player(target), node);
        if (!decision)
            return 0;
        return *decision ? 1 : -1;
    }

    void playerSetPermission(FalconPlugin *source, FalconPlayer *target, const char *node, int value) {
        if (source == nullptr || target == nullptr || node == nullptr)
            return;
        permissions().setPermission(*plugin(source), *player(target), node, value != 0);
    }

    void playerUnsetPermission(FalconPlugin *source, FalconPlayer *target, const char *node) {
        if (source == nullptr || target == nullptr || node == nullptr)
            return;
        permissions().unsetPermission(*plugin(source), *player(target), node);
    }

    int senderHasPermission(FalconCommandSender *source, const char *node) {
        if (source == nullptr || node == nullptr)
            return 0;

        CommandOrigin *origin = sender(source);
        ServerPlayer *target = origin->permissionPlayer();
        if (target != nullptr)
            return permissions().hasPermission(*target, node) ? 1 : 0;
        return (int) origin->getCommandPermission() >= (int) CommandPermission::GameDirectors ? 1 : 0;
    }
}

void PluginServerApi::fillPermissions(FalconServerApi &api) {
    api.registerPermission = FALCON_API_GUARD(registerPermission);
    api.playerHasPermission = FALCON_API_GUARD(playerHasPermission);
    api.playerPermissionOverride = FALCON_API_GUARD(playerPermissionOverride);
    api.playerSetPermission = FALCON_API_GUARD(playerSetPermission);
    api.playerUnsetPermission = FALCON_API_GUARD(playerUnsetPermission);
    api.senderHasPermission = FALCON_API_GUARD(senderHasPermission);
}
