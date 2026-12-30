#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemUseTransaction.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "Scripting/ScriptEngine.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Block/BlockPrecipitation.h"
#include "World/Level/Block/SnowLayerBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Systems/PrecipitationSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/BlockTickingQueue.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Biome/BiomeIds.h"
#include "World/Level/LevelGen/Overworld/Surface/SurfaceOverwriteBuilder.h"
#include "World/Level/LightSystem.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // clicks the top of the block at position with the held item
    void placeHeld(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position, float clickX) {
        ItemUseTransaction use;
        use.mBlockFace = 1;
        use.mHotbarSlot = player.getInventory().getSelectedSlot();
        use.mItemInHand = player.getInventory().getItemInHand();
        use.mBlockPosition = position;
        use.mPlayerPosition = player.getPosition();
        use.mClickPosition = Vector3f(clickX, 0.5f, 0.5f);
        use.mClientInteractPrediction = ItemUsePredictedResult::Success;
        require(BlockActionHandler::placeBlock(owner, player, use), "the placement was not handled");
    }

    BlockState withStates(const std::string &name, const std::string &key, const std::string &value) {
        BlockState state(name);
        state.mStates = Tag::ofCompound();
        state.mStates.putString(key, value);
        return state;
    }

    // new snowy plains: the frozen ponds stay bare, the ground and the opaque ices are covered
    void checkGeneratedSnow() {
        const std::pair<const char *, bool> grounds[] = {{"minecraft:grass_block", true},
                                                         {"minecraft:packed_ice", true},
                                                         {"minecraft:blue_ice", true},
                                                         {"minecraft:ice", false}};
        LevelChunk chunk(0, 0);
        int32_t x = 0;
        for (const auto &[ground, covered]: grounds) {
            chunk.setColumnBiome(x, 0, BiomeIds::ICE_PLAINS);
            chunk.setBlock(x, 62, 0, VanillaBlocks::fromIdentifier(ground)->toBlockState());
            chunk.setHeight(x, 0, 62);
            ++x;
        }
        SurfaceOverwriteBuilder().apply(chunk);
        x = 0;
        for (const auto &[ground, covered]: grounds) {
            require((chunk.getBlock(x, 63, 0).mName == "minecraft:snow_layer") == covered,
                    std::string("wrong snow over generated ") + ground);
            ++x;
        }
    }

    // a block clicked on either half of tall grass takes the place of that half, and the other half goes
    void checkTallGrass(ServerNetworkHandler &owner, Level &level, ServerPlayer &player) {
        player.getInventory().setItem(0, owner.createItemStack("minecraft:stone", 1));
        player.setPosition(Vector3f(10.5f, 100.0f, 9.4f));
        for (const int32_t half: {0, 1}) {
            const Vector3i grass(10, 100, 11);
            level.setBlockState(grass.x, grass.y - 1, grass.z, BlockState("minecraft:dirt"));
            for (const int32_t y: {0, 1}) {
                BlockState state("minecraft:tall_grass");
                state.mStates = Tag::ofCompound();
                state.mStates.putByte("upper_block_bit", (int8_t) y);
                level.setBlockState(grass.x, grass.y + y, grass.z, state);
            }
            placeHeld(owner, player, Vector3i(grass.x, grass.y + half, grass.z), 0.5f);
            require(level.getBlockState(grass.x, grass.y + half, grass.z).mName == "minecraft:stone",
                    "a block did not replace tall grass");
            require(level.getBlockState(grass.x, grass.y + 1 - half, grass.z).mName == "minecraft:air",
                    "the other half of replaced tall grass stayed");
            require(level.getBlockState(grass.x, grass.y + 2, grass.z).mName == "minecraft:air",
                    "a block was placed next to tall grass");
            level.setBlockState(grass.x, grass.y + half, grass.z, BlockState("minecraft:air"));
        }
    }

    BlockState snowLayer(int32_t height) {
        BlockState state = VanillaBlocks::SNOW_LAYER().toBlockState();
        state.mStates.putInt("height", height);
        return state;
    }

    void checkSupport() {
        const char *const resting[] = {"minecraft:stone", "minecraft:packed_ice", "minecraft:blue_ice",
                                       "minecraft:oak_leaves", "minecraft:soul_sand", "minecraft:mud",
                                       "minecraft:glass", "minecraft:oak_double_slab"};
        for (const char *name: resting)
            require(SnowLayerBlock::canRestOn(BlockState(name)), std::string("snow refused ") + name);

        const char *const refused[] = {"minecraft:ice", "minecraft:frosted_ice", "minecraft:barrier",
                                       "minecraft:oak_fence", "minecraft:glass_pane", "minecraft:iron_bars",
                                       "minecraft:oak_slab", "minecraft:air", "minecraft:dandelion",
                                       "minecraft:cobblestone_wall"};
        for (const char *name: refused)
            require(!SnowLayerBlock::canRestOn(BlockState(name)), std::string("snow rested on ") + name);

        require(SnowLayerBlock::canRestOn(withStates("minecraft:oak_slab", "minecraft:vertical_half", "top")),
                "snow refused a top slab");
        require(SnowLayerBlock::canRestOn(snowLayer(7)), "snow refused a full layer");
        require(!SnowLayerBlock::canRestOn(snowLayer(3)), "snow rested on a layer that isn't full");
    }

    // the tick a change under the layer queues
    void tickLayer(ServerNetworkHandler &owner, Level &level, const Vector3i &position) {
        const BlockState state = level.getBlockState(position.x, position.y, position.z);
        const Block *block = VanillaBlocks::fromIdentifier(state.mName);
        const Vector3i below(position.x, position.y - 1, position.z);
        const Vector3i side(position.x + 1, position.y, position.z);
        require(block->watchesNeighbour(position, state, &below), "a layer ignored the block under it");
        require(!block->watchesNeighbour(position, state, &side), "a layer heard a side neighbour");
        block->onScheduledUpdate(owner, level, position, state);
    }

    void checkLostSupport(ServerNetworkHandler &owner, Level &level) {
        // the support broken under a layer: it falls
        const Vector3i hanging(12, 101, 12);
        level.setBlockState(hanging.x, hanging.y, hanging.z, snowLayer(2));
        level.setBlockState(hanging.x, hanging.y - 1, hanging.z, BlockState("minecraft:air"));
        level.setBlockState(hanging.x, hanging.y - 2, hanging.z, BlockState("minecraft:stone"));
        tickLayer(owner, level, hanging);
        require(level.getBlockState(hanging.x, hanging.y, hanging.z).mName == "minecraft:air",
                "a layer over air did not fall");

        // a layer on leaves stays: it may rest there
        const Vector3i onLeaves(13, 101, 12);
        level.setBlockState(onLeaves.x, onLeaves.y - 1, onLeaves.z, BlockState("minecraft:oak_leaves"));
        level.setBlockState(onLeaves.x, onLeaves.y, onLeaves.z, snowLayer(0));
        tickLayer(owner, level, onLeaves);
        require(level.getBlockState(onLeaves.x, onLeaves.y, onLeaves.z).mName == "minecraft:snow_layer",
                "a layer on leaves moved");

        // a fence can neither hold the layer nor let it fall: it is removed
        const Vector3i onFence(14, 101, 12);
        level.setBlockState(onFence.x, onFence.y - 1, onFence.z, BlockState("minecraft:oak_fence"));
        level.setBlockState(onFence.x, onFence.y, onFence.z, snowLayer(0));
        tickLayer(owner, level, onFence);
        require(level.getBlockState(onFence.x, onFence.y, onFence.z).mName == "minecraft:air",
                "a layer on a fence stayed");
    }

    int heightAt(Level &level, const Vector3i &position) {
        return level.getBlockState(position.x, position.y, position.z).mStates.getInt("height", -1);
    }

    void randomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position) {
        const BlockState state = level.getBlockState(position.x, position.y, position.z);
        VanillaBlocks::fromIdentifier(state.mName)->onRandomTick(owner, level, position, state);
    }

    // block light melts a layer at 12 up to 4 at 15, the covered plant back in its place; snow over it stays
    void checkLightMelting(ServerNetworkHandler &owner, Level &level) {
        const Vector3i layer(2, 101, 2);
        level.setBlockState(layer.x, layer.y - 1, layer.z, BlockState("minecraft:stone"));
        level.setBlockState(layer.x, layer.y, layer.z, snowLayer(6));
        level.setBlockState(layer.x, layer.y, layer.z + 2, BlockState("minecraft:glowstone"));

        const Vector3i covered(8, 101, 2);
        level.setBlockState(covered.x, covered.y - 1, covered.z, BlockState("minecraft:grass_block"));
        level.setBlockState(covered.x, covered.y, covered.z, snowLayer(0));
        level.setBlockStateAtLayer(covered.x, covered.y, covered.z, 1, BlockState("minecraft:poppy"));
        level.setBlockState(covered.x + 1, covered.y, covered.z, BlockState("minecraft:glowstone"));

        const Vector3i buried(12, 101, 2);
        level.setBlockState(buried.x, buried.y - 1, buried.z, BlockState("minecraft:stone"));
        level.setBlockState(buried.x, buried.y, buried.z, snowLayer(7));
        level.setBlockState(buried.x, buried.y + 1, buried.z, BlockState("minecraft:snow"));
        level.setBlockState(buried.x + 1, buried.y, buried.z, BlockState("minecraft:glowstone"));
        LightSystem::computeBlockLight(level.getChunk(0, 0));

        const int light = RandomTickSystem::getBlockLight(level, layer);
        require(light >= 12 && light < 15, "the glowstone gave the layer light " + std::to_string(light));
        randomTick(owner, level, layer);
        require(heightAt(level, layer) == 6 - (light - 11),
                "light " + std::to_string(light) + " left a layer of height " + std::to_string(heightAt(level, layer)));

        randomTick(owner, level, covered);
        require(level.getBlockState(covered.x, covered.y, covered.z).mName == "minecraft:poppy",
                "the melted layer did not give the poppy its place back");
        require(level.getBlockStateAtLayer(covered.x, covered.y, covered.z, 1).mName == "minecraft:air",
                "the poppy stayed in the second layer");

        randomTick(owner, level, buried);
        require(heightAt(level, buried) == 7, "a layer under a snow block melted");
    }

    // the weather melts a layer at a time: down to nothing in a warm biome, to the minimum of a cold one
    void checkWeatherMelting(ServerNetworkHandler &owner, Level &level) {
        level.setRainingState(false);
        level.dropChunk(2, 0);
        LevelChunk &warm = level.insertChunk(LevelChunk(2, 0));
        warm.setPopulated(true);
        warm.setBiome((uint32_t) BiomeIds::PLAINS);
        const Vector3i plains(34, 101, 2);
        level.setBlockState(plains.x, plains.y - 1, plains.z, BlockState("minecraft:stone"));

        level.getGameRules().setFromString("doweathercycle", "false");
        level.setBlockState(plains.x, plains.y, plains.z, snowLayer(2));
        for (int tick = 0; tick < 400; ++tick)
            randomTick(owner, level, plains);
        require(heightAt(level, plains) == 2, "the weather melted snow without the weather cycle");

        level.getGameRules().setFromString("doweathercycle", "true");
        int height = 2;
        for (int tick = 0; tick < 4000 && height >= 0; ++tick) {
            randomTick(owner, level, plains);
            const int next = heightAt(level, plains);
            require(next >= height - 1, "the weather melted more than a layer at once");
            height = next;
        }
        require(level.getBlockState(plains.x, plains.y, plains.z).mName == "minecraft:air",
                "the snow of a warm biome never melted away");

        // ice plains keep 2 layers: the weather takes the rest in daylight
        const Vector3i icePlains(20, 110, 4);
        level.setBlockState(icePlains.x, icePlains.y - 1, icePlains.z, BlockState("minecraft:stone"));
        level.setBlockState(icePlains.x, icePlains.y, icePlains.z, snowLayer(5));
        const bool bright = RandomTickSystem::getFullLight(level, icePlains) > 11;
        for (int tick = 0; tick < 4000; ++tick)
            randomTick(owner, level, icePlains);
        require(heightAt(level, icePlains) == (bright ? 1 : 5),
                "the weather left an ice plains layer of height " + std::to_string(heightAt(level, icePlains)));
    }

    // a landing layer adds to the layer under it up to 8 layers, the rest above; it covers a plant; a fence holds none
    void checkLanding(ServerNetworkHandler &owner, Level &level) {
        const Block *snow = VanillaBlocks::fromIdentifier("minecraft:snow_layer");
        const auto allows = [](const Vector3i &, BlockState &) { return true; };
        bool placed = false;

        const Vector3i lower(2, 101, 6);
        const Vector3i upper(lower.x, lower.y + 1, lower.z);
        level.setBlockState(lower.x, lower.y - 1, lower.z, BlockState("minecraft:stone"));
        level.setBlockState(lower.x, lower.y, lower.z, snowLayer(5));
        require(snow->placeLanded(owner, level, upper, snowLayer(4), allows, placed) && placed,
                "a layer did not land on a layer");
        require(heightAt(level, lower) == 7 && heightAt(level, upper) == 2,
                "5 layers landing on 6 left heights " + std::to_string(heightAt(level, lower)) + " and "
                        + std::to_string(heightAt(level, upper)));

        const Vector3i plant(6, 101, 6);
        level.setBlockState(plant.x, plant.y - 1, plant.z, BlockState("minecraft:grass_block"));
        level.setBlockState(plant.x, plant.y, plant.z, BlockState("minecraft:poppy"));
        require(snow->placeLanded(owner, level, Vector3i(plant.x, plant.y + 1, plant.z), snowLayer(2), allows, placed)
                        && placed,
                "a layer did not land on a poppy");
        require(heightAt(level, plant) == 2
                        && level.getBlockStateAtLayer(plant.x, plant.y, plant.z, 1).mName == "minecraft:poppy",
                "a layer landing on a poppy did not cover it");

        const Vector3i fence(10, 101, 6);
        level.setBlockState(fence.x, fence.y - 1, fence.z, BlockState("minecraft:oak_fence"));
        require(snow->placeLanded(owner, level, fence, snowLayer(0), allows, placed) && !placed,
                "a layer landed on a fence");
        require(level.getBlockState(fence.x, fence.y, fence.z).mName == "minecraft:air", "a fence held a landing layer");

        // a layer over air falls; the poppy it covered breaks
        const Vector3i hanging(14, 103, 6);
        level.setBlockState(hanging.x, hanging.y, hanging.z, snowLayer(1));
        level.setBlockStateAtLayer(hanging.x, hanging.y, hanging.z, 1, BlockState("minecraft:poppy"));
        snow->onScheduledUpdate(owner, level, hanging, level.getBlockState(hanging.x, hanging.y, hanging.z));
        require(level.getBlockState(hanging.x, hanging.y, hanging.z).mName == "minecraft:air",
                "a covering layer over air did not fall");
        require(level.getBlockStateAtLayer(hanging.x, hanging.y, hanging.z, 1).mName == "minecraft:air",
                "the covered poppy stayed when its layer fell");
    }

    // falling snow piles up to the biome's snow_accumulation maximum, on the weather's own supports
    void checkAccumulation(ServerNetworkHandler &owner, Level &level) {
        level.dropChunk(3, 0);
        LevelChunk &taiga = level.insertChunk(LevelChunk(3, 0));
        taiga.setPopulated(true);
        taiga.setBiome((uint32_t) BiomeIds::COLD_TAIGA);
        require(PrecipitationSystem::getSnowAccumulationMaximum(level, Vector3i(48, 100, 0)) == 4,
                "cold taiga snow does not pile up to 4 layers");

        const auto supports = [&](const char *name) {
            level.setBlockState(48, 99, 15, BlockState(name));
            int layers = 0;
            return PrecipitationSystem::snowLayersAfter(level, Vector3i(48, 100, 15), layers) && layers == 1;
        };
        for (const char *name: {"minecraft:stone", "minecraft:ice", "minecraft:oak_leaves", "minecraft:grass_block"})
            require(supports(name), std::string("falling snow refused ") + name);
        for (const char *name: {"minecraft:glass", "minecraft:oak_fence", "minecraft:oak_slab"})
            require(!supports(name), std::string("falling snow settled on ") + name);
        level.setBlockState(48, 99, 15, BlockState("minecraft:air"));

        const Vector3i layer(50, 100, 15);
        level.setBlockState(layer.x, layer.y - 1, layer.z, BlockState("minecraft:stone"));
        level.setBlockState(layer.x, layer.y, layer.z, snowLayer(2));
        int layers = 0;
        require(PrecipitationSystem::snowLayersAfter(level, layer, layers) && layers == 4,
                "falling snow did not grow 3 layers to 4");
        level.setBlockState(layer.x, layer.y, layer.z, snowLayer(3));
        require(!PrecipitationSystem::snowLayersAfter(level, layer, layers), "falling snow grew past the maximum");

        level.setBlockState(layer.x, layer.y, layer.z, snowLayer(0));
        level.setBlockState(layer.x + 1, layer.y, layer.z, BlockState("minecraft:glowstone"));
        LightSystem::computeBlockLight(taiga);
        require(!PrecipitationSystem::snowLayersAfter(level, layer, layers), "falling snow grew under light 14");
        level.setBlockState(layer.x, layer.y, layer.z, BlockState("minecraft:air"));
        level.setBlockState(layer.x + 1, layer.y, layer.z, BlockState("minecraft:air"));
        LightSystem::computeBlockLight(taiga);

        // a stone floor under the rain: snow piles up to 4 layers and no further
        for (int32_t x = 48; x < 64; ++x) {
            for (int32_t z = 0; z < 15; ++z)
                level.setBlockState(x, 99, z, BlockState("minecraft:stone"));
        }
        level.setActiveColumns({BlockTickingQueue::column(3, 0)});
        level.setRainingState(true);
        level.getGameRules().setFromString("doweathercycle", "false");
        for (int32_t tick = 0; tick < 2000; ++tick)
            PrecipitationSystem::tick(owner, level);
        for (int32_t x = 48; x < 64; ++x) {
            for (int32_t z = 0; z < 15; ++z)
                require(level.getBlockState(x, 100, z).mName == "minecraft:air", "snow fell without the weather cycle");
        }

        level.getGameRules().setFromString("doweathercycle", "true");
        for (int32_t tick = 0; tick < 40000; ++tick)
            PrecipitationSystem::tick(owner, level);
        int32_t tallest = -1;
        for (int32_t x = 48; x < 64; ++x) {
            for (int32_t z = 0; z < 15; ++z) {
                const BlockState snow = level.getBlockState(x, 100, z);
                if (snow.mName == "minecraft:snow_layer")
                    tallest = std::max(tallest, snow.mStates.getInt("height", 0));
                require(level.getBlockState(x, 101, z).mName == "minecraft:air", "snow piled up past its block");
            }
        }
        require(tallest == 3, "the tallest cold taiga snow reached height " + std::to_string(tallest));
        level.setRainingState(false);
    }

    void run(const std::filesystem::path &directory) {
        ServerNetworkHandler owner("Snow logging", "", 1);
        const auto properties = directory / "test.properties";
        std::ofstream(properties) << "spawn-protection=0\n";
        owner.setProperties(PropertiesSettings(properties.string()));
        owner.getScriptEngine().bindHost(owner);
        owner.getScriptEngine().startup();
        EntityDefinitions::initialize();

        Level &level = owner.getWorlds().getDefault().getOverworld();
        // the opened world has generated the chunk its random seed spawns in, and an existing chunk wins the insert
        level.dropChunk(0, 0);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        const Vector3i plant(4, 100, 4);
        level.setBlockState(plant.x, plant.y - 1, plant.z, BlockState("minecraft:dirt"));
        level.setBlockState(plant.x, plant.y, plant.z, BlockState("minecraft:dandelion"));
        require(BlockPrecipitation::isSnowloggable(level.getBlockState(plant.x, plant.y, plant.z)),
                "the fixture plant is not snowloggable");

        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4001).first->second;
        player.setName("Tester");
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(Vector3f(4.5f, 100.0f, 3.4f));
        player.setGameType((int32_t) GameType::Creative);
        player.getInventoryManager().attach(&player, &owner);
        player.getInventory().setSelectedSlot(0);
        player.getInventory().setItem(0, owner.createItemStack("minecraft:snow_layer", 1));

        for (int32_t height = 0; height <= 7; ++height) {
            placeHeld(owner, player, plant, 0.1f + (float) height * 0.1f);
            const BlockState base = level.getBlockState(plant.x, plant.y, plant.z);
            const BlockState overlay = level.getBlockStateAtLayer(plant.x, plant.y, plant.z, 1);
            require(base.mName == "minecraft:snow_layer", "snow was not stored in layer 0");
            require(overlay.mName == "minecraft:dandelion", "snow replaced the snowloggable plant");
            require(base.mStates.getInt("height", 0) == height,
                    "snow layer height did not grow to " + std::to_string(height));
        }

        placeHeld(owner, player, plant, 0.95f);
        const BlockState fullSnow = level.getBlockState(plant.x, plant.y, plant.z);
        require(fullSnow.mName == "minecraft:snow_layer" && fullSnow.mStates.getInt("height", 0) == 7,
                "a full snow layer grew past its maximum height");
        require(level.getBlockStateAtLayer(plant.x, plant.y, plant.z, 1).mName == "minecraft:dandelion",
                "a full snow layer removed the plant overlay");
        require(level.getBlockState(plant.x, plant.y + 1, plant.z).mName == "minecraft:snow_layer",
                "a new snow layer did not stack above a full snow layer");

        const Vector3i stone(8, 100, 8);
        level.setBlockState(stone.x, stone.y, stone.z, BlockState("minecraft:stone"));
        player.setPosition(Vector3f(8.5f, 100.0f, 7.4f));
        placeHeld(owner, player, stone, 0.35f);
        const BlockState ordinarySnow = level.getBlockState(stone.x, stone.y + 1, stone.z);
        require(ordinarySnow.mName == "minecraft:snow_layer", "snow placement on a solid block changed");
        require(level.getBlockState(stone.x, stone.y, stone.z).mName == "minecraft:stone",
                "ordinary snow placement changed its support block");
        checkTallGrass(owner, level, player);

        // falling snow covers a snowloggable plant in its own block, the plant kept in the second layer
        level.dropChunk(1, 0);
        LevelChunk &cold = level.insertChunk(LevelChunk(1, 0));
        cold.setPopulated(true);
        cold.setBiome((uint32_t) BiomeIds::ICE_PLAINS);
        for (int32_t x = 16; x < 32; ++x) {
            for (int32_t z = 0; z < 16; ++z) {
                level.setBlockState(x, 99, z, BlockState("minecraft:grass_block"));
                level.setBlockState(x, 100, z, BlockState("minecraft:poppy"));
            }
        }
        level.setActiveColumns({BlockTickingQueue::column(1, 0)});
        level.setRainingState(true);
        int32_t covered = 0;
        for (int32_t tick = 0; tick < 400 && covered == 0; ++tick) {
            PrecipitationSystem::tick(owner, level);
            for (int32_t x = 16; x < 32; ++x) {
                for (int32_t z = 0; z < 16; ++z) {
                    require(level.getBlockState(x, 101, z).mName == "minecraft:air", "snow fell on top of a poppy");
                    if (level.getBlockState(x, 100, z).mName != "minecraft:snow_layer")
                        continue;
                    require(level.getBlockStateAtLayer(x, 100, z, 1).mName == "minecraft:poppy",
                            "falling snow replaced the poppy");
                    ++covered;
                }
            }
        }
        require(covered > 0, "falling snow never covered a poppy");

        checkGeneratedSnow();
        checkSupport();
        checkLostSupport(owner, level);
        checkLightMelting(owner, level);
        checkWeatherMelting(owner, level);
        checkLanding(owner, level);
        checkAccumulation(owner, level);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-snow-logging-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run(directory);
    } catch (const std::exception &error) {
        std::clog << "Snow logging regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
