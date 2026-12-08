#include "World/Actor/Spawn/NaturalSpawner.h"

#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Spawn/StructureSpawnOverrides.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/LevelGen/Biome/BiomeChunkGenDataRegistry.h"
#include "World/Level/Level.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Chunk/SubChunk.h"
#include "World/Level/LightSystem.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Protocol/Types/StartGameTypes.h"

#include <cstring>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace {
    // pool indices of the 26.60 population_control parser
    const char *const POOLS[NaturalSpawner::POOL_COUNT] = {"animal",  "monster", "water_animal", "villager",
                                                           "ambient", "cat",     "pillager"};

    // written by the 26.60 Dimension constructor, read by the spawner;
    // row 0 underground, row 1 surface
    const int32_t POOL_CAPS[2][NaturalSpawner::POOL_COUNT] = {{4, 16, 36, 0, 2, 0, 8}, {4, 8, 36, 0, 0, 4, 8}};

    const int32_t MONSTER_POOL = 1;

    const int32_t CHUNK_SPAWN_ROLL = 2000;
    const int32_t CHUNK_SPAWN_THRESHOLD = 10;
    const int32_t COUNT_CHUNK_RADIUS = 4;
    const int32_t MAX_SPAWNED_MOBS = 200;
    const float HERD_OFFSET = 0.49f;
    const int32_t TICKS_PER_SECOND = 20;

    int32_t poolIndex(const std::string &population) {
        for (int32_t index = 0; index < NaturalSpawner::POOL_COUNT; ++index) {
            if (population == POOLS[index])
                return index;
        }
        return -1;
    }

    bool isSolid(const BlockState &state) {
        const BlockData *data = BlockDataTable::find(state.mName.c_str());
        return data != nullptr && data->mSolid;
    }

    bool isPassable(const BlockState &state) {
        const LiquidView liquid(state);
        return !isSolid(state) && !liquid.isLiquid() && !liquid.isBubbleColumn();
    }

    bool testFilter(const json::Value &filter, int32_t biome, bool snowCovered);

    bool testAll(const json::Value &filters, int32_t biome, bool snowCovered) {
        if (!filters.isArray())
            return testFilter(filters, biome, snowCovered);

        for (const std::unique_ptr<json::Value> &entry: filters.mArray) {
            if (!testFilter(*entry, biome, snowCovered))
                return false;
        }
        return true;
    }

    bool testAny(const json::Value &filters, int32_t biome, bool snowCovered) {
        if (!filters.isArray())
            return testFilter(filters, biome, snowCovered);

        for (const std::unique_ptr<json::Value> &entry: filters.mArray) {
            if (testFilter(*entry, biome, snowCovered))
                return true;
        }
        return false;
    }

    bool testFilter(const json::Value &filter, int32_t biome, bool snowCovered) {
        if (filter.isArray())
            return testAll(filter, biome, snowCovered);
        if (const json::Value *all = filter.get("all_of"))
            return testAll(*all, biome, snowCovered);
        if (const json::Value *any = filter.get("any_of"))
            return testAny(*any, biome, snowCovered);
        if (const json::Value *none = filter.get("none_of"))
            return !testAny(*none, biome, snowCovered);

        const json::Value *test = filter.get("test");
        if (test == nullptr)
            return true;

        const json::Value *operation = filter.get("operator");
        const std::string op = operation == nullptr ? "==" : operation->string();
        const bool negate = op == "!=" || op == "not" || op == "<>";
        const json::Value *value = filter.get("value");

        bool result;
        if (test->string() == "has_biome_tag")
            result = value != nullptr && BiomeChunkGenDataRegistry::hasTag(biome, value->string());
        else if (test->string() == "is_snow_covered")
            result = snowCovered == (value == nullptr || value->boolean(true));
        else
            return false;

        return negate ? !result : result;
    }

    std::string permute(const SpawnCondition &condition, const std::string &identifier, int64_t roll) {
        for (const SpawnPermutation &permutation: condition.mPermutations) {
            roll -= std::max(0, permutation.mWeight);
            if (roll < 0)
                return permutation.mIdentifier.empty() ? identifier : permutation.mIdentifier;
        }
        return identifier;
    }

    int64_t permutationWeight(const SpawnCondition &condition) {
        int64_t total = 0;
        for (const SpawnPermutation &permutation: condition.mPermutations)
            total += std::max(0, permutation.mWeight);
        return total;
    }
}

int32_t NaturalSpawner::_nextInt(int32_t bound) {
    if (bound <= 1)
        return 0;

    std::uniform_int_distribution<int32_t> distribution(0, bound - 1);
    return distribution(mRandom);
}

float NaturalSpawner::_nextFloat() {
    std::uniform_real_distribution<float> distribution(0.0f, 1.0f);
    return distribution(mRandom);
}

int32_t NaturalSpawner::countPopulationActors(ServerNetworkHandler &owner, Level &level) {
    int32_t count = 0;
    const char *lastIdentifier = nullptr;
    bool lastPopulated = false;
    for (auto &entry: owner.getActorMap()) {
        const ServerActor &actor = *entry.second;
        if (!actor.isAlive() || !actor.isIn(level))
            continue;

        const char *identifier = actor.getIdentifier();
        if (lastIdentifier == nullptr || (identifier != lastIdentifier && std::strcmp(identifier, lastIdentifier) != 0))
            lastPopulated = !SpawnRules::getPopulation(identifier).empty();
        lastIdentifier = identifier;
        if (lastPopulated)
            ++count;
    }
    return count;
}

void NaturalSpawner::tick(ServerNetworkHandler &owner, Level &level) {
    std::vector<Vector3f> players;
    for (auto &entry: owner.getPlayers()) {
        const ServerPlayer &player = entry.second;
        if (!player.isSpawned() || player.isDead() || !player.isIn(level)
            || player.isSpectator())
            continue;
        players.push_back(player.getPosition());
    }
    if (players.empty())
        return;

    _despawn(owner, level, players);

    if (!level.getGameRules().getBool("domobspawning"))
        return;

    int32_t mobCount = countPopulationActors(owner, level);

    const int32_t difficulty = (int32_t) owner.getProperties().getDifficulty();
    // a ticking chunk goes on only when nextInt(2000) <= 10: the gap to the next one that does is drawn
    // at once, the same odds without a roll a chunk
    const std::vector<int64_t> columns = level.getActiveColumnOrder();
    std::geometric_distribution<size_t> gap((double) (CHUNK_SPAWN_THRESHOLD + 1) / (double) CHUNK_SPAWN_ROLL);
    for (size_t index = gap(mRandom); index < columns.size(); index += 1 + gap(mRandom)) {
        const int64_t column = columns[index];
        _tickChunk(owner, level, (int32_t) (column >> 32), (int32_t) (column & 0xffffffff), difficulty, mobCount,
                   players);
    }
}

void NaturalSpawner::_tickChunk(ServerNetworkHandler &owner, Level &level, int32_t chunkX, int32_t chunkZ,
                                int32_t difficulty, int32_t &mobCount, const std::vector<Vector3f> &players) {
    const LevelChunk *chunk = level.peekChunkPtr(chunkX, chunkZ);
    if (chunk == nullptr)
        return;

    const int32_t x = chunkX * 16 + _nextInt(16);
    const int32_t z = chunkZ * 16 + _nextInt(16);
    const int32_t localX = x & 15;
    const int32_t localZ = z & 15;
    const int32_t minY = level.getMinY();
    const BlockState *previous = nullptr;
    bool previousSolid = false;
    const auto solid = [&](const BlockState &state) {
        if (previous != &state) {
            previous = &state;
            previousSolid = isSolid(state);
        }
        return previousSolid;
    };

    // column walked down from the top: the first floor is surface, every one below underground; each spawns one
    // herd after recounting the mobs around the chunk
    bool surface = true;
    int32_t y = level.getMaxY();
    while (y > minY) {
        while (y > minY && solid(chunk->getBlock(localX, y, localZ)))
            --y;
        // Empty sections contain no floor. In a nonempty section, search the same column in order.
        while (y > minY) {
            const int index = LevelChunk::subChunkIndexFor(y - 1);
            const SubChunk &section = chunk->getSubChunk(index);
            const int32_t bottom = std::max(minY, LevelChunk::MIN_Y + index * 16);
            if (section.isLayerEmpty(0)) {
                y = bottom;
                continue;
            }
            while (y > bottom && !solid(section.getBlock(localX, (y - 1) & 15, localZ)))
                --y;
            if (y > bottom)
                break;
        }
        if (y <= minY)
            return;

        int32_t siteY = y;
        if (surface && LiquidView(chunk->getBlock(localX, y, localZ)).isWater()) {
            int32_t top = y;
            while (top + 1 < level.getMaxY() && LiquidView(chunk->getBlock(localX, top + 1, localZ)).isWater())
                ++top;
            siteY += _nextInt(top - y + 1);
        }

        SpawnSite site;
        if (_makeSite(level, Vector3i(x, siteY, z), players, surface, site)) {
            Counts counts;
            _count(owner, level, chunkX, chunkZ, counts);
            _spawnCluster(owner, level, site, difficulty, mobCount, counts);
            // Spawn callbacks may have changed the column. Reacquire it before resuming the scan.
            if (y - 1 > minY)
                chunk = &level.getChunk(chunkX, chunkZ);
        }

        surface = false;
        --y;
    }
}

void NaturalSpawner::_census(ServerNetworkHandler &owner, Level &level) {
    if (mCensusLevel == &level && mCensusSerial == owner.getActorSetSerial() && mCensusTick == owner.getCurrentTick())
        return;

    mCensusLevel = &level;
    mCensusSerial = owner.getActorSetSerial();
    mCensusTick = owner.getCurrentTick();
    mCensus.clear();
    for (auto &entry: owner.getActorMap()) {
        const ServerActor &actor = *entry.second;
        if (!actor.isAlive() || !actor.isIn(level))
            continue;

        const Vector3f &position = actor.getPosition();
        mCensus.push_back(Counted{entry.first, (int32_t) std::floor(position.x) >> 4,
                                  (int32_t) std::floor(position.z) >> 4,
                                  poolIndex(SpawnRules::getPopulation(actor.getIdentifier())), actor.getIdentifier()});
    }

    for (auto iterator = mSurfaceMobs.begin(); iterator != mSurfaceMobs.end();) {
        const auto found = owner.getActorMap().find(*iterator);
        if (found == owner.getActorMap().end() || !found->second->isAlive())
            iterator = mSurfaceMobs.erase(iterator);
        else
            ++iterator;
    }
}

void NaturalSpawner::_count(ServerNetworkHandler &owner, Level &level, int32_t chunkX, int32_t chunkZ, Counts &counts) {
    _census(owner, level);
    for (const Counted &counted: mCensus) {
        if (std::abs(counted.mChunkX - chunkX) > COUNT_CHUNK_RADIUS
            || std::abs(counted.mChunkZ - chunkZ) > COUNT_CHUNK_RADIUS)
            continue;

        // a mob not spawned on the surface counts as underground, like a missing "Surface" tag
        const int32_t row = mSurfaceMobs.count(counted.mId) != 0 ? 1 : 0;
        if (counted.mPool >= 0)
            ++counts.mPools[row][counted.mPool];
        ++counts.mTypes[row][counted.mIdentifier];
    }
}

void NaturalSpawner::_collectCandidates(Level &level, const SpawnSite &site, int32_t difficulty,
                                        std::vector<Candidate> &candidates, int32_t &totalWeight) {
    const auto consider = [&](const SpawnRule &rule) {
        const MobActor *prototype = ActorClassRegistry::getMobPrototype(rule.mIdentifier);
        if (prototype != nullptr) {
            if (!prototype->canSpawnNaturally(level, site.mPosition, site.mBiome, site.mLight, mRandom))
                return;
        } else {
            const auto *definition = CustomContentRegistry::getInstance().getActorDefinition(rule.mIdentifier);
            if (definition == nullptr || definition->mIsProjectile)
                return;
        }

        for (const SpawnCondition &condition: rule.mConditions) {
            if (!_matches(level, site, condition, difficulty)
                || condition.mWeight > std::numeric_limits<int32_t>::max() - totalWeight)
                continue;

            candidates.push_back(Candidate{&rule, &condition});
            totalWeight += condition.mWeight;
        }
    };

    // a structure piece can replace the monsters of the spot with its own list
    const std::vector<SpawnRule> *monsters =
            StructureSpawnOverrides::find(level, site.mPosition, POOLS[MONSTER_POOL]);
    for (const SpawnRule &rule: SpawnRules::getRules(level)) {
        if (monsters == nullptr || rule.mPopulation != POOLS[MONSTER_POOL])
            consider(rule);
    }
    if (monsters != nullptr) {
        for (const SpawnRule &rule: *monsters)
            consider(rule);
    }
}

std::vector<std::string> NaturalSpawner::candidatesAt(Level &level, const Vector3i &position, bool surface,
                                                      int32_t difficulty, const std::vector<Vector3f> &players) {
    std::vector<std::string> identifiers;
    SpawnSite site;
    if (!_makeSite(level, position, players, surface, site))
        return identifiers;

    std::vector<Candidate> candidates;
    int32_t totalWeight = 0;
    _collectCandidates(level, site, difficulty, candidates, totalWeight);
    for (const Candidate &candidate: candidates)
        identifiers.push_back(candidate.mRule->mIdentifier);
    return identifiers;
}

void NaturalSpawner::_spawnCluster(ServerNetworkHandler &owner, Level &level, const SpawnSite &site, int32_t difficulty,
                                   int32_t &mobCount, Counts &counts) {
    std::vector<Candidate> candidates;
    int32_t totalWeight = 0;
    _collectCandidates(level, site, difficulty, candidates, totalWeight);
    if (totalWeight <= 0)
        return;

    int32_t roll = _nextInt(totalWeight);
    const Candidate *chosen = nullptr;
    for (const Candidate &candidate: candidates) {
        roll -= candidate.mCondition->mWeight;
        if (roll < 0) {
            chosen = &candidate;
            break;
        }
    }
    if (chosen == nullptr)
        return;

    const SpawnRule &rule = *chosen->mRule;
    const SpawnCondition &condition = *chosen->mCondition;
    if (condition.mRarity > 0 && _nextInt(condition.mRarity) != 0)
        return;

    // squaring the roll biases herds toward their minimum size
    const SpawnHerd &herd = condition.mHerds[(size_t) _nextInt((int32_t) condition.mHerds.size())];
    const float factor = _nextFloat();
    const double rolled = herd.mMinSize + (double) std::round((float) (herd.mMaxSize - herd.mMinSize) * (factor * factor));
    int32_t size = (int32_t) std::min(rolled, (double) MAX_SPAWNED_MOBS);
    if (size <= 0 || !_canSpawnAt(level, site, condition))
        return;

    if (size + mobCount > MAX_SPAWNED_MOBS)
        size = std::max(0, MAX_SPAWNED_MOBS - mobCount);

    const int32_t row = site.mSurface ? 1 : 0;
    const int32_t density = site.mSurface ? condition.mSurfaceDensity : condition.mUndergroundDensity;
    if (density >= 0) {
        const int32_t existing = counts.mTypes[row][rule.mIdentifier];
        if (existing + size >= density)
            size = density - existing;
    }

    // one position for the whole herd; members stop only at the pool cap
    const int32_t pool = poolIndex(rule.mPopulation);
    const Vector3f position((float) site.mPosition.x + HERD_OFFSET, (float) site.mPosition.y,
                            (float) site.mPosition.z + HERD_OFFSET);
    const int64_t weight = permutationWeight(condition);
    for (; size > 0; --size) {
        if (pool < 0 || POOL_CAPS[row][pool] <= 0 || counts.mPools[row][pool] >= POOL_CAPS[row][pool])
            continue;

        const int64_t permutationRoll = weight <= std::numeric_limits<int32_t>::max()
                                                ? _nextInt((int32_t) weight)
                                                : std::uniform_int_distribution<int64_t>(0, weight - 1)(mRandom);
        const std::string identifier = permute(condition, rule.mIdentifier, permutationRoll);
        Vector3f placed = position;
        const MobActor *prototype = ActorClassRegistry::getMobPrototype(identifier);
        if (prototype != nullptr) {
            if (!prototype->placeNaturalSpawn(owner, level, placed, mRandom))
                continue;
        } else {
            const auto *definition = CustomContentRegistry::getInstance().getActorDefinition(identifier);
            if (definition == nullptr || definition->mIsProjectile)
                continue;
        }

        ServerActor *spawned = owner.spawnActor(level, identifier, placed, [](ServerActor &actor) {
            actor.setPersistent(false);
        }, condition.mSpawnEvent);
        if (spawned == nullptr)
            continue;

        const std::string &population = SpawnRules::getPopulation(identifier);
        const int32_t spawnedPool = poolIndex(population);
        if (!population.empty())
            ++mobCount;
        if (spawnedPool >= 0)
            ++counts.mPools[row][spawnedPool];
        ++counts.mTypes[row][identifier];
        if (site.mSurface)
            mSurfaceMobs.insert(spawned->getUniqueId());
    }
}

void NaturalSpawner::_despawn(ServerNetworkHandler &owner, Level &level, const std::vector<Vector3f> &players) {
    std::vector<int64_t> removed;

    // actors come in runs of one type: the rule of the last identifier asked is kept
    const char *lastIdentifier = nullptr;
    const DespawnRule *rule = nullptr;
    for (auto &entry: owner.getActorMap()) {
        ServerActor &actor = *entry.second;
        const char *identifier = actor.getIdentifier();
        if (lastIdentifier == nullptr || (identifier != lastIdentifier && std::strcmp(identifier, lastIdentifier) != 0))
            rule = SpawnRules::getDespawnRule(identifier);
        lastIdentifier = identifier;
        if (rule == nullptr || !rule->mFromDistance)
            continue;

        if (!actor.isAlive() || actor.isPersistent() || !actor.isIn(level))
            continue;

        float nearest = std::numeric_limits<float>::max();
        for (const Vector3f &player: players) {
            const Vector3f position = actor.getPosition();
            const float dx = position.x - player.x;
            const float dy = position.y - player.y;
            const float dz = position.z - player.z;
            nearest = std::min(nearest, dx * dx + dy * dy + dz * dz);
        }

        const float distance = std::sqrt(nearest);
        if (distance > rule->mMaxDistance) {
            removed.push_back(entry.first);
            continue;
        }

        if (distance <= rule->mMinDistance) {
            actor.setFarFromPlayerTicks(0);
            continue;
        }

        actor.setFarFromPlayerTicks(actor.getFarFromPlayerTicks() + 1);
        if (!rule->mFromChance && !rule->mFromInactivity)
            continue;
        if (rule->mFromInactivity && actor.getFarFromPlayerTicks() <= rule->mInactivitySeconds * TICKS_PER_SECOND)
            continue;
        if (rule->mFromChance && _nextInt(rule->mRandomChance) != 0)
            continue;

        removed.push_back(entry.first);
    }

    for (const int64_t uniqueId: removed)
        owner.removeActor(uniqueId);
}

bool NaturalSpawner::_makeSite(Level &level, const Vector3i &position, const std::vector<Vector3f> &players,
                               bool surface, SpawnSite &site) {
    if (position.y <= level.getMinY() || position.y >= level.getMaxY())
        return false;

    const BlockState state = level.getBlockState(position.x, position.y, position.z);
    const BlockState above = level.getBlockState(position.x, position.y + 1, position.z);
    const BlockState below = level.getBlockState(position.x, position.y - 1, position.z);
    const LiquidView liquid(state);
    const LiquidView aboveLiquid(above);

    site.mPosition = position;
    site.mSurface = surface;
    site.mInWater = liquid.isWater();
    site.mInLava = liquid.isLava();
    site.mWater = site.mInWater && aboveLiquid.isWater();
    site.mLava = site.mInLava && aboveLiquid.isLava();
    site.mBubble = liquid.isBubbleColumn();
    site.mBelow = below.mName;
    site.mSnow = state.mName == "minecraft:snow_layer" || below.mName == "minecraft:snow";

    if (!site.mInWater && !site.mInLava && !site.mBubble && (!isPassable(state) || !isPassable(above)))
        return false;

    LevelChunk *chunk = level.peekChunkPtr(position.x >> 4, position.z >> 4);
    site.mBiome = chunk == nullptr ? 0 : (int32_t) chunk->getBiomeAt(position.x & 15, position.y, position.z & 15);

    const int32_t blockLight = level.getBlockLightAt(position.x, position.y, position.z);
    const int32_t skyLight = level.getSkyLightAt(position.x, position.y, position.z);
    site.mLight = std::max(blockLight, skyLight - level.getSkyLightSubtracted());
    site.mLightWithoutWeather = std::max(blockLight, skyLight - LightSystem::calculateSkyLightSubtracted(level, false));

    float nearest = std::numeric_limits<float>::max();
    for (const Vector3f &player: players) {
        const float dx = (float) position.x - player.x;
        const float dy = (float) position.y - player.y;
        const float dz = (float) position.z - player.z;
        nearest = std::min(nearest, dx * dx + dy * dy + dz * dz);
    }
    site.mPlayerDistance = std::sqrt(nearest);
    return true;
}

bool NaturalSpawner::_matches(Level &level, const SpawnSite &site, const SpawnCondition &condition,
                              int32_t difficulty) const {
    if (!condition.mSupported || condition.mWeight <= 0)
        return false;

    if (condition.mHasHeight && (site.mPosition.y < condition.mMinHeight || site.mPosition.y > condition.mMaxHeight))
        return false;

    // every environment flag of the site must be allowed by the rule
    if (site.mWater && !condition.mUnderwater)
        return false;
    if (site.mLava && !condition.mLava)
        return false;
    if (site.mSurface ? !condition.mOnSurface : !condition.mUnderground)
        return false;
    if (condition.mNoBubbles && site.mBubble)
        return false;

    if (difficulty < condition.mMinDifficulty || difficulty > condition.mMaxDifficulty)
        return false;

    if (condition.mHasBrightness) {
        const int32_t light = condition.mAdjustForWeather ? site.mLight : site.mLightWithoutWeather;
        if (light < condition.mMinBrightness || light > condition.mMaxBrightness)
            return false;
    }

    if (condition.mMinWorldAge > 0 && level.getTime() < condition.mMinWorldAge)
        return false;

    return condition.mBiomeFilter == nullptr || testFilter(*condition.mBiomeFilter, site.mBiome, site.mSnow);
}

bool NaturalSpawner::_canSpawnAt(Level &level, const SpawnSite &site, const SpawnCondition &condition) const {
    // needs its neighbouring chunks and a player within the rule's distances
    const int32_t chunkX = site.mPosition.x >> 4;
    const int32_t chunkZ = site.mPosition.z >> 4;
    for (int32_t neighbourX = chunkX - 1; neighbourX <= chunkX + 1; ++neighbourX) {
        for (int32_t neighbourZ = chunkZ - 1; neighbourZ <= chunkZ + 1; ++neighbourZ) {
            if (!level.isChunkResident(neighbourX, neighbourZ))
                return false;
        }
    }

    if (site.mPlayerDistance > (float) condition.mMaxDistance || site.mPlayerDistance < (float) condition.mMinDistance)
        return false;

    if (!condition.mOnBlocks.empty()
        && std::find(condition.mOnBlocks.begin(), condition.mOnBlocks.end(), site.mBelow) == condition.mOnBlocks.end())
        return false;

    if (std::find(condition.mPreventedBlocks.begin(), condition.mPreventedBlocks.end(), site.mBelow)
        != condition.mPreventedBlocks.end())
        return false;

    return condition.mUnderwater == site.mInWater && condition.mLava == site.mInLava;
}
