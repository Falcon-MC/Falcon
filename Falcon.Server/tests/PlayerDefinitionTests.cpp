#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    bool isNear(float value, float expected) {
        return std::fabs(value - expected) < 1.0e-4f;
    }

    void loadPlayer(const std::filesystem::path &pack, const std::string &components) {
        std::filesystem::create_directories(pack / "entities");
        std::ofstream(pack / "entities" / "player.json")
                << R"({"format_version":"1.21.0","minecraft:entity":{"description":{"identifier":"minecraft:player"},)"
                << "\"components\":{" << components << "}}}";
        BehaviorPack behaviorPack;
        behaviorPack.mPath = pack.string();
        EntityDefinitions::loadPacks({behaviorPack});
    }

    // a behavior pack's player.json sets the attributes of the players
    void run(const std::filesystem::path &directory) {
        ServerNetworkHandler owner("Player definition", "", 1);
        const NetworkIdentifier id;

        ServerPlayer vanilla(id, 5001);
        vanilla.getAttributes() = ServerPlayer::createDefinitionAttributes();
        require(vanilla.getHealth() == 20.0f && vanilla.getMaxHealth() == 20.0f, "a vanilla player has 20 health");

        loadPlayer(directory / "pack", R"("minecraft:health":{"value":30,"max":40},"minecraft:movement":{"value":0.2},
                "minecraft:knockback_resistance":{"value":0.5})");
        ServerPlayer player(id, 5002);
        player.getAttributes() = ServerPlayer::createDefinitionAttributes();
        const ActorAttributes &attributes = player.getAttributes();
        require(player.getHealth() == 30.0f && player.getMaxHealth() == 40.0f, "the health of the pack was not used");
        require(isNear(attributes.get("minecraft:movement"), 0.2f), "the speed of the pack was not used");
        require(isNear(attributes.get("minecraft:knockback_resistance"), 0.5f), "the resistance of the pack was not used");
        require(isNear(attributes.get("minecraft:lava_movement"), 0.02f), "an attribute the pack leaves out changed");

        MobEffectInstance speed;
        speed.mId = MobEffectId::Speed;
        speed.mDuration = 400;
        player.addEffect(speed);
        require(isNear(attributes.get("minecraft:movement"), 0.24f), "an effect lost the speed of the pack");
        player.removeEffect(MobEffectId::Speed);
        require(isNear(attributes.get("minecraft:movement"), 0.2f), "the speed of the pack did not come back");

        // a player saved before the pack keeps the health it had, under the new maximum
        ServerPlayer loaded(id, 5003);
        loaded.getAttributes() = ServerPlayer::createDefinitionAttributes();
        loaded.loadNbt(vanilla.saveNbt("world"), owner.getCodecContext());
        require(loaded.getHealth() == 20.0f && loaded.getMaxHealth() == 40.0f, "a saved player missed the new maximum");

        loadPlayer(directory / "pack", R"("minecraft:health":{"value":60})");
        ServerPlayer full(id, 5004);
        full.getAttributes() = ServerPlayer::createDefinitionAttributes();
        require(full.getHealth() == 60.0f && full.getMaxHealth() == 60.0f, "a health without a max is not full");
        EntityDefinitions::loadPacks({});
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-player-definition-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run(directory);
    } catch (const std::exception &error) {
        std::clog << "Player definition regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
