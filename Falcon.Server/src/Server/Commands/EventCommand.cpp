#include "Server/Commands/EventCommand.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"

#include <algorithm>

namespace {
    // each entity type once
    void addType(std::vector<std::string> &types, const std::string &type) {
        if (std::find(types.begin(), types.end(), type) == types.end())
            types.push_back(type);
    }

    std::string join(const std::vector<std::string> &types) {
        std::string joined;
        for (const std::string &type: types)
            joined += joined.empty() ? type : ", " + type;
        return joined;
    }
}

EventCommand::EventCommand(ServerNetworkHandler &handler)
        : Command("event", "commands.event.description", "/event entity <target> <eventName>"), mHandler(handler) {}

std::vector<CommandOverloadData> EventCommand::getOverloads() const {
    CommandOverloadData overload;
    overload.mParameters = {makeEnumParameter("entity", "EventEntityAction", {"entity"}), makePlayerParameter("target"),
                            makeTypedParameter("eventName", CommandParamType::String)};
    return {overload};
}

bool EventCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    if (arguments.size() < 3 || arguments[0] != "entity") {
        sendUsageError(sender);
        return false;
    }

    const std::string &event = arguments[2];
    if (event.empty()) {
        sender.sendTranslation("commands.event.error.empty", {});
        return false;
    }

    std::vector<Actor *> targets;
    for (ServerPlayer *player: mHandler.resolveTargets(sender, arguments[1]))
        targets.push_back(player);
    for (ServerActor *actor: mHandler.resolveActorTargets(sender, arguments[1]))
        targets.push_back(actor);
    if (targets.empty()) {
        sender.sendTranslation("commands.generic.noTargetMatch", {});
        return false;
    }

    std::vector<std::string> fired;
    std::vector<std::string> failed;
    for (Actor *target: targets) {
        const std::string type = target->getIdentifier();
        addType(EntityEvents::fire(mHandler, *target, event) ? fired : failed, type);
    }

    if (!fired.empty())
        sender.sendTranslation("commands.event.success", {event, join(fired)});
    if (!failed.empty())
        sender.sendTranslation("commands.event.error.failed", {event, join(failed)});
    return !fired.empty();
}
