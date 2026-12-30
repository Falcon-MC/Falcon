#include "Server/Commands/SetWorldSpawnCommand.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <cmath>
#include <string>

SetWorldSpawnCommand::SetWorldSpawnCommand(ServerNetworkHandler &handler)
        : Command("setworldspawn", "commands.setworldspawn.description", "/setworldspawn [x y z]"), mHandler(handler) {}

std::vector<CommandOverloadData> SetWorldSpawnCommand::getOverloads() const {
    CommandParamData position;
    position.mName = "spawnPoint";
    position.mOptional = true;
    position.mHasType = true;
    position.mType = CommandParamType::BlockPosition;

    CommandOverloadData overload;
    overload.mParameters.push_back(position);

    return {overload};
}

bool SetWorldSpawnCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    if (!arguments.empty() && arguments.size() != 3) {
        sendUsageError(sender);
        return false;
    }

    // the console has no place of its own to set, but can name one
    Level *origin = sender.getLevel();
    if (origin == nullptr || (arguments.empty() && sender.asPlayer() == nullptr)) {
        sender.sendTranslation("commands.generic.targetNotPlayer", {});
        return false;
    }

    Level &level = *origin;
    if (level.getDimensionType() != DimensionType::Overworld) {
        sender.sendTranslation("commands.setworldspawn.wrongDimension", {});
        return false;
    }

    const Vector3f position = sender.getPosition();
    Vector3i spawn((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                   (int32_t) std::floor(position.z));

    if (!arguments.empty() && !parseBlockPosition(arguments, 0, position, sender.getRotation(), spawn)) {
        sendUsageError(sender);
        return false;
    }

    if (spawn.y < level.getMinY() || spawn.y > level.getMaxY()) {
        sender.sendTranslation("commands.setblock.outOfWorld", {});
        return false;
    }

    mHandler.changeWorldSpawn(level, spawn);
    sender.sendTranslation("commands.setworldspawn.success",
                           {std::to_string(spawn.x), std::to_string(spawn.y), std::to_string(spawn.z)});
    return true;
}
