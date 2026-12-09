#include "World/Level/Block/Systems/PrecipitationSystem.h"

#include "Network/Handler/BlockActionHandler.h"
#include "World/Level/Block/BlockPrecipitation.h"
#include "World/Level/Block/IceBlock.h"
#include "World/Level/Block/SnowLayerBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/WaterBlock.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/LevelGen/Overworld/Biome/ClimateAttributes.h"
#include "World/Level/Level.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Block/BlockNames.h"

#include <algorithm>
#include <optional>
#include <random>

namespace {
    const int PRECIPITATION_CHANCE = 16;
    const int MAX_FREEZE_LIGHT = 10;
    const float COLD_TEMPERATURE = 0.15f;
    const int32_t TEMPERATURE_FALLOFF_START = 80;
    const float TEMPERATURE_FALLOFF_PER_BLOCK = 0.05f / 40.0f;

    const Vector3i HORIZONTAL_OFFSETS[] = {Vector3i(0, 0, -1), Vector3i(0, 0, 1), Vector3i(-1, 0, 0),
                                           Vector3i(1, 0, 0)};

    const BlockState *stateAt(Level &level, const Vector3i &position) {
        return level.peekBlockPtr(position.x, position.y, position.z);
    }

    bool isWater(const BlockState *state) {
        return state != nullptr && WaterBlock::matches(state->mName);
    }

    bool isInRange(Level &level, const Vector3i &position) {
        return position.y >= level.getMinY() && position.y <= level.getMaxY();
    }

    const ClimateAttributes *climateAt(Level &level, const Vector3i &position) {
        LevelChunk *chunk = level.peekChunkPtr(position.x >> 4, position.z >> 4);
        return chunk == nullptr ? nullptr
                                : ClimateAttributes::getForBiome(
                                          (int32_t) chunk->getBiomeAt(position.x & 15, position.y, position.z & 15));
    }

    // the biome's temperature, lower high up
    std::optional<float> temperatureAt(Level &level, const Vector3i &position) {
        const ClimateAttributes *climate = climateAt(level, position);
        if (climate == nullptr)
            return std::nullopt;

        float temperature = climate->mTemperature;
        if (position.y > TEMPERATURE_FALLOFF_START)
            temperature -= (float) (position.y - TEMPERATURE_FALLOFF_START) * TEMPERATURE_FALLOFF_PER_BLOCK;
        return temperature;
    }
}

void PrecipitationSystem::tick(ServerNetworkHandler &owner, Level &level) {
    (void) owner;

    if (!level.hasSkyLight())
        return;

    // one column in PRECIPITATION_CHANCE: the gap to the next one is drawn at once, the same odds
    // without a roll a column
    static std::mt19937 random(std::random_device{}());
    std::geometric_distribution<size_t> gap(1.0 / (double) PRECIPITATION_CHANCE);
    const auto &chunks = level.getActiveChunkOrder();
    for (size_t index = gap(random); index < chunks.size(); index += 1 + gap(random)) {
        const LevelChunk *chunk = chunks[index];
        if (chunk == nullptr)
            continue;

        tickColumn(level, *chunk, (chunk->getX() << 4) + RandomTickSystem::nextInt(16),
                   (chunk->getZ() << 4) + RandomTickSystem::nextInt(16));
    }
}

bool PrecipitationSystem::isRainingOn(Level &level, const Vector3i &position) {
    if (!level.isRaining() || position.y < level.getHeightAt(position.x, position.z))
        return false;

    const ClimateAttributes *climate = climateAt(level, position);
    return climate != nullptr && climate->mRain && !isCold(level, position);
}

bool PrecipitationSystem::isSnowingOn(Level &level, const Vector3i &position) {
    if (!level.isRaining() || position.y < level.getHeightAt(position.x, position.z))
        return false;

    const ClimateAttributes *climate = climateAt(level, position);
    return climate != nullptr && climate->mRain && isCold(level, position);
}

bool PrecipitationSystem::isCold(Level &level, const Vector3i &position) {
    const std::optional<float> temperature = temperatureAt(level, position);
    return temperature.has_value() && *temperature < COLD_TEMPERATURE;
}

bool PrecipitationSystem::isWarm(Level &level, const Vector3i &position) {
    const std::optional<float> temperature = temperatureAt(level, position);
    return temperature.has_value() && *temperature > COLD_TEMPERATURE;
}

int PrecipitationSystem::getSnowAccumulationMinimum(Level &level, const Vector3i &position) {
    const ClimateAttributes *climate = climateAt(level, position);
    return climate == nullptr ? 0 : (int) (climate->mSnowAccumulationMin * 8.0f);
}

void PrecipitationSystem::tickColumn(Level &level, const LevelChunk &chunk, int32_t x, int32_t z) {
    const int32_t minY = level.getMinY();
    const int first = chunk.getFirstNetworkSubChunk();
    const int count = chunk.getNetworkSubChunkCount();
    // a dry column only needs a surface search if it could freeze
    if (count == 1 && first == LevelChunk::subChunkIndexFor(minY) && !level.isRaining()
        && !chunk.getSubChunk(first).mayHoldWater())
        return;

    int32_t surface = std::min(level.getMaxY(), LevelChunk::MIN_Y + (first + count) * 16 - 1);
    while (surface >= minY) {
        const int index = LevelChunk::subChunkIndexFor(surface);
        const auto &section = chunk.getSubChunk(index);
        const int32_t bottom = LevelChunk::MIN_Y + index * 16;
        const int top = section.getHighestBlockY(x & 15, z & 15, std::max(0, minY - bottom), surface - bottom);
        if (top >= 0) {
            surface = bottom + top;
            break;
        }
        surface = bottom - 1;
    }

    if (surface < minY)
        return;

    const Vector3i below(x, surface, z);
    const Vector3i top(x, surface + 1, z);

    if (WaterBlock::isSource(chunk.getBlock(x & 15, surface, z & 15)) && shouldFreeze(level, below))
        BlockChangeSystem::change(level, below, BlockState(IceBlock::IDENTIFIER), BlockChangeCause::Form, true);

    if (!level.isRaining() || !level.canRainAt(x, z))
        return;

    // a plant the snow can cover takes the layer in its own block and moves to the second layer
    const BlockState surfaceBlock = chunk.getBlock(x & 15, surface, z & 15);
    if (BlockPrecipitation::isSnowloggable(surfaceBlock)) {
        if (!shouldSnowlog(level, below)
            || !BlockChangeSystem::change(level, below, VanillaBlocks::SNOW_LAYER().toBlockState(),
                                          BlockChangeCause::Form, true))
            return;
        level.setBlockStateAtLayer(below.x, below.y, below.z, 1, surfaceBlock);
        if (ServerNetworkHandler *owner = level.getOwner())
            BlockActionHandler::broadcastBlockUpdate(*owner, level, below, surfaceBlock, 1);
        return;
    }

    if (shouldSnow(level, top))
        BlockChangeSystem::change(level, top, VanillaBlocks::SNOW_LAYER().toBlockState(), BlockChangeCause::Form, true);
}

bool PrecipitationSystem::shouldFreeze(Level &level, const Vector3i &position) {
    if (!isCold(level, position))
        return false;

    if (RandomTickSystem::getBlockLight(level, position) >= MAX_FREEZE_LIGHT)
        return false;

    for (const Vector3i &offset: HORIZONTAL_OFFSETS) {
        const Vector3i side(position.x + offset.x, position.y, position.z + offset.z);
        const BlockState *neighbour = stateAt(level, side);
        if (neighbour != nullptr && !isWater(neighbour))
            return true;
    }

    return false;
}

bool PrecipitationSystem::shouldSnow(Level &level, const Vector3i &position) {
    if (!isInRange(level, position) || !isCold(level, position))
        return false;

    if (RandomTickSystem::getBlockLight(level, position) >= MAX_FREEZE_LIGHT)
        return false;

    const BlockState *state = stateAt(level, position);
    if (state == nullptr || state->mName != BlockNames::AIR)
        return false;

    return canHoldSnow(level, Vector3i(position.x, position.y - 1, position.z));
}

bool PrecipitationSystem::shouldSnowlog(Level &level, const Vector3i &position) {
    if (!isInRange(level, position) || !isCold(level, position))
        return false;

    if (RandomTickSystem::getBlockLight(level, position) >= MAX_FREEZE_LIGHT)
        return false;

    const BlockState *extra = level.peekBlockPtr(position.x, position.y, position.z, 1);
    if (extra == nullptr || extra->mName != BlockNames::AIR)
        return false;

    return canHoldSnow(level, Vector3i(position.x, position.y - 1, position.z));
}

bool PrecipitationSystem::canHoldSnow(Level &level, const Vector3i &below) {
    const BlockState *support = stateAt(level, below);
    return support != nullptr && SnowLayerBlock::canRestOn(*support);
}
