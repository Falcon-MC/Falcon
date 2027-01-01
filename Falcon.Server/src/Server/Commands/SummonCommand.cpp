#include "Server/Commands/SummonCommand.h"

#include "Core/Math/VectorMath.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Server/Commands/CommandSyntax.h"

#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/VanillaActorTable.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>

namespace {
    const char *const SPAWN_POSITION = "spawnPos";
    const char *const YAW = "yRot";
    const char *const PITCH = "xRot";
    const char *const LOOK_AT_POSITION = "lookAtPosition";
    const char *const LOOK_AT_ENTITY = "lookAtEntity";
    const char *const SPAWN_EVENT = "spawnEvent";
    const char *const NAME_TAG = "nameTag";
    // stands for the event the entity spawns with by itself
    const char *const DEFAULT_EVENT = "*";

    bool isSummonable(const std::string &identifier) {
        const char *const *identifiers = VanillaActorTable::getIdentifiers();

        for (size_t index = 0; index < VanillaActorTable::getCount(); ++index) {
            if (identifier == identifiers[index])
                return true;
        }

        const CustomActorDefinition *definition =
                CustomContentRegistry::getInstance().getActorDefinition(identifier);
        return definition != nullptr && definition->mIsSummonable;
    }
}

SummonCommand::SummonCommand(ServerNetworkHandler &handler)
        : Command("summon", "commands.summon.description", "/summon <entityType> [x y z] [yRot] [xRot] [spawnEvent] [nameTag] | <nameTag> [x y z] | "
                                                   "<x y z> facing <x y z|target> [spawnEvent] [nameTag]"),
          mHandler(handler) {}

std::vector<CommandOverloadData> SummonCommand::getOverloads() const {
    CommandParamData entityType;
    entityType.mName = "entityType";
    entityType.mHasEnumData = true;
    entityType.mEnumData.mName = "EntityType";
    entityType.mEnumData.mIsSoft = true;

    const char *const *identifiers = VanillaActorTable::getIdentifiers();
    for (size_t index = 0; index < VanillaActorTable::getCount(); ++index)
        entityType.mEnumData.mValues.push_back(identifiers[index]);

    const CommandParamData position = makeTypedParameter(SPAWN_POSITION, CommandParamType::Position);
    const CommandParamData optionalPosition = makeTypedParameter(SPAWN_POSITION, CommandParamType::Position, true);
    const CommandParamData event = makeTypedParameter(SPAWN_EVENT, CommandParamType::String, true);
    const CommandParamData name = makeTypedParameter(NAME_TAG, CommandParamType::String, true);
    const CommandParamData facing = makeEnumParameter("facing", "TeleportFacing", {"facing"});

    const std::vector<std::vector<CommandParamData>> forms = {
            {entityType, optionalPosition, makeTypedParameter(YAW, CommandParamType::Value, true),
             makeTypedParameter(PITCH, CommandParamType::Value, true), event, name},
            {entityType, makeTypedParameter(NAME_TAG, CommandParamType::String), optionalPosition},
            {entityType, position, facing, makeTypedParameter(LOOK_AT_POSITION, CommandParamType::Position), event, name},
            {entityType, position, facing, makePlayerParameter(LOOK_AT_ENTITY), event, name}};
    std::vector<CommandOverloadData> overloads;
    for (const std::vector<CommandParamData> &form: forms) {
        CommandOverloadData overload;
        overload.mParameters = form;
        overloads.push_back(std::move(overload));
    }
    return overloads;
}

bool SummonCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    Level *level = sender.getLevel();
    if (level == nullptr) {
        sender.sendTranslation("commands.generic.targetNotPlayer", {});
        return false;
    }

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

        Request request;
        request.mIdentifier = tokens[1];
        request.mPosition = sender.getPosition();
        if (const size_t position = tokenOf(SPAWN_POSITION); position != 0
            && !parsePosition(tokens, position, sender.getPosition(), sender.getRotation(), request.mPosition))
            break;
        const Vector3f &turned = sender.getRotation();
        if (const size_t yaw = tokenOf(YAW); yaw != 0 && !parseCoordinate(tokens[yaw], turned.y, request.mRotation.y))
            break;
        if (const size_t pitch = tokenOf(PITCH);
            pitch != 0 && !parseCoordinate(tokens[pitch], turned.x, request.mRotation.x))
            break;
        if (const size_t at = tokenOf(LOOK_AT_POSITION)) {
            Vector3f target;
            if (!parsePosition(tokens, at, sender.getPosition(), sender.getRotation(), target))
                break;
            request.turnTowards(target);
        }
        if (const size_t at = tokenOf(LOOK_AT_ENTITY)) {
            if (const Actor *target = _lookedAt(sender, tokens[at]))
                request.turnTowards(target->getPosition());
        }
        if (const size_t event = tokenOf(SPAWN_EVENT); event != 0 && tokens[event] != DEFAULT_EVENT)
            request.mSpawnEvent = tokens[event];
        if (const size_t name = tokenOf(NAME_TAG))
            request.mNameTag = tokens[name];
        return _summon(sender, *level, std::move(request));
    }

    sendUsageError(sender);
    return false;
}

void SummonCommand::Request::turnTowards(const Vector3f &target) {
    const float dx = target.x - mPosition.x, dy = target.y - mPosition.y, dz = target.z - mPosition.z;
    const float horizontal = std::sqrt(dx * dx + dz * dz);
    if (horizontal == 0.0f && dy == 0.0f)
        return;
    const float degrees = 57.29578f;
    mRotation = Vector3f(-std::atan2(dy, horizontal) * degrees, std::atan2(-dx, dz) * degrees, 0.0f);
}

const Actor *SummonCommand::_lookedAt(CommandOrigin &sender, const std::string &selector) const {
    const std::vector<ServerPlayer *> players = mHandler.resolveTargets(sender, selector);
    if (!players.empty())
        return players.front();
    const std::vector<ServerActor *> actors = mHandler.resolveActorTargets(sender, selector);
    return actors.empty() ? nullptr : actors.front();
}

bool SummonCommand::_summon(CommandOrigin &sender, Level &level, Request request) {
    if (request.mIdentifier.find(':') == std::string::npos)
        request.mIdentifier = "minecraft:" + request.mIdentifier;
    if (!isSummonable(request.mIdentifier)) {
        sender.sendTranslation("commands.summon.failed", {});
        return false;
    }

    const Vector3f &position = request.mPosition;
    if (position.y < (float) level.getMinY() || position.y > (float) level.getMaxY()) {
        sender.sendTranslation("commands.summon.outOfWorld", {});
        return false;
    }

    const Vector3f rotation(std::clamp(request.mRotation.x, -90.0f, 90.0f),
                            VectorMath::wrapDegrees(request.mRotation.y), 0.0f);
    ServerActor *actor = mHandler.spawnActor(
            level, request.mIdentifier, position,
            [&rotation](ServerActor &spawned) {
                spawned.setRotation(Vector3f(rotation.x, rotation.y, rotation.y));
            },
            request.mSpawnEvent);
    if (actor == nullptr) {
        sender.sendTranslation("commands.summon.failed", {});
        return false;
    }

    if (!request.mNameTag.empty()) {
        actor->setNameTag(request.mNameTag);
        mHandler.sendActorNameTag(*actor);
    }

    sender.sendTranslation("commands.summon.success", {});
    return true;
}
