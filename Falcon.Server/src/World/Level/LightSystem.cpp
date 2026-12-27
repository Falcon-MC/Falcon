#include "World/Level/LightSystem.h"

#include "World/Level/Block/BlockLightProperties.h"
#include "Core/Math/MathConstants.h"
#include "World/Level/LevelGen/Feature/FeatureMath.h"
#include "World/Level/Dimension/Dimension.h"
#include "World/Level/Level.h"
#include "World/Level/Chunk/LevelChunk.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace {
    const float SKY_LIGHT_SCALE = 11.0f;

    // light / (4 - 3 * light) with the game's own rounding: 12 is just above a half
    const float BRIGHTNESS[LightSystem::MAX_LIGHT + 1] = {
            0.0f,         0.017543858f, 0.037037037f, 0.058823526f, 0.083333328f, 0.111111127f,
            0.142857119f, 0.179487199f, 0.222222254f, 0.272727311f, 0.333333343f, 0.407407433f,
            0.50000006f,  0.619047642f, 0.777777731f, 1.0f};
    const float NETHER_AMBIENT_LIGHT = 0.1f;

    // the four sides first
    const int32_t NEIGHBOUR_OFFSETS[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, 1, 0}};
    const int SIDE_COUNT = 4;

    struct LightNode {
        int32_t mX;
        int32_t mY;
        int32_t mZ;
        int mLight;
    };

    int attenuation(const BlockState &state) {
        return std::max(1, BlockLightProperties::lightFilter(BlockLightProperties::packed(state)));
    }

    int emission(const BlockState &state) {
        return BlockLightProperties::lightLevel(BlockLightProperties::packed(state));
    }

    int64_t packColumn(int32_t x, int32_t z) {
        return ((int64_t) x << 32) | (uint32_t) z;
    }

    Vector3i unpackPosition(int64_t key) {
        return Vector3i((int32_t) (key >> 38), (int32_t) (key & 0xFFF) - 2048,
                        (int32_t) (((int64_t) ((uint64_t) key << 26)) >> 38));
    }

    int skyHeightInSection(const SubChunk &section, int x, int z) {
        for (int y = 15; y >= 0; --y) {
            if (BlockLightProperties::holdsSkyLight(BlockLightProperties::packed(section.getBlock(x, y, z))))
                return y + 1;
        }
        return 0;
    }

    class ChunkLightAccess {
    public:
        explicit ChunkLightAccess(LevelChunk &chunk) : mChunk(chunk) {}

        bool contains(int32_t x, int32_t y, int32_t z) const {
            return x >= 0 && x <= 15 && z >= 0 && z <= 15 && y >= LevelChunk::MIN_Y && y <= LevelChunk::MAX_Y;
        }

        const BlockState &stateAt(int32_t x, int32_t y, int32_t z) const {
            return mChunk.getBlock(x, y, z);
        }

        int lightAt(int32_t x, int32_t y, int32_t z) const {
            return mChunk.getBlockLight(x, y, z);
        }

        void setLight(int32_t x, int32_t y, int32_t z, int value) {
            mChunk.setBlockLight(x, y, z, value);
        }

    private:
        LevelChunk &mChunk;
    };

    class LevelLightAccess {
    public:
        explicit LevelLightAccess(Level &level) : mLevel(level) {}

        bool contains(int32_t x, int32_t y, int32_t z) {
            return y >= LevelChunk::MIN_Y && y <= LevelChunk::MAX_Y && _chunkAt(x, z) != nullptr;
        }

        const BlockState &stateAt(int32_t x, int32_t y, int32_t z) {
            const LevelChunk &chunk = *_chunkAt(x, z);
            return chunk.getBlock(x & 15, y, z & 15);
        }

        int lightAt(int32_t x, int32_t y, int32_t z) {
            return _chunkAt(x, z)->getBlockLight(x & 15, y, z & 15);
        }

        void setLight(int32_t x, int32_t y, int32_t z, int value) {
            _chunkAt(x, z)->setBlockLight(x & 15, y, z & 15, value);
        }

        int sourceAt(int32_t x, int32_t y, int32_t z) {
            return emission(stateAt(x, y, z));
        }

    private:
        LevelChunk *_chunkAt(int32_t x, int32_t z) {
            if (mChunk == nullptr || mChunkX != x >> 4 || mChunkZ != z >> 4) {
                mChunkX = x >> 4;
                mChunkZ = z >> 4;
                mChunk = mLevel.peekChunkPtr(mChunkX, mChunkZ);
            }
            return mChunk;
        }

        Level &mLevel;
        LevelChunk *mChunk = nullptr;
        int32_t mChunkX = 0;
        int32_t mChunkZ = 0;
    };

    // a chunk whose sky light nobody read holds none: it gives its open sky and takes nothing
    class SkyLightAccess {
    public:
        explicit SkyLightAccess(Level &level) : mLevel(level) {}

        bool contains(int32_t x, int32_t y, int32_t z) {
            return y >= LevelChunk::MIN_Y && y <= LevelChunk::MAX_Y && _chunkAt(x, z) != nullptr;
        }

        bool holdsLight(int32_t x, int32_t z) {
            return _chunkAt(x, z) != nullptr && mHoldsLight;
        }

        const BlockState &stateAt(int32_t x, int32_t y, int32_t z) {
            const LevelChunk &chunk = *_chunkAt(x, z);
            return chunk.getBlock(x & 15, y, z & 15);
        }

        int32_t heightAt(int32_t x, int32_t z) {
            LevelChunk &chunk = *_chunkAt(x, z);
            if (!chunk.hasHeight(x & 15, z & 15))
                LightSystem::updateHeightAt(chunk, x & 15, z & 15);
            return chunk.getHeight(x & 15, z & 15);
        }

        int lightAt(int32_t x, int32_t y, int32_t z) {
            const LevelChunk &chunk = *_chunkAt(x, z);
            if (mHoldsLight)
                return chunk.getSkyLight(x & 15, y, z & 15);
            return y >= heightAt(x, z) ? LightSystem::MAX_LIGHT : 0;
        }

        void setLight(int32_t x, int32_t y, int32_t z, int value) {
            LevelChunk &chunk = *_chunkAt(x, z);
            if (mHoldsLight)
                chunk.setSkyLight(x & 15, y, z & 15, value);
        }

        // open sky is the brightest level: a removal never clears it
        int sourceAt(int32_t, int32_t, int32_t) const {
            return 0;
        }

    private:
        LevelChunk *_chunkAt(int32_t x, int32_t z) {
            if (mChunk == nullptr || mChunkX != x >> 4 || mChunkZ != z >> 4) {
                mChunkX = x >> 4;
                mChunkZ = z >> 4;
                mChunk = mLevel.peekChunkPtr(mChunkX, mChunkZ);
                mHoldsLight = mChunk != nullptr && mChunk->hasSkyLight();
            }
            return mChunk;
        }

        Level &mLevel;
        LevelChunk *mChunk = nullptr;
        int32_t mChunkX = 0;
        int32_t mChunkZ = 0;
        bool mHoldsLight = false;
    };

    // dimmer neighbours were lit by the removed level: cleared too (emitters re-seeded); brighter or equal
    // ones have another source and spread back in
    template <typename Access>
    void removeLight(Access &access, std::vector<LightNode> &removal, std::vector<LightNode> &spread) {
        for (size_t index = 0; index < removal.size(); ++index) {
            const LightNode node = removal[index];

            for (const auto &offset: NEIGHBOUR_OFFSETS) {
                const int32_t x = node.mX + offset[0];
                const int32_t y = node.mY + offset[1];
                const int32_t z = node.mZ + offset[2];
                if (!access.contains(x, y, z))
                    continue;

                const int current = access.lightAt(x, y, z);
                if (current == 0)
                    continue;

                if (current < node.mLight) {
                    access.setLight(x, y, z, 0);
                    removal.push_back(LightNode{x, y, z, current});

                    const int source = access.sourceAt(x, y, z);
                    if (source > 0) {
                        access.setLight(x, y, z, source);
                        spread.push_back(LightNode{x, y, z, source});
                    }
                } else {
                    spread.push_back(LightNode{x, y, z, current});
                }
            }
        }
    }

    template <typename Access>
    void spreadLight(Access &access, std::vector<LightNode> &spread) {
        for (size_t index = 0; index < spread.size(); ++index) {
            const LightNode node = spread[index];

            const int light = access.lightAt(node.mX, node.mY, node.mZ);
            if (light <= 1)
                continue;

            for (const auto &offset: NEIGHBOUR_OFFSETS) {
                const int32_t x = node.mX + offset[0];
                const int32_t y = node.mY + offset[1];
                const int32_t z = node.mZ + offset[2];
                if (!access.contains(x, y, z))
                    continue;

                // most neighbours are lit already: every block takes at least 1
                const int current = access.lightAt(x, y, z);
                if (light - 1 <= current)
                    continue;

                const int next = light - attenuation(access.stateAt(x, y, z));
                if (next <= current)
                    continue;

                access.setLight(x, y, z, next);
                if (next > 1)
                    spread.push_back(LightNode{x, y, z, next});
            }
        }
    }
}

int64_t LightSystem::packPosition(int32_t x, int32_t y, int32_t z) {
    return (((int64_t) x & 0x3FFFFFF) << 38) | (((int64_t) z & 0x3FFFFFF) << 12) | ((int64_t) (y + 2048) & 0xFFF);
}

float LightSystem::calculateCelestialAngle(int64_t time) {
    const int32_t dayTime = (int32_t) (time % Level::TICKS_PER_DAY);
    float angle = (float) dayTime / (float) Level::TICKS_PER_DAY - 0.25f;

    if (angle < 0.0f)
        ++angle;
    if (angle > 1.0f)
        --angle;

    const float smoothed = 1.0f - (float) ((std::cos((double) angle * MathConstants::PI) + 1.0) / 2.0);
    return angle + (smoothed - angle) / 3.0f;
}

// the dimension tick writes it to the byte the sleep check reads
int32_t LightSystem::calculateSkyLightSubtracted(const Level &level, bool includeWeather) {
    // the time of day one tick ahead while the day moves (game rule 1)
    const float alpha = level.getGameRules().getBool("dodaylightcycle") ? 1.0f : 0.0f;
    float angle = ((float) ((int32_t) level.getTime() % 24000) + alpha) / 24000.0f + -0.25f;
    if (angle < 0.0f)
        angle = angle + 1.0f;
    if (angle > 1.0f)
        angle = angle + -1.0f;
    const float halfCos = FeatureMath::sineAt(3.1415927f * angle * 10430.378f + 16384.0f);
    const float timeOfDay = ((halfCos + 1.0f) * -0.5f + 1.0f - angle) / 3.0f + angle;

    const float turn = timeOfDay * 3.1415927f;
    const float cosine = FeatureMath::sineAt((turn + turn) * 10430.378f + 16384.0f);
    const float dark = std::min(1.0f, std::max(0.0f, 1.0f - (cosine + cosine + 0.5f)));
    float brightness = 1.0f - dark;

    // the weather's fog level has no writer and no wither darkens the sky: both stay neutral
    if (includeWeather && Dimension::hasWeather(level.getDimensionType())) {
        brightness *= 1.0f - level.getRainLevel() * 5.0f * 0.0625f;
        brightness *= 1.0f - level.getLightningLevel() * 5.0f * 0.0625f;
    }

    return (int32_t) ((1.0f - brightness) * SKY_LIGHT_SCALE);
}

void LightSystem::updateHeightAt(LevelChunk &chunk, int x, int z) {
    const LevelChunk &readOnly = chunk;
    for (int index = LevelChunk::SUB_CHUNK_COUNT - 1; index >= 0; --index) {
        const SubChunk &section = readOnly.getSubChunk(index);
        if (section.isEmpty())
            continue;

        const int height = skyHeightInSection(section, x, z);
        if (height != 0) {
            chunk.setHeight(x, z, LevelChunk::MIN_Y + index * 16 + height);
            return;
        }
    }

    chunk.setHeight(x, z, LevelChunk::MIN_Y);
}

void LightSystem::computeHeightmap(LevelChunk &chunk) {
    const LevelChunk &readOnly = chunk;
    std::array<int32_t, 256> heights;
    heights.fill(LevelChunk::MIN_Y);
    size_t remaining = heights.size();
    for (int index = LevelChunk::SUB_CHUNK_COUNT - 1; index >= 0 && remaining != 0; --index) {
        const SubChunk &section = readOnly.getSubChunk(index);
        if (section.isEmpty())
            continue;

        const int32_t baseY = LevelChunk::MIN_Y + index * 16;
        if (section.tryUpdateSkyHeights(heights, baseY, LevelChunk::MIN_Y, remaining))
            continue;

        for (int x = 0; x < 16; ++x) {
            for (int z = 0; z < 16; ++z) {
                int32_t &height = heights[(size_t) (x * 16 + z)];
                if (height != LevelChunk::MIN_Y)
                    continue;

                const int localHeight = skyHeightInSection(section, x, z);
                if (localHeight != 0) {
                    height = baseY + localHeight;
                    --remaining;
                }
            }
        }
    }

    for (int x = 0; x < 16; ++x) {
        for (int z = 0; z < 16; ++z)
            chunk.setHeight(x, z, heights[(size_t) (x * 16 + z)]);
    }
}

void LightSystem::computeSkyLight(Level &level, LevelChunk &chunk) {
    if (!Dimension::hasSkyLight(chunk.getDimension()))
        return;

    computeHeightmap(chunk);
    std::array<int32_t, 256> heights;
    for (int x = 0; x < 16; ++x) {
        for (int z = 0; z < 16; ++z)
            heights[(size_t) (z * 16 + x)] = chunk.getHeight(x, z);
    }
    chunk.fillOpenSky(heights, MAX_LIGHT);

    SkyLightAccess access(level);
    std::vector<LightNode> spread;
    const int32_t baseX = chunk.getX() * 16;
    const int32_t baseZ = chunk.getZ() * 16;
    for (int32_t x = baseX; x < baseX + 16; ++x) {
        for (int32_t z = baseZ; z < baseZ + 16; ++z) {
            const int32_t height = access.heightAt(x, z);
            // open sky only spreads into the block under it and into the columns that reach higher beside it
            int32_t top = height + 1;
            for (int side = 0; side < SIDE_COUNT; ++side) {
                const int32_t sideX = x + NEIGHBOUR_OFFSETS[side][0];
                const int32_t sideZ = z + NEIGHBOUR_OFFSETS[side][2];
                if (!access.contains(sideX, LevelChunk::MIN_Y, sideZ))
                    continue;

                top = std::max(top, access.heightAt(sideX, sideZ));
                if (sideX >> 4 == chunk.getX() && sideZ >> 4 == chunk.getZ())
                    continue;

                for (int32_t y = LevelChunk::MIN_Y; y < height; ++y) {
                    const int light = access.lightAt(sideX, y, sideZ);
                    if (light > 1)
                        spread.push_back(LightNode{sideX, y, sideZ, light});
                }
            }

            for (int32_t y = height; y < top && y <= LevelChunk::MAX_Y; ++y)
                spread.push_back(LightNode{x, y, z, MAX_LIGHT});
        }
    }

    spreadLight(access, spread);
    chunk.compactLight();
}

void LightSystem::computeBlockLight(LevelChunk &chunk) {
    ChunkLightAccess access(chunk);
    std::vector<LightNode> spread;

    for (int index = 0; index < LevelChunk::SUB_CHUNK_COUNT; ++index) {
        if (!static_cast<const LevelChunk &>(chunk).getSubChunk(index).hasLightEmitter())
            continue;

        const int32_t baseY = LevelChunk::MIN_Y + index * 16;
        for (int32_t y = baseY; y < baseY + 16; ++y) {
            for (int32_t z = 0; z < 16; ++z) {
                for (int32_t x = 0; x < 16; ++x) {
                    const int source = emission(chunk.getBlock(x, y, z));
                    if (source <= 0)
                        continue;

                    chunk.setBlockLight(x, y, z, source);
                    spread.push_back(LightNode{x, y, z, source});
                }
            }
        }
    }

    spreadLight(access, spread);
    chunk.compactLight();
}

void LightSystem::relightColumn(LevelChunk &chunk, int x, int z, SkyLightQueue &pending) {
    if (!chunk.hasHeightmap())
        return;

    // a height nobody asked for has lit nothing yet
    const bool known = chunk.hasHeight(x, z);
    const int32_t previous = chunk.getHeight(x, z);
    updateHeightAt(chunk, x, z);
    if (known && chunk.getHeight(x, z) != previous && Dimension::hasSkyLight(chunk.getDimension()))
        pending.mHeights.emplace(packColumn(chunk.getX() * 16 + x, chunk.getZ() * 16 + z), previous);
}

void LightSystem::updateSkyLight(Level &level, SkyLightQueue &pending) {
    if (pending.empty())
        return;

    SkyLightAccess access(level);
    std::vector<LightNode> removal;
    std::vector<LightNode> spread;

    for (const auto &[column, previous]: pending.mHeights) {
        const int32_t x = (int32_t) (column >> 32);
        const int32_t z = (int32_t) (column & 0xffffffff);
        if (!access.contains(x, LevelChunk::MIN_Y, z))
            continue;

        bool lit = access.holdsLight(x, z);
        for (int side = 0; side < SIDE_COUNT && !lit; ++side)
            lit = access.holdsLight(x + NEIGHBOUR_OFFSETS[side][0], z + NEIGHBOUR_OFFSETS[side][2]);
        if (!lit)
            continue;

        const int32_t height = access.heightAt(x, z);
        for (int32_t y = previous; y < height; ++y) {
            access.setLight(x, y, z, 0);
            removal.push_back(LightNode{x, y, z, MAX_LIGHT});
        }
        for (int32_t y = height; y < previous; ++y) {
            access.setLight(x, y, z, MAX_LIGHT);
            spread.push_back(LightNode{x, y, z, MAX_LIGHT});
        }
    }

    for (const int64_t key: pending.mBlocks) {
        const Vector3i position = unpackPosition(key);
        if (!access.contains(position.x, position.y, position.z)
            || position.y >= access.heightAt(position.x, position.z))
            continue;

        // even from the dark: the removal makes the lit neighbours spread into the block again
        const int light = access.lightAt(position.x, position.y, position.z);
        access.setLight(position.x, position.y, position.z, 0);
        removal.push_back(LightNode{position.x, position.y, position.z, light});
    }

    pending.mHeights.clear();
    pending.mBlocks.clear();

    removeLight(access, removal, spread);
    spreadLight(access, spread);
}

void LightSystem::updateBlockLight(Level &level, std::unordered_set<int64_t> &pending) {
    if (pending.empty())
        return;

    LevelLightAccess access(level);
    std::vector<LightNode> removal;
    std::vector<LightNode> spread;

    for (const int64_t key: pending) {
        const Vector3i position = unpackPosition(key);
        const int32_t x = position.x;
        const int32_t y = position.y;
        const int32_t z = position.z;
        if (!access.contains(x, y, z))
            continue;

        const int oldLevel = access.lightAt(x, y, z);
        const int newLevel = emission(access.stateAt(x, y, z));

        if (newLevel < oldLevel) {
            access.setLight(x, y, z, newLevel);
            removal.push_back(LightNode{x, y, z, oldLevel});
            if (newLevel > 0)
                spread.push_back(LightNode{x, y, z, newLevel});
            continue;
        }

        if (newLevel > oldLevel)
            access.setLight(x, y, z, newLevel);

        // lit neighbours re-spread too: light flows into a block just made transparent
        spread.push_back(LightNode{x, y, z, newLevel});
        for (const auto &offset: NEIGHBOUR_OFFSETS) {
            const int32_t neighbourX = x + offset[0];
            const int32_t neighbourY = y + offset[1];
            const int32_t neighbourZ = z + offset[2];
            if (access.contains(neighbourX, neighbourY, neighbourZ)
                && access.lightAt(neighbourX, neighbourY, neighbourZ) > 1)
                spread.push_back(LightNode{neighbourX, neighbourY, neighbourZ, 0});
        }
    }

    pending.clear();

    removeLight(access, removal, spread);
    spreadLight(access, spread);
}

float LightSystem::brightnessAt(Level &level, const Vector3i &position) {
    const int light = std::max(level.getSkyLightAt(position.x, position.y, position.z) - level.getSkyLightSubtracted(),
                               level.getBlockLightAt(position.x, position.y, position.z));
    const float ambient = level.getDimensionType() == DimensionType::Nether ? NETHER_AMBIENT_LIGHT : 0.0f;
    return std::min(1.0f, BRIGHTNESS[std::clamp(light, 0, MAX_LIGHT)] + ambient);
}
