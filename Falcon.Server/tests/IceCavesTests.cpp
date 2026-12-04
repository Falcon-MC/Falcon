#include "Core/Debug/BedrockLog.h"
#include "Core/Debug/ContentLogEndPoint.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Mob/Hostile/StrayActor.h"
#include "World/Actor/Mob/Passive/PigActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockNetworkIdTable.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Block/Systems/BlockContactSystem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Biome/BiomeChunkGenDataRegistry.h"
#include "World/Level/LevelGen/Biome/BiomeIds.h"
#include "World/Level/LevelGen/Feature/BlockManager.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/IceCrevasseFeature.h"
#include "World/Level/LevelGen/Overworld/Feature/OverworldRulePlacer.h"
#include "World/Level/LevelGen/Overworld/OverworldGenerator.h"
#include "World/Level/LightSystem.h"
#include "World/Level/WorldManager.h"

#include <iostream>
#include <memory>
#include <random>
#include <stdexcept>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void selectsBiomeAndSchedulesCrevasses() {
        const OverworldGenerator generator(1261399440456475LL);
        require(generator.pickBiome(191, -11, -25) == BiomeIds::ICE_CAVES, "the preview cave was not selected");
        require(generator.pickBiome(191, 320, -25) != BiomeIds::ICE_CAVES, "the sky became an ice cave");

        const auto *rules = BiomeChunkGenDataRegistry::getConsolidatedFeatures(BiomeIds::ICE_CAVES);
        require(rules != nullptr, "ice caves have no feature rules");
        for (const BiomeFeatureEntry &rule: *rules) {
            if (rule.mFeature == "minecraft:ice_crevasse_snap_to_floor_feature" && rule.mPass == "surface_pass") {
                require(OverworldRulePlacer::handles(rule), "the crevasse scatter rule is not handled");
                return;
            }
        }
        throw std::runtime_error("the crevasse surface rule is missing");
    }

    void carvesConnectedFloorAndKeepsBedrock() {
        Level level("ice-crevasse-test", 2);
        LevelChunk &chunk = level.insertChunk(LevelChunk(0, 0));
        chunk.setBiome(BiomeIds::ICE_CAVES);
        const BlockState stone = VanillaBlocks::STONE().toBlockState();
        const BlockState bedrock = VanillaBlocks::BEDROCK().toBlockState();
        for (int32_t x = 0; x < 16; ++x) {
            for (int32_t z = 0; z < 16; ++z) {
                chunk.setBlock(x, -10, z, bedrock);
                for (int32_t y = -9; y <= 0; ++y)
                    chunk.setBlock(x, y, z, stone);
            }
        }

        BlockManager blocks(level);
        std::mt19937 random(7);
        require(IceCrevasseFeature::place(blocks, 8, 0, 8, random), "the connected floor refused a crevasse");
        blocks.applySubChunkUpdate();
        require(chunk.getBlock(8, 0, 8).mName == BlockNames::BRITTLE_ICE, "the crevasse has no brittle cover");
        require(chunk.getBlock(8, -1, 8).mName == BlockNames::AIR, "there is no hollow below the cover");
        bool hasWater = false;
        for (int32_t y = -10; y <= -4; ++y)
            hasWater = hasWater || chunk.getBlock(8, y, 8).mName == BlockNames::WATER;
        require(hasWater, "the crevasse has no water at its base");
        require(chunk.getBlock(8, -10, 8) == bedrock, "the crevasse cut through bedrock");
        require(!IceCrevasseFeature::place(blocks, 40, 0, 40, random), "an unloaded floor accepted a crevasse");
    }

    void brittleIceKeepsItsPreviewHash() {
        const BlockState cover = VanillaBlocks::BRITTLE_ICE().toBlockState();
        require(cover.mStates.getInt("age", -1) == 0, "fresh brittle ice has the wrong age");
        require(static_cast<uint32_t>(cover.getHash()) == 0xe3924081u, "the preview does not know this state");
        const int32_t ice = VanillaBlocks::ICE().toBlockState().getHash();
        const auto older = BlockNetworkIdTable::getNetworkIds(2225);
        require(older != nullptr && older->toClient(cover.getHash()) == ice, "older clients need a known cover block");
        require(older->toCurrent(ice) == ice, "a client's ordinary ice turned into brittle ice");
        require(BlockNetworkIdTable::getNetworkIds(2259) == nullptr, "the preview's brittle ice was remapped");
    }

    void brittleIceFiltersSkylight() {
        LevelChunk chunk(0, 0);
        const BlockState cover = VanillaBlocks::BRITTLE_ICE().toBlockState();
        Tag cracked = cover.mStates;
        cracked.putInt("age", 3);
        chunk.setBlock(8, 24, 8, cover);
        chunk.setBlock(9, 24, 8, BlockState(cover.mName, cracked));
        LightSystem::computeSkyLight(chunk);
        require(chunk.getSkyLight(8, 25, 8) == LightSystem::MAX_LIGHT, "the sky above the ice is dark");
        require(chunk.getSkyLight(8, 23, 8) == 13, "fresh brittle ice has the wrong skylight attenuation");
        require(chunk.getSkyLight(9, 23, 8) == 13, "fully cracked ice has the wrong skylight attenuation");
    }

    void footContactCracksBrittleIce() {
        ServerNetworkHandler owner("Ice caves test", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.setOwner(&owner);
        level.dropChunk(0, 0);
        LevelChunk &chunk = level.insertChunk(LevelChunk(0, 0));

        const Vector3i cover(8, 24, 8);
        const Vector3f onIce(8.5f, 25.0f, 8.5f);
        level.setBlock(cover, VanillaBlocks::BRITTLE_ICE().toBlockState(), false);
        level.setBlock(Vector3i(9, 24, 8), VanillaBlocks::STONE().toBlockState(), false);
        const auto age = [&] {
            return level.getBlockState(cover.x, cover.y, cover.z).mStates.getInt("age", -1);
        };
        LiquidPhysicsSystem &ticks = level.getLiquidPhysics();
        const std::vector<int64_t> columns{BlockTickingQueue::column(0, 0)};
        level.getGameRules().setFromString("randomtickspeed", "0");
        ticks.tick(1, columns);
        ticks.queueTick(cover, VanillaBlocks::fromIdentifier(BlockNames::STONE), 300);

        PigActor pig(4001, "minecraft:pig");
        pig.getAttributes() = ActorAttributes::createActorDefaults();
        pig.applyDefaults(owner.getProperties().getDifficulty());
        pig.moveToLevel(level);
        pig.setPosition(onIce);
        pig.setOnGround(true);
        level.getGameRules().setFromString("mobgriefing", "false");
        BlockContactSystem::tick(owner, pig);
        require(age() == 0, "a mob cracked ice with mob griefing off");

        const NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4002).first->second;
        player.moveToLevel(level);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(onIce);
        player.setOnGround(true);
        BlockContactSystem::tick(owner, player);
        require(age() == 1, "the player's first footstep did not crack the ice");
        require(ticks.savePendingTicks(chunk), "the first crack did not save its cooldown");
        ticks.dropPendingTicks(0, 0);
        ticks.loadPendingTicks(chunk);

        level.getGameRules().setFromString("mobgriefing", "true");
        BlockContactSystem::tick(owner, pig);
        require(age() == 1, "a second entity shortened the cooldown");
        for (int64_t tick = 2; tick < 25; ++tick) {
            ticks.tick(tick, columns);
            BlockContactSystem::tick(owner, player);
            require(age() == 1, "the ice cracked before 24 ticks passed");
        }
        ticks.tick(25, columns);
        BlockContactSystem::tick(owner, pig);
        require(age() == 2, "a mob could not advance the crack after 24 ticks");

        player.setPosition(Vector3f(9.5f, 25.0f, 8.5f));
        for (int64_t tick = 26; tick <= 50; ++tick) {
            ticks.tick(tick, columns);
            BlockContactSystem::tick(owner, player);
        }
        require(age() == 2, "the ice kept cracking after the player stepped off");

        StrayActor stray(4003, "minecraft:stray");
        stray.getAttributes() = ActorAttributes::createActorDefaults();
        stray.applyDefaults(owner.getProperties().getDifficulty());
        stray.moveToLevel(level);
        stray.setPosition(onIce);
        stray.setOnGround(true);
        BlockContactSystem::tick(owner, stray);
        require(age() == 2, "a stray cracked the ice");

        player.setPosition(onIce);
        BlockContactSystem::tick(owner, player);
        require(age() == 3, "returning to the cover after the cooldown did not advance the crack");
        for (int64_t tick = 51; tick <= 74; ++tick) {
            ticks.tick(tick, columns);
            BlockContactSystem::tick(owner, player);
        }
        require(level.getBlockState(cover.x, cover.y, cover.z).mName == BlockNames::AIR,
                "remaining on fully cracked ice did not break it");
    }
}

int main() {
    BedrockLog::addEndPoint(std::make_shared<ContentLogEndPoint>(false));
    BlockPaletteRegistry::getInstance().initialize();
    BiomeChunkGenDataRegistry::initialize();
    try {
        selectsBiomeAndSchedulesCrevasses();
        carvesConnectedFloorAndKeepsBedrock();
        brittleIceKeepsItsPreviewHash();
        brittleIceFiltersSkylight();
        footContactCracksBrittleIce();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
