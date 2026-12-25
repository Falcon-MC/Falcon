#include "Server/Commands/OpCommand.h"

#include "Network/ServerNetworkHandler.h"
#include "Server/OpList.h"
#include "Server/PropertiesSettings.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <algorithm>

OpCommand::OpCommand(ServerNetworkHandler &handler)
        : Command("op", "commands.op.description", "/op <player>"), mHandler(handler) {}

bool OpCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    if (arguments.empty()) {
        sendUsageError(sender);
        return false;
    }

    // nobody grants a rank above their own, nor above the server's configured ceiling
    const CommandPermission ceiling = std::min(sender.getCommandPermission(),
                                               mHandler.getProperties().getMaxOpPermissionLevel());
    const CommandPermission grant = ceiling < CommandPermission::GameDirectors
                                            ? CommandPermission::GameDirectors
                                            : ceiling;

    // a selector names the online players it picks: the list keeps their names, never "@a" itself
    if (arguments[0].rfind('@', 0) == 0) {
        const std::vector<ServerPlayer *> targets = mHandler.resolveTargets(sender, arguments[0]);
        if (targets.empty()) {
            sender.sendTranslation("commands.generic.noTargetMatch", {});
            return false;
        }
        for (ServerPlayer *target: targets) {
            const std::string name = target->getName();
            mHandler.getOpList().addOp(name, target->getXuid(), grant);
            mHandler.setPlayerOpLevel(*target, grant);
            sender.sendTranslation("commands.op.success", {name});
        }
        return true;
    }

    ServerPlayer *target = mHandler.getPlayerByExactName(arguments[0]);
    if (target == nullptr) {
        sender.sendTranslation("commands.generic.noTargetMatch", {});
        return false;
    }

    mHandler.getOpList().addOp(target->getName(), target->getXuid(), grant);
    mHandler.setPlayerOpLevel(*target, grant);
    sender.sendTranslation("commands.op.success", {target->getName()});
    return true;
}

std::vector<CommandOverloadData> OpCommand::getOverloads() const {
    CommandOverloadData overload;
    overload.mParameters.push_back(makePlayerParameter("player"));
    return {overload};
}
