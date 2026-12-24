#include "Server/Commands/PregenCommand.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Level/Level.h"

#include <cmath>

namespace {
    // in chunks; a ring of 256 already covers over half a million chunks
    constexpr int32_t MAX_RADIUS = 256;
}

PregenCommand::PregenCommand(ServerNetworkHandler &handler)
        : Command("pregen", "Pre-generates chunks around the sender", "/pregen <radius> | /pregen stop"),
          mHandler(handler) {}

CommandPermission PregenCommand::getRequiredPermission() const {
    return CommandPermission::GameDirectors;
}

std::vector<CommandOverloadData> PregenCommand::getOverloads() const {
    CommandParamData radiusParameter = makeTypedParameter("radius", CommandParamType::Int);
    CommandParamData stopParameter;
    stopParameter.mName = "stop";
    stopParameter.mHasEnumData = true;
    stopParameter.mEnumData.mName = "PregenAction";
    stopParameter.mEnumData.mIsSoft = false;
    stopParameter.mEnumData.mValues = {"stop"};

    CommandOverloadData radiusOverload;
    radiusOverload.mParameters.push_back(radiusParameter);

    CommandOverloadData stopOverload;
    stopOverload.mParameters.push_back(stopParameter);

    return {radiusOverload, stopOverload};
}

bool PregenCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    Level *level = sender.getLevel();
    if (level == nullptr)
        level = &mHandler.getLevel();

    if (!arguments.empty() && arguments[0] == "stop") {
        if (!level->isPregenActive()) {
            sender.sendMessage("No pre-generation running");
            return false;
        }

        level->stopPregen();
        sender.sendMessage("Pre-generation stopped");
        return true;
    }

    if (arguments.empty()) {
        if (!level->isPregenActive()) {
            sender.sendMessage("Usage: /pregen <radius> | /pregen stop");
            return false;
        }

        sender.sendMessage("Pregen: " + std::to_string(level->getPregenRequested()) + "/"
                           + std::to_string(level->getPregenTotal()) + " chunks issued");
        return true;
    }

    if (level->isPregenActive()) {
        sender.sendMessage("Pre-generation already running, use /pregen stop first");
        return false;
    }

    int32_t radius = 0;
    try {
        radius = std::stoi(arguments[0]);
    } catch (const std::exception &) {
        sender.sendMessage("Invalid radius: " + arguments[0]);
        return false;
    }

    if (radius < 1 || radius > MAX_RADIUS) {
        sender.sendMessage("Radius must be between 1 and " + std::to_string(MAX_RADIUS));
        return false;
    }

    // around the sender, chunk coordinates; the console pregenerates the world spawn
    const Vector3f position = sender.getPosition();
    const int32_t centerChunkX = (int32_t) std::floor(position.x) >> 4;
    const int32_t centerChunkZ = (int32_t) std::floor(position.z) >> 4;

    if (!level->startPregen(centerChunkX, centerChunkZ, radius)) {
        sender.sendMessage("Chunk workers are not running");
        return false;
    }

    sender.sendMessage("Pre-generating " + std::to_string(level->getPregenTotal()) + " chunks around "
                       + std::to_string(centerChunkX) + ", " + std::to_string(centerChunkZ));
    return true;
}
