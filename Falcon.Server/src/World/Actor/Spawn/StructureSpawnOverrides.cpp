#include "World/Actor/Spawn/StructureSpawnOverrides.h"

#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"

namespace {
    const char *const FORTRESS = "minecraft:fortress";
    const char *const MONUMENT = "minecraft:monument";
    const char *const MONSTER = "monster";

    struct Entry {
        const char *mIdentifier;
        int32_t mWeight;
    };

    // the fortress's monster list in the client's structure spawn table; every entry spawns herds of 2 to 3
    const Entry FORTRESS_MONSTERS[] = {{"minecraft:zombie_pigman", 5},
                                       {"minecraft:magma_cube", 3},
                                       {"minecraft:blaze", 10},
                                       {"minecraft:skeleton", 2},
                                       {"minecraft:wither_skeleton", 8}};
    const int32_t FORTRESS_HERD_MIN = 2;
    const int32_t FORTRESS_HERD_MAX = 3;
    // with nether_spawning_balance every fortress entry also carries a density limit: none on the surface, 3
    // underground
    const int32_t BALANCED_FORTRESS_SURFACE_DENSITY = 0;
    const int32_t BALANCED_FORTRESS_UNDERGROUND_DENSITY = 3;

    // the monster population never spawns on peaceful
    const int32_t MIN_MONSTER_DIFFICULTY = 1;

    std::vector<SpawnRule> buildFortress(bool balanced) {
        std::vector<SpawnRule> rules;
        for (const Entry &entry: FORTRESS_MONSTERS) {
            SpawnCondition condition;
            condition.mOnSurface = true;
            condition.mUnderground = true;
            condition.mWeight = entry.mWeight;
            condition.mHerds.push_back(SpawnHerd{FORTRESS_HERD_MIN, FORTRESS_HERD_MAX});
            condition.mMinDifficulty = MIN_MONSTER_DIFFICULTY;
            if (balanced) {
                condition.mSurfaceDensity = BALANCED_FORTRESS_SURFACE_DENSITY;
                condition.mUndergroundDensity = BALANCED_FORTRESS_UNDERGROUND_DENSITY;
            }

            SpawnRule rule;
            rule.mIdentifier = entry.mIdentifier;
            rule.mPopulation = MONSTER;
            rule.mConditions.push_back(std::move(condition));
            rules.push_back(std::move(rule));
        }
        return rules;
    }

    // the monument's entry in the client's structure spawn table: guardians alone, in herds of 2 to 4, in water
    std::vector<SpawnRule> buildMonument() {
        SpawnCondition condition;
        condition.mOnSurface = true;
        condition.mUnderground = true;
        condition.mUnderwater = true;
        condition.mWeight = 1;
        condition.mHerds.push_back(SpawnHerd{2, 4});
        condition.mMinDifficulty = MIN_MONSTER_DIFFICULTY;

        SpawnRule rule;
        rule.mIdentifier = "minecraft:guardian";
        rule.mPopulation = MONSTER;
        rule.mConditions.push_back(std::move(condition));
        return {rule};
    }
}

const std::vector<SpawnRule> *StructureSpawnOverrides::forStructure(const std::string &structure,
                                                                    const std::string &population,
                                                                    bool netherSpawningBalance) {
    static const std::vector<SpawnRule> fortress = buildFortress(false);
    static const std::vector<SpawnRule> balancedFortress = buildFortress(true);
    static const std::vector<SpawnRule> monument = buildMonument();
    if (structure == FORTRESS && population == MONSTER)
        return netherSpawningBalance ? &balancedFortress : &fortress;
    if (structure == MONUMENT && population == MONSTER)
        return &monument;
    return nullptr;
}

const std::vector<SpawnRule> *StructureSpawnOverrides::find(Level &level, const Vector3i &position,
                                                            const std::string &population) {
    LevelChunk *chunk = level.peekChunkPtr(position.x >> 4, position.z >> 4);
    if (chunk == nullptr || chunk->getStructureBounds().empty())
        return nullptr;

    // the piece boxes the chunk recorded, not the whole start
    const bool balanced = level.hasExperiment(SpawnRules::NETHER_SPAWNING_BALANCE);
    for (const std::string &name: chunk->getStructureBounds().namesAt(position.x, position.y, position.z)) {
        if (const std::vector<SpawnRule> *rules = forStructure(name, population, balanced))
            return rules;
    }
    return nullptr;
}
