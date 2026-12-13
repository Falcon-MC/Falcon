#include "World/Actor/Spawn/SpawnRules.h"

#include "Core/Debug/BedrockLog.h"
#include "EntityDespawnJson.h"
#include "World/Level/Level.h"
#include "World/Level/Storage/BlockStateUpgrades.h"
#include "SpawnRulesJson.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>

namespace {
    const int32_t MAX_SPAWN_DISTANCE = 1024;

    // the game's experimental nether spawning pack holds this one rule: in the nether, endermen only in the biomes
    // tagged spawn_endermen, and warped forests with their own rule capped at 4 underground
    const char *const NETHER_SPAWNING_BALANCE_RULES = R"JSON({
  "minecraft:enderman": {
    "population_control": "monster",
    "conditions": [
      {
        "minecraft:spawns_on_surface": {},
        "minecraft:spawns_underground": {},
        "minecraft:brightness_filter": {"min": 0, "max": 7, "adjust_for_weather": true},
        "minecraft:difficulty_filter": {"min": "easy", "max": "hard"},
        "minecraft:weight": {"default": 10},
        "minecraft:herd": {"min_size": 1, "max_size": 2},
        "minecraft:biome_filter": {"test": "has_biome_tag", "operator": "==", "value": "monster"}
      },
      {
        "minecraft:spawns_underground": {},
        "minecraft:brightness_filter": {"min": 0, "max": 7, "adjust_for_weather": true},
        "minecraft:difficulty_filter": {"min": "easy", "max": "hard"},
        "minecraft:weight": {"default": 6},
        "minecraft:herd": {"min_size": 1, "max_size": 1},
        "minecraft:biome_filter": {"all_of": [
          {"test": "has_biome_tag", "operator": "==", "value": "nether"},
          {"test": "has_biome_tag", "operator": "==", "value": "spawn_endermen"},
          {"test": "has_biome_tag", "operator": "!=", "value": "warped_forest"}
        ]}
      },
      {
        "minecraft:spawns_underground": {},
        "minecraft:difficulty_filter": {"min": "easy", "max": "hard"},
        "minecraft:weight": {"default": 10},
        "minecraft:herd": {"min_size": 1, "max_size": 1},
        "minecraft:density_limit": {"surface": 0, "underground": 4},
        "minecraft:biome_filter": {"test": "has_biome_tag", "operator": "==", "value": "warped_forest"}
      },
      {
        "minecraft:spawns_on_surface": {},
        "minecraft:weight": {"default": 10},
        "minecraft:herd": {"min_size": 4, "max_size": 4},
        "minecraft:biome_filter": [{"test": "has_biome_tag", "operator": "==", "value": "the_end"}]
      }
    ]
  }
})JSON";

    const std::vector<std::string> UNSUPPORTED_COMPONENTS = {"minecraft:delay_filter", "minecraft:mob_event_filter",
                                                             "minecraft:player_in_village_filter"};

    int32_t difficultyOf(const std::string &name, int32_t fallback) {
        if (name == "peaceful")
            return 0;
        if (name == "easy")
            return 1;
        if (name == "normal")
            return 2;
        if (name == "hard")
            return 3;
        return fallback;
    }

    std::vector<std::string> readBlocks(const json::Value &value) {
        std::vector<std::string> blocks;
        const auto add = [&blocks](const json::Value &entry) {
            if (entry.isString())
                blocks.push_back(BlockStateUpgrades::currentName(entry.mString));
            else if (entry.isObject() && entry.get("name") != nullptr)
                blocks.push_back(BlockStateUpgrades::currentName(entry.get("name")->string()));
        };

        if (value.isArray()) {
            for (const std::unique_ptr<json::Value> &entry: value.mArray)
                add(*entry);
        } else {
            add(value);
        }
        return blocks;
    }

    SpawnHerd readHerd(const json::Value &value) {
        SpawnHerd herd;
        herd.mMinSize = std::max(1, value.get("min_size") != nullptr ? value.get("min_size")->integer(1) : 1);
        herd.mMaxSize = std::max(herd.mMinSize,
                                 value.get("max_size") != nullptr ? value.get("max_size")->integer(1) : 1);
        return herd;
    }

    std::string withoutEvent(const std::string &identifier) {
        const size_t event = identifier.find('<');
        return event == std::string::npos ? identifier : identifier.substr(0, event);
    }

    SpawnCondition readCondition(const json::Value &condition) {
        SpawnCondition result;

        for (const std::string &component: UNSUPPORTED_COMPONENTS) {
            if (condition.get(component) != nullptr)
                result.mSupported = false;
        }

        result.mOnSurface = condition.get("minecraft:spawns_on_surface") != nullptr;
        result.mUnderground = condition.get("minecraft:spawns_underground") != nullptr;
        result.mUnderwater = condition.get("minecraft:spawns_underwater") != nullptr;
        result.mLava = condition.get("minecraft:spawns_lava") != nullptr;
        result.mNoBubbles = condition.get("minecraft:disallow_spawns_in_bubble") != nullptr;

        if (const json::Value *weight = condition.get("minecraft:weight")) {
            result.mWeight = std::max(0,
                                      weight->get("default") != nullptr ? weight->get("default")->integer(100) : 100);
            if (const json::Value *rarity = weight->get("rarity"))
                result.mRarity = rarity->integer(5);
        }

        if (const json::Value *herd = condition.get("minecraft:herd")) {
            if (herd->isArray()) {
                for (const std::unique_ptr<json::Value> &entry: herd->mArray)
                    result.mHerds.push_back(readHerd(*entry));
            } else {
                result.mHerds.push_back(readHerd(*herd));
            }
        }
        if (result.mHerds.empty())
            result.mHerds.push_back(SpawnHerd());

        if (const json::Value *permutations = condition.get("minecraft:permute_type")) {
            for (const std::unique_ptr<json::Value> &entry: permutations->mArray) {
                SpawnPermutation permutation;
                permutation.mWeight = entry->get("weight") != nullptr ? entry->get("weight")->integer(0) : 0;
                if (const json::Value *type = entry->get("entity_type"))
                    permutation.mIdentifier = withoutEvent(type->string());
                result.mPermutations.push_back(permutation);
            }
        }

        if (const json::Value *brightness = condition.get("minecraft:brightness_filter")) {
            result.mHasBrightness = true;
            result.mMinBrightness = brightness->get("min") != nullptr ? brightness->get("min")->integer(0) : 0;
            result.mMaxBrightness = brightness->get("max") != nullptr ? brightness->get("max")->integer(15) : 15;
            result.mAdjustForWeather = brightness->get("adjust_for_weather") != nullptr
                                       && brightness->get("adjust_for_weather")->boolean(false);
        }

        if (const json::Value *difficulty = condition.get("minecraft:difficulty_filter")) {
            if (const json::Value *minimum = difficulty->get("min"))
                result.mMinDifficulty = difficultyOf(minimum->string(), 0);
            if (const json::Value *maximum = difficulty->get("max"))
                result.mMaxDifficulty = difficultyOf(maximum->string(), 3);
        }

        if (const json::Value *height = condition.get("minecraft:height_filter")) {
            result.mHasHeight = true;
            result.mMinHeight = height->get("min") != nullptr ? height->get("min")->integer(0) : INT32_MIN;
            result.mMaxHeight = height->get("max") != nullptr ? height->get("max")->integer(0) : INT32_MAX;
        }

        if (const json::Value *distance = condition.get("minecraft:distance_filter")) {
            int32_t minimum = distance->get("min") != nullptr ? distance->get("min")->integer(24) : 24;
            int32_t maximum = distance->get("max") != nullptr ? distance->get("max")->integer(128) : 128;
            if (minimum > maximum)
                std::swap(minimum, maximum);
            result.mMinDistance = std::max(0, minimum);
            result.mMaxDistance = std::min(maximum, MAX_SPAWN_DISTANCE);
        }

        if (const json::Value *age = condition.get("minecraft:world_age_filter"))
            result.mMinWorldAge = age->get("min") != nullptr ? (int64_t) age->get("min")->number(0.0) : 0;

        if (const json::Value *density = condition.get("minecraft:density_limit")) {
            if (const json::Value *surface = density->get("surface"))
                result.mSurfaceDensity = surface->integer(-1);
            if (const json::Value *underground = density->get("underground"))
                result.mUndergroundDensity = underground->integer(-1);
        }

        if (const json::Value *blocks = condition.get("minecraft:spawns_on_block_filter"))
            result.mOnBlocks = readBlocks(*blocks);
        if (const json::Value *blocks = condition.get("minecraft:spawns_on_block_prevented_filter"))
            result.mPreventedBlocks = readBlocks(*blocks);

        if (const json::Value *biome = condition.get("minecraft:biome_filter"))
            result.mBiomeFilter = std::shared_ptr<json::Value>(biome->clone());

        if (const json::Value *spawnEvent = condition.get("minecraft:spawn_event")) {
            if (const json::Value *event = spawnEvent->get("event"))
                result.mSpawnEvent = event->string();
        }

        return result;
    }

    SpawnRule readRule(const std::string &identifier, const json::Value &entry) {
        SpawnRule rule;
        rule.mIdentifier = identifier;
        rule.mPopulation = entry.get("population_control") != nullptr ? entry.get("population_control")->string() : "";
        if (const json::Value *conditions = entry.get("conditions")) {
            for (const std::unique_ptr<json::Value> &condition: conditions->mArray)
                rule.mConditions.push_back(readCondition(*condition));
        }
        return rule;
    }

    DespawnRule readDespawn(const json::Value &component) {
        DespawnRule rule;
        if (const json::Value *distance = component.get("despawn_from_distance")) {
            rule.mFromDistance = true;
            if (const json::Value *minimum = distance->get("min_distance"))
                rule.mMinDistance = (float) minimum->number(rule.mMinDistance);
            if (const json::Value *maximum = distance->get("max_distance"))
                rule.mMaxDistance = (float) maximum->number(rule.mMaxDistance);
        }
        if (const json::Value *chance = component.get("despawn_from_chance"))
            rule.mFromChance = chance->boolean(true);
        if (const json::Value *chance = component.get("min_range_random_chance"))
            rule.mRandomChance = std::max(1, chance->integer(rule.mRandomChance));
        if (const json::Value *inactivity = component.get("despawn_from_inactivity"))
            rule.mFromInactivity = inactivity->boolean(true);
        if (const json::Value *timer = component.get("min_range_inactivity_timer"))
            rule.mInactivitySeconds = std::max(0, timer->integer(rule.mInactivitySeconds));
        return rule;
    }
}

std::vector<SpawnRule> &SpawnRules::_rules() {
    static std::vector<SpawnRule> rules;
    return rules;
}

std::vector<SpawnRule> &SpawnRules::_netherBalanceOverrides() {
    static std::vector<SpawnRule> overrides;
    return overrides;
}

std::vector<SpawnRule> &SpawnRules::_netherBalanceRules() {
    static std::vector<SpawnRule> rules;
    return rules;
}

bool &SpawnRules::_netherBalanceStale() {
    static bool stale = true;
    return stale;
}

std::unordered_set<std::string> &SpawnRules::_packIdentifiers() {
    static std::unordered_set<std::string> identifiers;
    return identifiers;
}

std::unordered_map<std::string, std::string> &SpawnRules::_populations() {
    static std::unordered_map<std::string, std::string> populations;
    return populations;
}

std::unordered_map<std::string, DespawnRule> &SpawnRules::_despawnRules() {
    static std::unordered_map<std::string, DespawnRule> despawnRules;
    return despawnRules;
}

void SpawnRules::initialize() {
    _rules().clear();
    _populations().clear();
    _despawnRules().clear();
    _netherBalanceOverrides().clear();
    _packIdentifiers().clear();
    _netherBalanceStale() = true;

    const std::unique_ptr<json::Value> rules = json::parse(FalconSpawnData::kSpawnRulesJson);
    if (rules == nullptr || !rules->isObject()) {
        LOG_WARN(LogAreaID::Server, "Could not parse the embedded spawn rules");
        return;
    }

    for (const std::string &identifier: rules->mKeys) {
        SpawnRule rule = readRule(identifier, *rules->mObject.at(identifier));
        _populations()[identifier] = rule.mPopulation;
        _rules().push_back(std::move(rule));
    }

    const std::unique_ptr<json::Value> balance = json::parse(NETHER_SPAWNING_BALANCE_RULES);
    if (balance != nullptr && balance->isObject()) {
        for (const std::string &identifier: balance->mKeys)
            _netherBalanceOverrides().push_back(readRule(identifier, *balance->mObject.at(identifier)));
    }

    const std::unique_ptr<json::Value> despawns = json::parse(FalconSpawnData::kEntityDespawnJson);
    if (despawns != nullptr && despawns->isObject()) {
        for (const std::string &identifier: despawns->mKeys) {
            const json::Value &component = *despawns->mObject.at(identifier);
            if (component.get("despawn_from_distance") != nullptr)
                _despawnRules()[identifier] = readDespawn(component);
        }
    }

    LOG_INFO(LogAreaID::Server, "Loaded %zu spawn rules and %zu despawn rules", _rules().size(),
             _despawnRules().size());
}

void SpawnRules::addPack(const std::string &packRoot) {
    namespace fs = std::filesystem;
    const fs::path root = fs::path(packRoot) / "spawn_rules";
    std::error_code error;
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator entry(root, error), end; !error && entry != end; entry.increment(error)) {
        if (entry->is_regular_file(error) && entry->path().extension() == ".json")
            files.push_back(entry->path());
    }
    std::sort(files.begin(), files.end());

    for (const fs::path &path: files) {
        std::ifstream file(path, std::ios::binary);
        std::stringstream contents;
        contents << file.rdbuf();
        const std::unique_ptr<json::Value> document = json::parse(contents.str());
        const json::Value *entry = document != nullptr ? document->get("minecraft:spawn_rules") : nullptr;
        const json::Value *description = entry != nullptr ? entry->get("description") : nullptr;
        const json::Value *identifier = description != nullptr ? description->get("identifier") : nullptr;
        const json::Value *population = description != nullptr ? description->get("population_control") : nullptr;
        const json::Value *conditions = entry != nullptr ? entry->get("conditions") : nullptr;
        if (identifier == nullptr || !identifier->isString() || identifier->mString.empty()
            || population == nullptr || !population->isString() || population->mString.empty()
            || conditions == nullptr || (!conditions->isObject() && !conditions->isArray())) {
            LOG_WARN(LogAreaID::Server, "Invalid spawn rules in %s", path.string().c_str());
            continue;
        }

        SpawnRule rule;
        rule.mIdentifier = identifier->mString;
        rule.mPopulation = population->mString;
        if (conditions->isObject()) {
            rule.mConditions.push_back(readCondition(*conditions));
        } else {
            if (!std::all_of(conditions->mArray.begin(), conditions->mArray.end(),
                             [](const auto &condition) { return condition->isObject(); })) {
                LOG_WARN(LogAreaID::Server, "Invalid spawn conditions in %s", path.string().c_str());
                continue;
            }
            for (const auto &condition: conditions->mArray)
                rule.mConditions.push_back(readCondition(*condition));
        }

        auto &rules = _rules();
        const auto existing = std::find_if(rules.begin(), rules.end(), [&](const SpawnRule &candidate) {
            return candidate.mIdentifier == rule.mIdentifier;
        });
        _populations()[rule.mIdentifier] = rule.mPopulation;
        _packIdentifiers().insert(rule.mIdentifier);
        _netherBalanceStale() = true;
        if (existing == rules.end())
            rules.push_back(std::move(rule));
        else
            *existing = std::move(rule);
    }
}

const std::vector<SpawnRule> &SpawnRules::getRules() {
    return _rules();
}

const std::vector<SpawnRule> &SpawnRules::getRules(const Level &level) {
    if (!level.hasExperiment(NETHER_SPAWNING_BALANCE))
        return _rules();

    if (_netherBalanceStale()) {
        std::vector<SpawnRule> &rules = _netherBalanceRules();
        rules = _rules();
        for (const SpawnRule &override: _netherBalanceOverrides()) {
            if (_packIdentifiers().count(override.mIdentifier) != 0)
                continue;
            const auto existing = std::find_if(rules.begin(), rules.end(), [&](const SpawnRule &candidate) {
                return candidate.mIdentifier == override.mIdentifier;
            });
            if (existing == rules.end())
                rules.push_back(override);
            else
                *existing = override;
        }
        _netherBalanceStale() = false;
    }
    return _netherBalanceRules();
}

const std::string &SpawnRules::getPopulation(const std::string &identifier) {
    static const std::string none;
    const auto found = _populations().find(identifier);
    return found == _populations().end() ? none : found->second;
}

const DespawnRule *SpawnRules::getDespawnRule(const std::string &identifier) {
    const auto found = _despawnRules().find(identifier);
    return found == _despawnRules().end() ? nullptr : &found->second;
}
