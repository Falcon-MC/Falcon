#include "World/Level/Block/Systems/PrecipitationSystem.h"

#include "Network/Handler/BlockActionHandler.h"
#include "World/Level/Block/BlockMaterial.h"
#include "World/Level/Block/BlockPrecipitation.h"
#include "World/Level/Block/BlockSolidity.h"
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
    const int MAX_SNOW_LIGHT = 12;
    // the game lets snow fall on a column 1 time in 256 less 512 times the biome's downfall, 1 in 16 at the most
    const int SNOWFALL_ODDS = 256;
    const float SNOWFALL_DOWNFALL_FACTOR = 512.0f;
    const int SNOW_LAYER_MAX_HEIGHT = 7;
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

int PrecipitationSystem::getSnowAccumulationMaximum(Level &level, const Vector3i &position) {
    const ClimateAttributes *climate = climateAt(level, position);
    return climate == nullptr ? 0 : (int) (climate->mSnowAccumulationMax * 8.0f);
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

    if (!level.isRaining() || !level.canRainAt(x, z) || !level.getGameRules().getBool("doweathercycle"))
        return;

    // this column was drawn 1 time in 16: snow falls on it the rest of the game's odds
    const ClimateAttributes *climate = climateAt(level, top);
    if (climate == nullptr)
        return;
    const int odds = std::max(PRECIPITATION_CHANCE,
                              SNOWFALL_ODDS - (int) (climate->mDownfall * SNOWFALL_DOWNFALL_FACTOR));
    if (RandomTickSystem::nextInt(odds) >= PRECIPITATION_CHANCE)
        return;

    // rain goes through a snow layer and a plant the snow covers: the snow piles up in their own block
    const BlockState surfaceBlock = chunk.getBlock(x & 15, surface, z & 15);
    const bool inSurface = VanillaBlocks::getAs<SnowLayerBlock>(surfaceBlock.mName) != nullptr
                           || BlockPrecipitation::isSnowloggable(surfaceBlock);
    addSnow(level, inSurface ? below : top);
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

// the weather's own rule, not a player's: a full layer, or a block that stops rain and is of a solid material, solid
// itself unless of earth, leaves or ice
bool PrecipitationSystem::canHoldSnow(Level &level, const Vector3i &below) {
    const BlockState *support = stateAt(level, below);
    if (support == nullptr)
        return false;
    if (VanillaBlocks::getAs<SnowLayerBlock>(support->mName) != nullptr)
        return support->mStates.getInt("height", 0) >= SNOW_LAYER_MAX_HEIGHT;
    if (BlockPrecipitation::letsRainThrough(*support))
        return false;

    BlockMaterialType material;
    if (!BlockMaterial::find(*support, material))
        return BlockSolidity::isSolid(support->mName);
    if ((material == BlockMaterialType::Air || !BlockSolidity::isSolid(support->mName))
        && material != BlockMaterialType::Dirt && material != BlockMaterialType::Leaves
        && material != BlockMaterialType::Ice)
        return false;
    return (BlockMaterial::flagsOf(material) & BlockMaterial::FLAG_SOLID) != 0;
}

bool PrecipitationSystem::snowLayersAfter(Level &level, const Vector3i &position, int &layers) {
    if (!isInRange(level, position) || !isCold(level, position)
        || RandomTickSystem::getBlockLight(level, position) >= MAX_SNOW_LIGHT)
        return false;

    const BlockState *state = stateAt(level, position);
    if (state == nullptr)
        return false;

    // a layer grows while the column stays under the biome's maximum
    if (VanillaBlocks::getAs<SnowLayerBlock>(state->mName) != nullptr) {
        const int height = state->mStates.getInt("height", 0);
        const int maximum = getSnowAccumulationMaximum(level, position);
        if (height >= SNOW_LAYER_MAX_HEIGHT
            || (maximum > 0 && SnowLayerBlock::getSnowDepth(level, position, maximum) >= maximum))
            return false;
        layers = height + 2;
        return true;
    }

    const bool covers = BlockPrecipitation::isSnowloggable(*state)
                        && level.getBlockStateAtLayer(position.x, position.y, position.z, 1).mName == BlockNames::AIR;
    if (state->mName != BlockNames::AIR && !covers)
        return false;
    if (!canHoldSnow(level, Vector3i(position.x, position.y - 1, position.z)))
        return false;
    layers = 1;
    return true;
}

// the game adds the layer where the snow stays thinnest: the block, or the one under or over it with fewer than half
// the layers the block would hold
void PrecipitationSystem::addSnow(Level &level, const Vector3i &position) {
    int layers = 0;
    const bool here = snowLayersAfter(level, position, layers);
    const int half = layers / 2;
    Vector3i target = position;
    int targetLayers = layers;
    for (const int offset: {-1, 1}) {
        const Vector3i side(position.x, position.y + offset, position.z);
        int sideLayers = 0;
        if (snowLayersAfter(level, side, sideLayers) && sideLayers < targetLayers && sideLayers < half) {
            target = side;
            targetLayers = sideLayers;
        }
    }
    if (target == position && !here)
        return;

    const BlockState existing = level.getBlockState(target.x, target.y, target.z);
    BlockState snow = VanillaBlocks::SNOW_LAYER().toBlockState();
    if (VanillaBlocks::getAs<SnowLayerBlock>(existing.mName) != nullptr)
        snow.mStates.putInt("height", existing.mStates.getInt("height", 0) + 1);
    if (!BlockChangeSystem::change(level, target, snow, BlockChangeCause::Form, false))
        return;

    // a plant the snow covers moves to the second layer
    if (!BlockPrecipitation::isSnowloggable(existing))
        return;
    level.setBlockStateAtLayer(target.x, target.y, target.z, 1, existing);
    if (ServerNetworkHandler *owner = level.getOwner())
        BlockActionHandler::broadcastBlockUpdate(*owner, level, target, existing, 1);
}
