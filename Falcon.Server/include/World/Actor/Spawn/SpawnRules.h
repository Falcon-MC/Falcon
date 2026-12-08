#pragma once

#include "Core/Json/Json.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class Level;

struct SpawnHerd {
    int32_t mMinSize = 1;
    int32_t mMaxSize = 1;
};

struct SpawnPermutation {
    int32_t mWeight = 0;
    std::string mIdentifier;
};

struct SpawnCondition {
    bool mSupported = true;
    bool mOnSurface = false;
    bool mUnderground = false;
    bool mUnderwater = false;
    bool mLava = false;
    bool mNoBubbles = false;
    int32_t mWeight = 100;
    int32_t mRarity = 0;
    std::vector<SpawnHerd> mHerds;
    std::vector<SpawnPermutation> mPermutations;
    bool mHasBrightness = false;
    int32_t mMinBrightness = 0;
    int32_t mMaxBrightness = 15;
    bool mAdjustForWeather = false;
    int32_t mMinDifficulty = 0;
    int32_t mMaxDifficulty = 3;
    bool mHasHeight = false;
    int32_t mMinHeight = 0;
    int32_t mMaxHeight = 0;
    // without a distance_filter the game still keeps mobs 24 to 128 blocks from a player
    int32_t mMinDistance = 24;
    int32_t mMaxDistance = 128;
    int64_t mMinWorldAge = 0;
    int32_t mSurfaceDensity = -1;
    int32_t mUndergroundDensity = -1;
    std::vector<std::string> mOnBlocks;
    std::vector<std::string> mPreventedBlocks;
    std::shared_ptr<json::Value> mBiomeFilter;
    // runs instead of minecraft:entity_spawned, as an identifier<event> spawn does
    std::string mSpawnEvent;
};

struct SpawnRule {
    std::string mIdentifier;
    std::string mPopulation;
    std::vector<SpawnCondition> mConditions;
};

struct DespawnRule {
    bool mFromDistance = false;
    float mMinDistance = 32.0f;
    float mMaxDistance = 128.0f;
    bool mFromChance = true;
    int32_t mRandomChance = 800;
    bool mFromInactivity = true;
    int32_t mInactivitySeconds = 30;
};

class SpawnRules {
public:
    // the experiment whose pack replaces the enderman's spawn rule
    static constexpr const char *NETHER_SPAWNING_BALANCE = "nether_spawning_balance";

    static void initialize();

    static void addPack(const std::string &packRoot);

    static const std::vector<SpawnRule> &getRules();

    // the rules the level spawns from: an enabled experiment's pack sits above the game's rules, below the behavior
    // packs
    static const std::vector<SpawnRule> &getRules(const Level &level);

    static const std::string &getPopulation(const std::string &identifier);

    static const DespawnRule *getDespawnRule(const std::string &identifier);

private:
    static std::vector<SpawnRule> &_rules();

    // the nether_spawning_balance pack's own rules, then the rule set they make with the others
    static std::vector<SpawnRule> &_netherBalanceOverrides();

    static std::vector<SpawnRule> &_netherBalanceRules();

    static bool &_netherBalanceStale();

    // identifiers a behavior pack defines: they win over the experiment's
    static std::unordered_set<std::string> &_packIdentifiers();

    static std::unordered_map<std::string, std::string> &_populations();

    static std::unordered_map<std::string, DespawnRule> &_despawnRules();
};
