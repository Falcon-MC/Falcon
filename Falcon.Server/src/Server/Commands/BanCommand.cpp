#include "Server/Commands/BanCommand.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/BanList.h"

BanCommand::BanCommand(ServerNetworkHandler &handler)
        : Command("ban", "commands.ban.description", "/ban <player> [reason]"), mHandler(handler) {}

std::vector<CommandOverloadData> BanCommand::getOverloads() const {
    CommandParamData reasonParameter;
    reasonParameter.mName = "reason";
    reasonParameter.mOptional = true;
    reasonParameter.mHasType = true;
    reasonParameter.mType = CommandParamType::Message;

    CommandOverloadData overload;
    overload.mParameters.push_back(makePlayerParameter("player"));
    overload.mParameters.push_back(reasonParameter);
    return {overload};
}

bool BanCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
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
            const std::string reason = joinArguments(arguments, 1);
            mHandler.getBanList().add(name, reason, sender.getSenderName(), target->getXuid());
            mHandler._disconnect(target->getNetworkIdentifier(), DisconnectReason::Kicked,
                                 reason.empty() ? target->localize("falcon.disconnect.banned")
                                                : target->localize("falcon.disconnect.bannedReason", {reason}));
            sender.sendTranslation("commands.ban.success", {name});
        }
        return true;
    }

    const std::string &name = arguments[0];
    const std::string reason = joinArguments(arguments, 1);
    ServerPlayer *target = mHandler.getPlayerByExactName(name);
    mHandler.getBanList().add(name, reason, sender.getSenderName(),
                              target != nullptr ? target->getXuid() : std::string());

    if (target != nullptr) {
        mHandler._disconnect(target->getNetworkIdentifier(), DisconnectReason::Kicked,
                             reason.empty() ? target->localize("falcon.disconnect.banned")
                                            : target->localize("falcon.disconnect.bannedReason", {reason}));
    }

    sender.sendTranslation("commands.ban.success", {target != nullptr ? target->getName() : name});
    return true;
}
