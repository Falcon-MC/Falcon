#include "Server/Commands/DeopCommand.h"

#include "Network/ServerNetworkHandler.h"
#include "Server/OpList.h"
#include "World/Actor/Player/ServerPlayer.h"

DeopCommand::DeopCommand(ServerNetworkHandler &handler)
        : Command("deop", "commands.deop.description", "/deop <player>"), mHandler(handler) {}

bool DeopCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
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
            if (!target->getXuid().empty())
                mHandler.getOpList().removeOp(name, target->getXuid());
            mHandler.setPlayerOp(*target, false);
            sender.sendTranslation("commands.deop.success", {name});
        }
        return true;
    }

    ServerPlayer *target = mHandler.getPlayerByExactName(arguments[0]);
    if (target == nullptr)
        mHandler.getOpList().removeOp(arguments[0]);
    else if (!target->getXuid().empty())
        mHandler.getOpList().removeOp(target->getName(), target->getXuid());
    if (target != nullptr)
        mHandler.setPlayerOp(*target, false);

    sender.sendTranslation("commands.deop.success", {arguments[0]});
    return true;
}

std::vector<CommandOverloadData> DeopCommand::getOverloads() const {
    CommandParamData playerParameter;
    playerParameter.mName = "player";
    playerParameter.mHasEnumData = true;
    playerParameter.mEnumData.mName = "OperatorTarget";
    playerParameter.mEnumData.mIsSoft = true;
    playerParameter.mEnumData.mValues = mHandler.getOpList().getNames();

    // a selector for the players online, as op takes it; the soft enum suggests the names in the op list
    CommandOverloadData target;
    target.mParameters.push_back(makePlayerParameter("player"));

    CommandOverloadData named;
    named.mParameters.push_back(playerParameter);
    return {target, named};
}
