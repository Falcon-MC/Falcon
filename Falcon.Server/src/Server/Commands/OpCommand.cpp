#include "Server/Commands/OpCommand.h"

#include "Network/ServerNetworkHandler.h"

OpCommand::OpCommand(ServerNetworkHandler &handler)
        : Command("op", "commands.op.description", "/op <player>"), mHandler(handler) {}

bool OpCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    if (arguments.empty()) {
        sendUsageError(sender);
        return false;
    }

    // a selector names the online players it picks: the list keeps their names, never "@a" itself
    if (arguments[0].rfind('@', 0) == 0) {
        const std::vector<ServerPlayer *> targets = mHandler.resolveTargets(sender, arguments[0]);
        if (targets.empty()) {
            sender.sendTranslation("commands.generic.noTargetMatch", {});
            return false;
        }
        for (ServerPlayer *target: targets) {
            const std::string name = target->getName();
            mHandler.getOpList().addOp(name, target->getXuid());
            mHandler.setPlayerOp(*target, true);
            sender.sendTranslation("commands.op.success", {name});
        }
        return true;
    }

    ServerPlayer *target = mHandler.getPlayerByExactName(arguments[0]);
    if (target == nullptr) {
        sender.sendTranslation("commands.generic.noTargetMatch", {});
        return false;
    }

    mHandler.getOpList().addOp(target->getName(), target->getXuid());
    mHandler.setPlayerOp(*target, true);
    sender.sendTranslation("commands.op.success", {target->getName()});
    return true;
}

std::vector<CommandOverloadData> OpCommand::getOverloads() const {
    CommandOverloadData overload;
    overload.mParameters.push_back(makePlayerParameter("player"));
    return {overload};
}
