#pragma once

#include "World/Level/Block/BlockPlacementFilter.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class MobActor;

enum class NavigationMode { Walk, Climb, Swim, Fly };

// from the active minecraft:navigation.* component; defaults match the component's
struct PathOptions {
    NavigationMode mMode = NavigationMode::Walk;
    // what the search goes through: the ground, the water, the air, or several of them
    bool mCanWalk = true;
    bool mCanSwim = false;
    bool mCanFly = false;
    // the closed doors the search goes through
    bool mCanOpenDoors = false;
    bool mCanOpenIronDoors = false;
    bool mCanPassDoors = true;
    // minecraft:annotation.open_door and break_door: the mob stops at the doors of its path
    bool mOpensDoors = false;
    bool mBreaksDoors = false;
    int32_t mBreakDoorTicks = 240;
    // the least one, 3 is hard
    int32_t mBreakDoorDifficulty = 3;
    bool mAvoidSun = false;
    bool mAvoidWater = false;
    bool mAvoidDamageBlocks = false;
    bool mAvoidPortals = false;
    // can_float, or can_path_over_water when it is there: the game keeps one flag for both
    bool mCanFloat = false;
    bool mCanPathOverLava = false;
    bool mCanWalkInLava = false;
    bool mCanSink = true;
    bool mCanBreach = false;
    bool mCanJump = true;
    bool mCanPathFromAir = false;
    bool mIsAmphibious = false;
    std::vector<BlockPlacementFilter::Match> mBlocksToAvoid;
    // minecraft:break_blocks: no obstacle while mobs may grief
    std::unordered_set<std::string> mBreakableBlocks;
    // of a minecraft:home that restricts all movement; negative without
    float mHomeRadius = -1.0f;
    // minecraft:preferred_path: the cost of walking onto each ground block, of a jump, in blocks of walk
    bool mHasPreferredPath = false;
    float mDefaultBlockCost = 0.0f;
    float mJumpCost = 0.0f;
    // the deepest drop a path takes, whatever the mob's health
    int32_t mMaxFallBlocks = 3;
    std::unordered_map<std::string, float> mBlockCosts;

    static PathOptions read(const MobActor &mob);

    // can_walk_in_lava without can_sink: the mob holds its height in lava and walks on top of it
    bool floatsOnLava() const {
        return mCanWalkInLava && !mCanSink;
    }
};
