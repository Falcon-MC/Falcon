#include "Server/Commands/TeleportCommand.h"

#include "Core/Event/EventBus.h"
#include "Core/Math/VectorMath.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/Binding/ScriptActorActions.h"
#include "Scripting/Binding/ScriptRaycast.h"
#include "Server/Commands/CommandSyntax.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
    const char *const VICTIM = "victim";
    const char *const DESTINATION = "destination";
    const char *const LOOK_AT_POSITION = "lookAtPosition";
    const char *const LOOK_AT_ENTITY = "lookAtEntity";
    const char *const YAW = "yRot";
    const char *const PITCH = "xRot";
    const char *const CHECK_FOR_BLOCKS = "checkForBlocks";

    std::string formatPosition(const Vector3f &position, std::vector<std::string> &coordinates) {
        coordinates.clear();
        for (const float value: {position.x, position.y, position.z}) {
            char buffer[64];
            std::snprintf(buffer, sizeof(buffer), "%.2f", (double) value);
            coordinates.emplace_back(buffer);
        }
        return coordinates[0] + ", " + coordinates[1] + ", " + coordinates[2];
    }

    std::string joinNames(const std::vector<Actor *> &actors) {
        std::string names;
        for (const Actor *actor: actors)
            names += (names.empty() ? "" : ", ") + actor->getName();
        return names;
    }

    // the game centers an absolute whole x or z on its block; y stays
    bool readPosition(CommandOrigin &sender, const std::vector<std::string> &tokens, size_t first, Vector3f &out) {
        if (!Command::parsePosition(tokens, first, sender.getPosition(), sender.getRotation(), out))
            return false;
        const auto whole = [](const std::string &value) {
            return !value.empty() && value[0] != '~' && value[0] != '^' && value.find('.') == std::string::npos;
        };
        if (whole(tokens[first]))
            out.x += 0.5f;
        if (whole(tokens[first + 2]))
            out.z += 0.5f;
        return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z);
    }

    // aimed from the feet at the destination, not the eyes; nothing for a point to look at that is the same
    std::optional<Vector3f> rotationTowards(const Vector3f &from, const Vector3f &to) {
        const float dx = to.x - from.x, dy = to.y - from.y, dz = to.z - from.z;
        const float horizontal = std::sqrt(dx * dx + dz * dz);
        if (horizontal == 0.0f && dy == 0.0f)
            return std::nullopt;
        const float degrees = 57.29578f;
        return Vector3f(-std::atan2(dy, horizontal) * degrees, std::atan2(-dx, dz) * degrees, 0.0f);
    }
}

TeleportCommand::TeleportCommand(ServerNetworkHandler &handler)
        : Command("tp", "commands.tp.description",
                  "/tp [victim] <destination|x y z> [yRot] [xRot] | facing <x y z|target> [checkForBlocks]",
                  {"teleport"}),
          mHandler(handler) {}

std::vector<CommandOverloadData> TeleportCommand::getOverloads() const {
    const CommandParamData victim = makePlayerParameter(VICTIM);
    const CommandParamData position = makeTypedParameter(DESTINATION, CommandParamType::Position);
    const CommandParamData target = makePlayerParameter(DESTINATION);
    const CommandParamData facing = makeEnumParameter("facing", "TeleportFacing", {"facing"});
    const CommandParamData check = makeEnumParameter(CHECK_FOR_BLOCKS, "Boolean", {"true", "false"}, true);

    const std::vector<std::vector<CommandParamData>> forms = {
            {position, check},
            {position, makeTypedParameter(YAW, CommandParamType::Value, true),
             makeTypedParameter(PITCH, CommandParamType::Value, true), check},
            {position, facing, makeTypedParameter(LOOK_AT_POSITION, CommandParamType::Position), check},
            {position, facing, makePlayerParameter(LOOK_AT_ENTITY), check},
            {target, check}};

    std::vector<CommandOverloadData> overloads;
    for (const bool others: {false, true}) {
        for (const std::vector<CommandParamData> &form: forms) {
            CommandOverloadData overload;
            if (others)
                overload.mParameters.push_back(victim);
            overload.mParameters.insert(overload.mParameters.end(), form.begin(), form.end());
            overloads.push_back(std::move(overload));
        }
    }
    return overloads;
}

std::vector<Actor *> TeleportCommand::_select(CommandOrigin &sender, const std::string &selector) {
    std::vector<Actor *> selected;
    for (ServerPlayer *player: mHandler.resolveTargets(sender, selector))
        selected.push_back(player);
    for (ServerActor *actor: mHandler.resolveActorTargets(sender, selector))
        selected.push_back(actor);
    for (ItemActor *item: mHandler.resolveItemTargets(sender, selector, selected.size()))
        selected.push_back(item);
    if (selected.empty())
        sender.sendTranslation("commands.generic.noTargetMatch", {});
    return selected;
}

Actor *TeleportCommand::_selectOne(CommandOrigin &sender, const std::string &selector) {
    const std::vector<Actor *> selected = _select(sender, selector);
    if (selected.size() > 1)
        sender.sendTranslation("commands.generic.tooManyTargets", {});
    return selected.size() == 1 ? selected.front() : nullptr;
}

bool TeleportCommand::_move(Actor &victim, Level &level, const Vector3f &position,
                            const std::optional<Vector3f> &rotation) {
    if (!victim.isIn(level)) {
        // the head of a player is its view; anything else keeps its own
        std::optional<Vector3f> turned = rotation;
        if (turned.has_value())
            turned->z = dynamic_cast<ServerPlayer *>(&victim) != nullptr ? turned->y : victim.getRotation().z;
        return mHandler.changeActorLevel(victim, level, position, DimensionChangeCause::TeleportCommand,
                                         turned.has_value() ? &*turned : nullptr);
    }

    if (victim.isRiding())
        RideSystem::dismount(mHandler, victim, false);
    if (rotation.has_value())
        ScriptActorActions::turn(victim, rotation->x, rotation->y);
    if (ServerPlayer *player = dynamic_cast<ServerPlayer *>(&victim)) {
        player->teleport(mHandler, position);
    } else if (ServerActor *actor = dynamic_cast<ServerActor *>(&victim)) {
        actor->teleport(position);
        mHandler.broadcastActorMove(*actor, true);
    } else if (ItemActor *item = dynamic_cast<ItemActor *>(&victim)) {
        ItemActorHandler::teleport(mHandler, level, *item, position);
    }
    return true;
}

bool TeleportCommand::_teleport(CommandOrigin &sender, const std::vector<Actor *> &victims, const Request &request) {
    using ScriptActorActions::DestinationState;

    // names are read before the move: an entity sent to an unloaded place may leave the world with it
    const std::string targetName = request.mTarget == nullptr ? std::string() : request.mTarget->getName();
    EventSignal<ActorTeleportBeforeEvent> &teleport = mHandler.getEventBus().before().mActorTeleport;
    std::vector<Actor *> blocked;
    std::vector<Actor *> unloaded;
    std::vector<ServerPlayer *> told;
    std::string moved;
    Vector3f arrival = request.mPosition;
    std::vector<std::string> coordinates;

    for (Actor *victim: victims) {
        Vector3f position = request.mPosition;
        Level *level = request.mLevel == nullptr ? &mHandler.getLevelFor(*victim) : request.mLevel;
        if (request.mCheckForBlocks) {
            const DestinationState state =
                    ScriptActorActions::destinationState(*level, position, ScriptRaycast::actorSize(*victim));
            if (state != DestinationState::Clear) {
                (state == DestinationState::Unloaded ? unloaded : blocked).push_back(victim);
                continue;
            }
        }
        if (teleport.hasSubscribers()) {
            ActorTeleportBeforeEvent event(*victim, position, TeleportCause::Command, level);
            teleport.emit(event);
            if (event.isCancelled())
                continue;
            level = event.mDestination;
        }

        std::optional<Vector3f> rotation;
        if (request.mLookAt.has_value()) {
            rotation = rotationTowards(position, *request.mLookAt);
        } else if (request.mTarget != nullptr) {
            // the way the one it goes to is turned, looking straight ahead
            rotation = Vector3f(0.0f, request.mTarget->getRotation().y, 0.0f);
        } else if (!request.mYaw.empty()) {
            const Vector3f current = victim->getRotation();
            float yaw = current.y, pitch = current.x;
            parseCoordinate(request.mYaw, current.y, yaw);
            if (!request.mPitch.empty())
                parseCoordinate(request.mPitch, current.x, pitch);
            if (std::isfinite(yaw) && std::isfinite(pitch))
                rotation = Vector3f(std::clamp(pitch, -90.0f, 90.0f), VectorMath::wrapDegrees(yaw), 0.0f);
        }

        const std::string name = victim->getName();
        ServerPlayer *player = dynamic_cast<ServerPlayer *>(victim);
        if (!_move(*victim, *level, position, rotation))
            continue;
        moved += (moved.empty() ? "" : ", ") + name;
        arrival = player == nullptr ? position : player->getPosition();
        if (player != nullptr && player != sender.asPlayer())
            told.push_back(player);
    }

    const std::string place = targetName.empty() ? formatPosition(arrival, coordinates) : targetName;
    if (!moved.empty()) {
        if (request.mTarget != nullptr)
            sender.sendTranslation("commands.tp.success", {moved, targetName});
        else
            sender.sendTranslation("commands.tp.success.coordinates",
                                   {moved, coordinates[0], coordinates[1], coordinates[2]});
        for (ServerPlayer *player: told)
            player->sendTranslation("commands.tp.successVictim", {place});
    }
    if (!blocked.empty())
        sender.sendTranslation("commands.tp.safeTeleportFail", {joinNames(blocked), place});
    if (!unloaded.empty())
        sender.sendTranslation("commands.tp.far", {joinNames(unloaded)});
    return !moved.empty();
}

bool TeleportCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    std::vector<std::string> tokens = {getName()};
    tokens.insert(tokens.end(), arguments.begin(), arguments.end());

    for (const CommandOverloadData &overload: getOverloads()) {
        const std::optional<std::vector<size_t>> starts = CommandSyntax::match(overload, tokens);
        if (!starts.has_value())
            continue;

        // the token a parameter starts at, 0 when the form has none or it was left out
        const auto tokenOf = [&](const char *name) {
            for (size_t index = 0; index < overload.mParameters.size(); ++index) {
                if (overload.mParameters[index].mName == name && (*starts)[index] < tokens.size())
                    return (*starts)[index];
            }
            return (size_t) 0;
        };

        std::vector<Actor *> victims;
        if (const size_t victim = tokenOf(VICTIM)) {
            victims = _select(sender, tokens[victim]);
            if (victims.empty())
                return false;
        } else {
            Actor *self = sender.getEntity();
            if (self == nullptr) {
                sender.sendTranslation("commands.generic.targetNotPlayer", {});
                return false;
            }
            victims.push_back(self);
        }

        Request request;
        const size_t destination = tokenOf(DESTINATION);
        const auto form = std::find_if(overload.mParameters.begin(), overload.mParameters.end(),
                                       [](const CommandParamData &parameter) { return parameter.mName == DESTINATION; });
        if (form->mType == CommandParamType::Position) {
            if (!readPosition(sender, tokens, destination, request.mPosition)) {
                sendUsageError(sender);
                return false;
            }
            request.mLevel = sender.getLevel();
        } else {
            request.mTarget = _selectOne(sender, tokens[destination]);
            if (request.mTarget == nullptr)
                return false;
            request.mPosition = request.mTarget->getPosition();
            request.mLevel = &mHandler.getLevelFor(*request.mTarget);
        }

        if (const size_t point = tokenOf(LOOK_AT_POSITION)) {
            Vector3f lookAt;
            if (!readPosition(sender, tokens, point, lookAt)) {
                sendUsageError(sender);
                return false;
            }
            request.mLookAt = lookAt;
        } else if (const size_t entity = tokenOf(LOOK_AT_ENTITY)) {
            const Actor *watched = _selectOne(sender, tokens[entity]);
            if (watched == nullptr)
                return false;
            request.mLookAt = watched->getPosition();
        }
        if (const size_t yaw = tokenOf(YAW))
            request.mYaw = tokens[yaw];
        if (const size_t pitch = tokenOf(PITCH))
            request.mPitch = tokens[pitch];
        if (const size_t check = tokenOf(CHECK_FOR_BLOCKS))
            request.mCheckForBlocks = tokens[check] == "true" || tokens[check] == "True" || tokens[check] == "TRUE";
        return _teleport(sender, victims, request);
    }

    sendUsageError(sender);
    return false;
}
