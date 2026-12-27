#include "Server/Commands/KillCommand.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/ServerActor.h"
#include "Network/ServerNetworkHandler.h"

KillCommand::KillCommand(ServerNetworkHandler &handler)
        : Command("kill", "commands.kill.description", "/kill [player]"), mHandler(handler) {}

std::vector<CommandOverloadData> KillCommand::getOverloads() const {
    CommandParamData playerParameter = makePlayerParameter("player");
    playerParameter.mOptional = true;

    CommandOverloadData overload;
    overload.mParameters.push_back(playerParameter);

    return {overload};
}

bool KillCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    std::vector<ServerPlayer *> targets;

    if (arguments.empty()) {
        ServerPlayer *self = sender.asPlayer();
        if (self == nullptr) {
            sender.sendTranslation("commands.generic.targetNotPlayer", {});
            return false;
        }

        targets.push_back(self);
    } else {
        targets = mHandler.resolveTargets(sender, arguments[0]);
    }

    std::vector<ServerActor *> actors;
    if (!arguments.empty())
        actors = mHandler.resolveActorTargets(sender, arguments[0]);

    // select before killing anything, leaving newly dropped loot alone
    std::vector<ItemActor *> items;
    if (!arguments.empty())
        items = mHandler.resolveItemTargets(sender, arguments[0], targets.size() + actors.size());

    if (targets.empty() && actors.empty() && items.empty()) {
        sender.sendTranslation("commands.generic.noTargetMatch", {});
        return false;
    }

    for (ItemActor *item: items)
        item->setRemoved(true);
    if (!items.empty())
        sender.sendTranslation("commands.kill.successful", {items.front()->getName()});

    for (ServerActor *actor: actors) {
        actor->kill(mHandler, nullptr, 0);
        sender.sendTranslation("commands.kill.successful", {actor->getName()});
    }

    for (ServerPlayer *target: targets) {
        if (target->isDead())
            continue;

        if (target->isCreative()) {
            sender.sendTranslation("commands.kill.attemptKillPlayerCreative", {});
            continue;
        }

        mHandler.killPlayer(*target, "death.attack.generic", {target->getName()});
        sender.sendTranslation("commands.kill.successful", {target->getName()});
    }

    return true;
}
