#include "World/Actor/AI/Navigation/PathOptions.h"

#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Storage/BlockStateUpgrades.h"
#include "Core/Json/Json.h"

#include <memory>
#include <utility>

namespace {
    // what a navigation searches through; Declared: can_walk and can_swim say it, the others ignore them
    enum class SearchSpace { Ground, Declared, Water, Air };

    struct NavigationVariant {
        const char *mName;
        NavigationMode mMode;
        SearchSpace mSpace;
    };

    // the game's order: a mob keeps the first one it has
    const NavigationVariant NAVIGATION_COMPONENTS[] = {
            {"minecraft:navigation.walk", NavigationMode::Walk, SearchSpace::Ground},
            {"minecraft:navigation.generic", NavigationMode::Walk, SearchSpace::Declared},
            {"minecraft:navigation.float", NavigationMode::Fly, SearchSpace::Ground},
            {"minecraft:navigation.climb", NavigationMode::Climb, SearchSpace::Ground},
            {"minecraft:navigation.swim", NavigationMode::Swim, SearchSpace::Water},
            {"minecraft:navigation.fly", NavigationMode::Fly, SearchSpace::Air},
            {"minecraft:navigation.hover", NavigationMode::Fly, SearchSpace::Air}};

    const char *const GLIDE_MOVEMENT_COMPONENT = "minecraft:movement.glide";
    // the search goes through the air as well: the wither's still takes the ground of its navigation.walk
    const char *const CAN_FLY_COMPONENT = "minecraft:can_fly";
    const char *const OPEN_DOOR_ANNOTATION = "minecraft:annotation.open_door";
    const char *const BREAK_DOOR_ANNOTATION = "minecraft:annotation.break_door";
    const char *const FLEE_SUN_BEHAVIOR = "minecraft:behavior.flee_sun";
    const char *const PREFERRED_PATH_COMPONENT = "minecraft:preferred_path";
    const char *const BREAK_BLOCKS_COMPONENT = "minecraft:break_blocks";
    const char *const HOME_COMPONENT = "minecraft:home";

    void readFlag(const json::Value &component, const char *key, bool &flag) {
        const json::Value *value = component.get(key);
        if (value != nullptr)
            flag = value->boolean(flag);
    }

    void readAvoidedBlocks(const MobActor &mob, const json::Value &component,
                           std::vector<BlockPlacementFilter::Match> &blocks) {
        const json::Value *list = component.get("blocks_to_avoid");
        if (list == nullptr || !list->isArray())
            return;

        for (const std::unique_ptr<json::Value> &entry: list->mArray) {
            BlockPlacementFilter::Match match;
            if (BlockPlacementFilter::parseMatch(*entry, mob.getIdentifier(), match))
                blocks.push_back(std::move(match));
        }
    }

    void readBreakableBlocks(const json::Value &component, std::unordered_set<std::string> &blocks) {
        const json::Value *list = component.get("breakable_blocks");
        if (list == nullptr || !list->isArray())
            return;

        for (const std::unique_ptr<json::Value> &name: list->mArray) {
            if (name->isString())
                blocks.insert(BlockStateUpgrades::currentName(name->mString));
        }
    }

    void readSearchSpace(const json::Value &component, SearchSpace space, PathOptions &options) {
        switch (space) {
            case SearchSpace::Ground:
                break;
            case SearchSpace::Declared:
                readFlag(component, "can_walk", options.mCanWalk);
                readFlag(component, "can_swim", options.mCanSwim);
                break;
            case SearchSpace::Water:
                options.mCanWalk = false;
                options.mCanSwim = true;
                // whatever the component says
                options.mCanFloat = true;
                options.mAvoidWater = false;
                options.mAvoidDamageBlocks = false;
                break;
            case SearchSpace::Air:
                options.mCanWalk = false;
                options.mCanFly = true;
                break;
        }
    }

    float numberIn(const json::Value &component, const char *key, float fallback) {
        const json::Value *value = component.get(key);
        return value == nullptr ? fallback : (float) value->number(fallback);
    }

    void readPreferredPath(const json::Value &component, PathOptions &options) {
        options.mHasPreferredPath = true;
        options.mDefaultBlockCost = numberIn(component, "default_block_cost", 0.0f);
        options.mJumpCost = numberIn(component, "jump_cost", 0.0f);
        options.mMaxFallBlocks = (int32_t) numberIn(component, "max_fall_blocks", (float) options.mMaxFallBlocks);
        const json::Value *sets = component.get("preferred_path_blocks");
        if (sets == nullptr || !sets->isArray())
            return;

        for (const std::unique_ptr<json::Value> &set: sets->mArray) {
            const float cost = numberIn(*set, "cost", 0.0f);
            const json::Value *blocks = set->get("blocks");
            if (blocks == nullptr || !blocks->isArray())
                continue;
            for (const std::unique_ptr<json::Value> &block: blocks->mArray) {
                const json::Value *name = block->isString() ? block.get() : block->get("name");
                if (name == nullptr)
                    continue;
                const std::string identifier = name->string();
                // a block listed twice keeps its first cost
                options.mBlockCosts.emplace(
                        BlockStateUpgrades::currentName(identifier.find(':') == std::string::npos
                                                                ? "minecraft:" + identifier
                                                                : identifier),
                        cost);
            }
        }
    }

    void readBreakDoor(const json::Value &component, PathOptions &options) {
        constexpr float TICKS_PER_SECOND = 20.0f;
        const char *const DIFFICULTIES[] = {"peaceful", "easy", "normal", "hard"};
        options.mBreaksDoors = true;
        options.mBreakDoorTicks = (int32_t) (numberIn(component, "break_time", 12.0f) * TICKS_PER_SECOND);
        const json::Value *difficulty = component.get("min_difficulty");
        for (int32_t index = 0; difficulty != nullptr && index < 4; ++index) {
            if (difficulty->string() == DIFFICULTIES[index])
                options.mBreakDoorDifficulty = index;
        }
    }

    // the other restrictions only hold the goals that pick a random position
    void readHome(const json::Value &component, PathOptions &options) {
        const json::Value *type = component.get("restriction_type");
        if (type != nullptr && type->string() == "all_movement")
            options.mHomeRadius = numberIn(component, "restriction_radius", 0.0f);
    }
}

PathOptions PathOptions::read(const MobActor &mob) {
    PathOptions options;
    for (const NavigationVariant &candidate: NAVIGATION_COMPONENTS) {
        const json::Value *component = mob.getComponent(candidate.mName);
        if (component == nullptr)
            continue;

        options.mMode = candidate.mMode;
        readFlag(*component, "can_open_doors", options.mCanOpenDoors);
        readFlag(*component, "can_open_iron_doors", options.mCanOpenIronDoors);
        readFlag(*component, "can_pass_doors", options.mCanPassDoors);
        readFlag(*component, "avoid_sun", options.mAvoidSun);
        readFlag(*component, "avoid_water", options.mAvoidWater);
        readFlag(*component, "avoid_damage_blocks", options.mAvoidDamageBlocks);
        readFlag(*component, "avoid_portals", options.mAvoidPortals);
        readFlag(*component, "can_float", options.mCanFloat);
        readFlag(*component, "can_path_over_water", options.mCanFloat);
        readFlag(*component, "can_path_over_lava", options.mCanPathOverLava);
        readFlag(*component, "can_walk_in_lava", options.mCanWalkInLava);
        readFlag(*component, "can_sink", options.mCanSink);
        readFlag(*component, "can_breach", options.mCanBreach);
        readFlag(*component, "can_jump", options.mCanJump);
        readFlag(*component, "can_path_from_air", options.mCanPathFromAir);
        readFlag(*component, "is_amphibious", options.mIsAmphibious);
        readAvoidedBlocks(mob, *component, options.mBlocksToAvoid);
        readSearchSpace(*component, candidate.mSpace, options);
        break;
    }

    if (mob.getComponent(GLIDE_MOVEMENT_COMPONENT) != nullptr || mob.getComponent(CAN_FLY_COMPONENT) != nullptr) {
        options.mMode = NavigationMode::Fly;
        options.mCanFly = true;
    }

    options.mOpensDoors = mob.getComponent(OPEN_DOOR_ANNOTATION) != nullptr;
    if (const json::Value *breakDoor = mob.getComponent(BREAK_DOOR_ANNOTATION))
        readBreakDoor(*breakDoor, options);

    if (mob.getComponent(FLEE_SUN_BEHAVIOR) != nullptr)
        options.mAvoidSun = true;

    if (const json::Value *preferredPath = mob.getComponent(PREFERRED_PATH_COMPONENT))
        readPreferredPath(*preferredPath, options);

    if (const json::Value *breakBlocks = mob.getComponent(BREAK_BLOCKS_COMPONENT))
        readBreakableBlocks(*breakBlocks, options.mBreakableBlocks);

    if (const json::Value *home = mob.getComponent(HOME_COMPONENT))
        readHome(*home, options);

    return options;
}
