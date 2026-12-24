#include "Server/Functions/FunctionCommandOrigin.h"

#include "Falcon/Plugin/PluginPermissions.h"
#include "Server/Commands/Command.h"

bool FunctionCommandOrigin::canExecuteCommand(const Command &command) const {
    if (mPermissions != nullptr && mGroupPlayer != nullptr) {
        const auto group = mPermissions->commandPermission(*mGroupPlayer, command);
        if (group.has_value())
            return *group;
        if (!command.managesServer()) {
            const CommandPermission effective = std::max(getCommandPermission(),
                                                         mPermissions->groupLevelGrant(*mGroupPlayer));
            return effective >= command.getRequiredPermission();
        }
    }
    return CommandOrigin::canExecuteCommand(command);
}
