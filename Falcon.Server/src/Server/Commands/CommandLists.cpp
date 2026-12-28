#include "Server/Commands/CommandLists.h"

#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginPermissions.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/Commands/CommandMap.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

CommandLists::CommandLists(ServerNetworkHandler &owner) : mOwner(owner) {}

void CommandLists::refresh() {
    mCommandsChanged = true;
}

void CommandLists::refresh(const ServerPlayer &player) {
    mTouched.insert(player.getUniqueId());
}

void CommandLists::sent(const ServerPlayer &player) {
    mSent[player.getUniqueId()] = _fingerprint(player);
}

void CommandLists::forgetPlayer(const ServerPlayer &player) {
    mSent.erase(player.getUniqueId());
    mTouched.erase(player.getUniqueId());
}

void CommandLists::tick() {
    const PluginPermissions::Changes changes = mOwner.getPluginManager().getPermissions().takeChanges();
    if (!mCommandsChanged && !changes.mEveryone && changes.mPlayers.empty() && mTouched.empty())
        return;

    for (auto &[id, player]: mOwner.getPlayers()) {
        if (!player.isSpawned())
            continue;
        const int64_t uniqueId = player.getUniqueId();
        const bool touched = changes.mEveryone || changes.mPlayers.contains(player.getName())
                             || mTouched.contains(uniqueId);
        const auto last = mSent.find(uniqueId);
        if (mCommandsChanged || (touched && (last == mSent.end() || last->second != _fingerprint(player))))
            mOwner._sendAvailableCommands(player);
    }
    mTouched.clear();
    mCommandsChanged = false;
}

bool CommandLists::shows(const ServerPlayer &player, const Command &command) const {
    const PluginPermissions &permissions = mOwner.getPluginManager().getPermissions();
    const CommandPermission level = std::max(player.getCommandPermission(), permissions.groupLevelGrant(player));
    return permissions.commandPermission(player, command)
                   .value_or(level >= command.getRequiredPermission() && !mOwner.isCommandDisabledFor(player, command))
           && command.isVisible([&](const std::string &node) { return permissions.hasPermission(player, node); });
}

uint64_t CommandLists::_fingerprint(const ServerPlayer &player) const {
    const PluginPermissions &permissions = mOwner.getPluginManager().getPermissions();
    std::string shown;
    for (const Command *command: mOwner.getCommands().getCommands()) {
        if (!shows(player, *command))
            continue;
        shown += command->getName();
        // the packet names a lower level for a command a group grants
        shown += permissions.commandPermission(player, *command) == true ? '+' : '/';
        for (const std::string &node: command->getOverloadPermissions())
            shown += node.empty() || permissions.hasPermission(player, node) ? '1' : '0';
        shown += '\n';
    }
    return std::hash<std::string>{}(shown);
}
