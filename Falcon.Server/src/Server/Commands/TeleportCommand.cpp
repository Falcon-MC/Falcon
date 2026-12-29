#include "Server/Commands/TeleportCommand.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Core/Event/EventBus.h"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
    std::string formatCoordinate(float value) {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%.2f", (double) value);
        return buffer;
    }

    CommandParamData makePositionParameter() {
        CommandParamData parameter;
        parameter.mName = "destination";
        parameter.mHasType = true;
        parameter.mType = CommandParamType::Position;
        return parameter;
    }
}

TeleportCommand::TeleportCommand(ServerNetworkHandler &handler)
        : Command("tp", "commands.tp.description", "/tp [victim] <destination|x y z>", {"teleport"}),
          mHandler(handler) {}

std::vector<CommandOverloadData> TeleportCommand::getOverloads() const {
    CommandOverloadData toPlayer;
    toPlayer.mParameters.push_back(makePlayerParameter("destination"));

    CommandOverloadData toPosition;
    toPosition.mParameters.push_back(makePositionParameter());

    CommandOverloadData victimToPlayer;
    victimToPlayer.mParameters.push_back(makePlayerParameter("victim"));
    victimToPlayer.mParameters.push_back(makePlayerParameter("destination"));

    CommandOverloadData victimToPosition;
    victimToPosition.mParameters.push_back(makePlayerParameter("victim"));
    victimToPosition.mParameters.push_back(makePositionParameter());

    return {toPlayer, toPosition, victimToPlayer, victimToPosition};
}

bool TeleportCommand::parsePosition(const std::vector<std::string> &arguments, size_t first, const Vector3f &origin,
                                    const Vector3f &rotation, Vector3f &out) {
    if (arguments.size() != first + 3)
        return false;

    if (!Command::parsePosition(arguments, first, origin, rotation, out))
        return false;
    // the game centers an absolute whole x or z on its block, as CommandPosition does; y stays
    const auto whole = [](const std::string &value) {
        return !value.empty() && value[0] != '~' && value[0] != '^' && value.find('.') == std::string::npos;
    };
    if (whole(arguments[first]))
        out.x += 0.5f;
    if (whole(arguments[first + 2]))
        out.z += 0.5f;
    return true;
}

bool TeleportCommand::teleportToPlayer(CommandOrigin &sender, const std::vector<ServerPlayer *> &victims,
                                       const std::string &destination) {
    const std::vector<ServerPlayer *> targets = mHandler.resolveTargets(sender, destination);
    if (targets.empty()) {
        sender.sendTranslation("commands.generic.noTargetMatch", {});
        return false;
    }
    if (targets.size() > 1) {
        sender.sendTranslation("commands.generic.tooManyTargets", {});
        return false;
    }

    ServerPlayer &target = *targets.front();
    EventSignal<ActorTeleportBeforeEvent> &teleport = mHandler.getEventBus().before().mActorTeleport;
    bool moved = false;
    for (ServerPlayer *victim: victims) {
        Vector3f destination = target.getPosition();
        Level *level = &mHandler.getLevelFor(target);
        if (teleport.hasSubscribers()) {
            ActorTeleportBeforeEvent event(*victim, destination, TeleportCause::Command, level);
            teleport.emit(event);
            if (event.isCancelled())
                continue;
            level = event.mDestination;
        }
        if (victim->isIn(*level))
            victim->teleport(mHandler, destination);
        else if (!mHandler.changePlayerLevel(*victim, *level, destination, DimensionChangeCause::TeleportCommand))
            continue;

        sender.sendTranslation("commands.tp.success", {victim->getName(), target.getName()});
        moved = true;
    }

    return moved;
}

bool TeleportCommand::teleportToPosition(CommandOrigin &sender, const std::vector<ServerPlayer *> &victims,
                                         const std::vector<std::string> &arguments, size_t first) {
    EventSignal<ActorTeleportBeforeEvent> &teleport = mHandler.getEventBus().before().mActorTeleport;
    bool moved = false;
    for (ServerPlayer *victim: victims) {
        Vector3f destination;
        if (!parsePosition(arguments, first, victim->getPosition(), victim->getRotation(), destination)) {
            sendUsageError(sender);
            return false;
        }

        Level *level = &mHandler.getLevelFor(*victim);
        if (teleport.hasSubscribers()) {
            ActorTeleportBeforeEvent event(*victim, destination, TeleportCause::Command, level);
            teleport.emit(event);
            if (event.isCancelled())
                continue;
            level = event.mDestination;
        }
        if (victim->isIn(*level))
            victim->teleport(mHandler, destination);
        else if (!mHandler.changePlayerLevel(*victim, *level, destination, DimensionChangeCause::TeleportCommand))
            continue;
        const Vector3f &arrival = victim->getPosition();
        sender.sendTranslation("commands.tp.success.coordinates",
                               {victim->getName(), formatCoordinate(arrival.x), formatCoordinate(arrival.y),
                                formatCoordinate(arrival.z)});
        moved = true;
    }

    return moved;
}

bool TeleportCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    if (arguments.size() == 1 || arguments.size() == 3) {
        ServerPlayer *self = sender.asPlayer();
        if (self == nullptr) {
            sender.sendTranslation("commands.generic.targetNotPlayer", {});
            return false;
        }

        if (arguments.size() == 1)
            return teleportToPlayer(sender, {self}, arguments[0]);

        return teleportToPosition(sender, {self}, arguments, 0);
    }

    if (arguments.size() == 2 || arguments.size() == 4) {
        const std::vector<ServerPlayer *> victims = mHandler.resolveTargets(sender, arguments[0]);
        if (victims.empty()) {
            sender.sendTranslation("commands.generic.noTargetMatch", {});
            return false;
        }

        if (arguments.size() == 2)
            return teleportToPlayer(sender, victims, arguments[1]);

        return teleportToPosition(sender, victims, arguments, 1);
    }

    sendUsageError(sender);
    return false;
}
