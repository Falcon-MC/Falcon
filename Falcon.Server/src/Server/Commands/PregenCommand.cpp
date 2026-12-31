#include "Server/Commands/PregenCommand.h"

#include "Network/ServerNetworkHandler.h"
#include "Server/Debug/DebugHud.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"

#include <cmath>
#include <cstdio>

PregenCommand::PregenCommand(ServerNetworkHandler &handler)
        : Command("pregen", "Pre-generates a square of chunks around the sender, radius in chunks", "/pregen <radius> [chunks per second] | /pregen bar | /pregen stop"),
          mHandler(handler) {}

CommandPermission PregenCommand::getRequiredPermission() const {
    return CommandPermission::GameDirectors;
}

std::vector<CommandOverloadData> PregenCommand::getOverloads() const {
    CommandParamData radiusParameter = makeTypedParameter("radius", CommandParamType::Int);
    CommandParamData limitParameter = makeTypedParameter("chunksPerSecond", CommandParamType::Int, true);

    CommandOverloadData radiusOverload;
    radiusOverload.mParameters.push_back(radiusParameter);
    radiusOverload.mParameters.push_back(limitParameter);

    CommandOverloadData actionOverload;
    actionOverload.mParameters.push_back(makeEnumParameter("action", "PregenAction", {"bar", "stop"}));

    return {radiusOverload, actionOverload};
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

    if (!arguments.empty() && arguments[0] == "bar") {
        ServerPlayer *player = sender.asPlayer();
        if (player == nullptr) {
            sender.sendMessage("Only a player can show the bar");
            return false;
        }

        DebugHud &hud = player->getDebugHud();
        if (hud.getPage() == DebugHud::Page::Pregen) {
            hud.setPage(*player, DebugHud::Page::Off);
            return true;
        }
        if (!level->isPregenActive()) {
            sender.sendMessage("No pre-generation running");
            return false;
        }
        hud.setPage(*player, DebugHud::Page::Pregen);
        return true;
    }

    if (arguments.empty()) {
        if (!level->isPregenActive()) {
            sender.sendMessage("Usage: /pregen <radius> [chunks per second] | /pregen bar | /pregen stop");
            return false;
        }

        char rate[32];
        std::snprintf(rate, sizeof(rate), "%.1f", level->getPregenRate());
        std::string message = "Pregen: " + std::to_string(level->getPregenDone()) + "/"
                              + std::to_string(level->getPregenTotal()) + " chunks, " + rate + " a second";
        if (level->getPregenLimit() > 0)
            message += ", limited to " + std::to_string(level->getPregenLimit());
        sender.sendMessage(message);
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

    if (radius < 1 || radius > Level::MAX_PREGEN_RADIUS) {
        sender.sendMessage("Radius must be between 1 and " + std::to_string(Level::MAX_PREGEN_RADIUS));
        return false;
    }

    int32_t limit = 0;
    if (arguments.size() > 1) {
        try {
            limit = std::stoi(arguments[1]);
        } catch (const std::exception &) {
            limit = 0;
        }
        if (limit < 1 || limit > Level::MAX_PREGEN_LIMIT) {
            sender.sendMessage("Chunks per second must be between 1 and " + std::to_string(Level::MAX_PREGEN_LIMIT));
            return false;
        }
    }

    // around the sender, chunk coordinates; the console pregenerates the world spawn
    const Vector3f position = sender.getPosition();
    const int32_t centerChunkX = (int32_t) std::floor(position.x) >> 4;
    const int32_t centerChunkZ = (int32_t) std::floor(position.z) >> 4;

    if (!level->startPregen(centerChunkX, centerChunkZ, radius, limit)) {
        sender.sendMessage("Chunk workers are not running");
        return false;
    }

    sender.sendMessage("Pre-generating " + std::to_string(level->getPregenTotal()) + " chunks around "
                       + std::to_string(centerChunkX) + ", " + std::to_string(centerChunkZ)
                       + (limit > 0 ? ", " + std::to_string(limit) + " a second at most" : std::string()));
    if (ServerPlayer *player = sender.asPlayer())
        player->getDebugHud().setPage(*player, DebugHud::Page::Pregen);
    return true;
}
