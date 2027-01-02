#include "World/Actor/AI/Goal/BehaviorGoals.h"

#include "World/Actor/AI/Goal/AdmireItemGoal.h"
#include "World/Actor/AI/Goal/AvoidBlockGoal.h"
#include "World/Actor/AI/Goal/AvoidMobTypeGoal.h"
#include "World/Actor/AI/Goal/BarterGoal.h"
#include "World/Actor/AI/Goal/BegGoal.h"
#include "World/Actor/AI/Goal/BehaviorItems.h"
#include "World/Actor/AI/Goal/BreedGoal.h"
#include "World/Actor/AI/Goal/DefendVillageTargetGoal.h"
#include "World/Actor/AI/Goal/DragonGoals.h"
#include "World/Actor/AI/Goal/DropItemForGoal.h"
#include "World/Actor/AI/Goal/CelebrateGoal.h"
#include "World/Actor/AI/Goal/CelebrateSurviveGoal.h"
#include "World/Actor/AI/Goal/ChargeHeldItemGoal.h"
#include "World/Actor/AI/Goal/CircleAroundAnchorGoal.h"
#include "World/Actor/AI/Goal/EatBlockGoal.h"
#include "World/Actor/AI/Goal/EatCarriedItemGoal.h"
#include "World/Actor/AI/Goal/EatMobGoal.h"
#include "World/Actor/AI/Goal/EquipItemGoal.h"
#include "World/Actor/AI/Goal/ExploreOutskirtsGoal.h"
#include "World/Actor/AI/Goal/FertilizeFarmBlockGoal.h"
#include "World/Actor/AI/Goal/FindUnderwaterTreasureGoal.h"
#include "World/Actor/AI/Goal/GiveItemsGoal.h"
#include "World/Actor/AI/Goal/FindMountGoal.h"
#include "World/Actor/AI/Goal/FleeSunGoal.h"
#include "World/Actor/AI/Goal/FloatGoal.h"
#include "World/Actor/AI/Goal/FloatWanderGoal.h"
#include "World/Actor/AI/Goal/FollowCaravanGoal.h"
#include "World/Actor/AI/Goal/FollowMobGoal.h"
#include "World/Actor/AI/Goal/FollowOwnerGoal.h"
#include "World/Actor/AI/Goal/FollowParentGoal.h"
#include "World/Actor/AI/Goal/FollowTargetLeaderGoal.h"
#include "World/Actor/AI/Goal/GoHomeGoal.h"
#include "World/Actor/AI/Goal/GoalSelector.h"
#include "World/Actor/AI/Goal/GuardianAttackGoal.h"
#include "World/Actor/AI/Goal/HarvestFarmBlockGoal.h"
#include "World/Actor/AI/Goal/HideGoal.h"
#include "World/Actor/AI/Goal/DelayedAttackGoal.h"
#include "World/Actor/AI/Goal/DefendTrustedTargetGoal.h"
#include "World/Actor/AI/Goal/ChargeAttackGoal.h"
#include "World/Actor/AI/Goal/DrinkPotionGoal.h"
#include "World/Actor/AI/Goal/HoldGroundGoal.h"
#include "World/Actor/AI/Goal/KnockbackRoarGoal.h"
#include "World/Actor/AI/Goal/FireAtTargetGoal.h"
#include "World/Actor/AI/Goal/JumpAroundTargetGoal.h"
#include "World/Actor/AI/Goal/MoveAroundTargetGoal.h"
#include "World/Actor/AI/Goal/HurtByTargetGoal.h"
#include "World/Actor/AI/Goal/InspectBookshelfGoal.h"
#include "World/Actor/AI/Goal/JumpToBlockGoal.h"
#include "World/Actor/AI/Goal/LayEggGoal.h"
#include "World/Actor/AI/Goal/LeapAtTargetGoal.h"
#include "World/Actor/AI/Goal/LookAtEntityGoal.h"
#include "World/Actor/AI/Goal/LookAtPlayerGoal.h"
#include "World/Actor/AI/Goal/LookAtTradingPlayerGoal.h"
#include "World/Actor/AI/Goal/MakeLoveGoal.h"
#include "World/Actor/AI/Goal/MeleeAttackGoal.h"
#include "World/Actor/AI/Goal/MeleeBoxAttackGoal.h"
#include "World/Actor/AI/Goal/MingleGoal.h"
#include "World/Actor/AI/Goal/MountPathingGoal.h"
#include "World/Actor/AI/Goal/MoveIndoorsGoal.h"
#include "World/Actor/AI/Goal/MoveToBlockGoal.h"
#include "World/Actor/AI/Goal/MoveToRandomBlockGoal.h"
#include "World/Actor/AI/Goal/MoveToLandGoal.h"
#include "World/Actor/AI/Goal/MoveToLiquidGoal.h"
#include "World/Actor/AI/Goal/MoveToVillageGoal.h"
#include "World/Actor/AI/Goal/MoveThroughVillageGoal.h"
#include "World/Actor/AI/Goal/MoveToWaterGoal.h"
#include "World/Actor/AI/Goal/MoveTowardsDwellingRestrictionGoal.h"
#include "World/Actor/AI/Goal/MoveTowardsHomeRestrictionGoal.h"
#include "World/Actor/AI/Goal/MoveTowardsTargetGoal.h"
#include "World/Actor/AI/Goal/NapGoal.h"
#include "World/Actor/AI/Goal/NearestAttackableTargetGoal.h"
#include "World/Actor/AI/Goal/OcelotAttackGoal.h"
#include "World/Actor/AI/Goal/OcelotSitOnBlockGoal.h"
#include "World/Actor/AI/Goal/OfferFlowerGoal.h"
#include "World/Actor/AI/Goal/OwnerTargetGoal.h"
#include "World/Actor/AI/Goal/PanicGoal.h"
#include "World/Actor/AI/Goal/PetSleepWithOwnerGoal.h"
#include "World/Actor/AI/Goal/PickupItemsGoal.h"
#include "World/Actor/AI/Goal/PlayDeadGoal.h"
#include "World/Actor/AI/Goal/PlayGoal.h"
#include "World/Actor/AI/Goal/PlaceBlockGoal.h"
#include "World/Actor/AI/Goal/PlayerRideTamedGoal.h"
#include "World/Actor/AI/Goal/RaidGardenGoal.h"
#include "World/Actor/AI/Goal/RamAttackGoal.h"
#include "World/Actor/AI/Goal/RandomGroundPosition.h"
#include "World/Actor/AI/Goal/RandomHoverGoal.h"
#include "World/Actor/AI/Goal/RandomLookAroundAndSitGoal.h"
#include "World/Actor/AI/Goal/RandomLookAroundGoal.h"
#include "World/Actor/AI/Goal/RandomPoseGoal.h"
#include "World/Actor/AI/Goal/RandomStrollGoal.h"
#include "World/Actor/AI/Goal/RiseToLiquidLevelGoal.h"
#include "World/Actor/AI/Goal/RandomSwimGoal.h"
#include "World/Actor/AI/Goal/SearchAndDigGoal.h"
#include "World/Actor/AI/Goal/ScaredGoal.h"
#include "World/Actor/AI/Goal/RangedAttackGoal.h"
#include "World/Actor/AI/Goal/RollGoal.h"
#include "World/Actor/AI/Goal/ReceiveLoveGoal.h"
#include "World/Actor/AI/Goal/RunAroundLikeCrazyGoal.h"
#include "World/Actor/AI/Goal/SilverfishGoals.h"
#include "World/Actor/AI/Goal/ShareItemsGoal.h"
#include "World/Actor/AI/Goal/SitGoal.h"
#include "World/Actor/AI/Goal/SleepGoal.h"
#include "World/Actor/AI/Goal/SnackGoal.h"
#include "World/Actor/AI/Goal/StalkAndPounceGoal.h"
#include "World/Actor/AI/Goal/SneezeGoal.h"
#include "World/Actor/AI/Goal/SlimeGoals.h"
#include "World/Actor/AI/Goal/SquidGoals.h"
#include "World/Actor/AI/Goal/StompAttackGoal.h"
#include "World/Actor/AI/Goal/StompTurtleEggGoal.h"
#include "World/Actor/AI/Goal/SendEventGoal.h"
#include "World/Actor/AI/Goal/SummonEntityGoal.h"
#include "World/Actor/AI/Goal/SwellGoal.h"
#include "World/Actor/AI/Goal/SwimIdleGoal.h"
#include "World/Actor/AI/Goal/SwimUpForBreathGoal.h"
#include "World/Actor/AI/Goal/SwimWithEntityGoal.h"
#include "World/Actor/AI/Goal/SwoopAttackGoal.h"
#include "World/Actor/AI/Goal/TakeBlockGoal.h"
#include "World/Actor/AI/Goal/TakeFlowerGoal.h"
#include "World/Actor/AI/Goal/TargetWhenPushedGoal.h"
#include "World/Actor/AI/Goal/TemptGoal.h"
#include "World/Actor/AI/Goal/TeleportToOwnerGoal.h"
#include "World/Actor/AI/Goal/TimerFlagGoal.h"
#include "World/Actor/AI/Goal/TradeInterestGoal.h"
#include "World/Actor/AI/Goal/UseKineticWeaponGoal.h"
#include "World/Actor/AI/Goal/TradeWithPlayerGoal.h"
#include "World/Actor/AI/Goal/WardenGoals.h"
#include "World/Actor/AI/Goal/WitherGoals.h"
#include "World/Actor/AI/Goal/WorkComposterGoal.h"
#include "World/Actor/AI/Goal/WorkGoal.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/Passive/VillagerV2Actor.h"
#include "World/Level/Storage/BlockStateUpgrades.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {
    const char *const BEHAVIOR_PREFIX = "minecraft:behavior.";
    // the goal's own starting reach
    const float TRADE_DEFAULT_MAX_DISTANCE = 8.0f;


    const float STROLL_DEFAULT_RANGE = 10.0f;
    const int32_t STROLL_DEFAULT_INTERVAL = 120;

    const float LOOK_DEFAULT_DISTANCE = 8.0f;
    const float LOOK_DEFAULT_PROBABILITY = 0.02f;
    const int32_t LOOK_PROBABILITY_SCALE = 1000;
    const int32_t LOOK_DURATION = 60;
    const char *const IS_TARGET_FILTER = "{\"test\":\"is_target\",\"subject\":\"other\"}";
    // what the game adds to a follow_target_captain it loads as follow_target_leader
    const char *const CAPTAIN_LEADER_FILTER =
            "{\"test\":\"has_component\",\"subject\":\"other\",\"value\":\"minecraft:is_illager_captain\"}";
    const int32_t CAPTAIN_SEARCH_COOLDOWN_TICKS = 1;
    const int32_t LEADER_DEFAULT_SEARCH_COOLDOWN_TICKS = 20;
    const float HOLD_GROUND_DEFAULT_MIN_RADIUS = 10.0f;
    const int32_t RANDOM_BLOCK_DEFAULT_DISTANCE = 16;

    const int32_t TICKS_PER_SECOND = 20;
    const float MELEE_DEFAULT_REACH_MULTIPLIER = 2.0f;
    // the melee box attack definition defaults
    const float MELEE_BOX_DEFAULT_HORIZONTAL_REACH = 0.8f;
    const float MELEE_BOX_DEFAULT_FOV = 90.0f;

    const float TEMPT_DEFAULT_RANGE = 10.0f;
    const float TEMPT_DEFAULT_STOP_DISTANCE = 2.5f;
    const float FOLLOW_MOB_DEFAULT_RANGE = 0.0f;
    const float FOLLOW_MOB_DEFAULT_STOP_DISTANCE = 2.0f;
    const float AVOID_DEFAULT_DISTANCE = 3.0f;
    const float AVOID_DEFAULT_SPRINT_DISTANCE = 7.0f;
    const float EAT_DEFAULT_SECONDS = 1.8f;
    const float FOLLOW_OWNER_START = 10.0f;
    const float FOLLOW_OWNER_STOP = 2.0f;

    const float WORK_DEFAULT_SPEED = 0.5f;
    const float OCELOT_WALK_SPEED = 0.8f;
    const float OCELOT_SNEAK_SPEED = 0.6f;
    const float OCELOT_SPRINT_SPEED = 1.33f;
    // the definition gives no search fields: eight blocks around, one layer up and down
    const int32_t OCELOT_SIT_SEARCH_RANGE = 8;
    const int32_t OCELOT_SIT_SEARCH_HEIGHT = 1;
    const float OCELOT_SIT_GOAL_RADIUS = 1.0f;
    const float SLEEP_DEFAULT_Y_OFFSET = 1.0f;
    const float PET_SLEEP_DEFAULT_SEARCH_HEIGHT = 1.0f;
    const float PET_SLEEP_DEFAULT_GOAL_RADIUS = 0.5f;

    const char *const HOME_COMPONENT = "minecraft:home";
    const float MOVE_TO_BLOCK_DEFAULT_INTERVAL = 20.0f;
    const float MOVE_TO_BLOCK_DEFAULT_HEIGHT = 1.0f;
    const float MOVE_TO_BLOCK_DEFAULT_RADIUS = 0.5f;
    const float GO_HOME_DEFAULT_INTERVAL = 120.0f;
    const float GO_HOME_DEFAULT_RADIUS = 0.5f;
    const float HOVER_DEFAULT_XZ_DISTANCE = 10.0f;
    const float HOVER_DEFAULT_Y_DISTANCE = 7.0f;
    const float HOVER_DEFAULT_INTERVAL = 120.0f;
    const char *const TIMER_FLAG_PREFIX = "timer_flag_";
    const ActorFlag TIMER_FLAGS[] = {ActorFlag::TimerFlag1, ActorFlag::TimerFlag2, ActorFlag::TimerFlag3};
    const float TIMER_FLAG_DEFAULT_DURATION = 2.0f;
    const float TIMER_FLAG_DEFAULT_COOLDOWN = 10.0f;
    const float SOUND_DEFAULT_INTERVAL = 3.0f;
    const float PICKUP_DEFAULT_GOAL_RADIUS = 0.5f;
    const float LOOK_ENTITY_DEFAULT_MIN_TIME = 2.0f;
    const float LOOK_ENTITY_DEFAULT_MAX_TIME = 4.0f;
    const float LOOK_ENTITY_FULL_ANGLE = 360.0f;
    const float SWIM_DEFAULT_XZ = 10.0f;
    const float SWIM_DEFAULT_Y = 7.0f;
    const float SWIM_WANDER_DEFAULT_CHANCE = 0.00833f;
    const float SWIM_WANDER_DEFAULT_LOOK_AHEAD = 5.0f;
    const int32_t SWIM_WANDER_VERTICAL_RANGE = 2;
    const float SWIM_IDLE_DEFAULT_TIME = 5.0f;
    const float SWIM_IDLE_DEFAULT_RATE = 0.1f;
    const float CIRCLE_DEFAULT_GOAL_RADIUS = 0.5f;
    const float CIRCLE_DEFAULT_MIN_RADIUS = 5.0f;
    const float CIRCLE_DEFAULT_MAX_RADIUS = 15.0f;
    const float CIRCLE_DEFAULT_RADIUS_CHANGE = 1.0f;
    const float CIRCLE_DEFAULT_RADIUS_CHANCE = 0.004f;
    const float CIRCLE_DEFAULT_HEIGHT_CHANCE = 0.002857f;
    const float CIRCLE_DEFAULT_ANGLE_CHANGE = 15.0f;
    const float SWOOP_DEFAULT_DAMAGE_REACH = 0.2f;
    const float SWOOP_DEFAULT_MIN_DELAY = 10.0f;
    const float SWOOP_DEFAULT_MAX_DELAY = 20.0f;
    const int32_t JUMP_DEFAULT_SEARCH_WIDTH = 8;
    const int32_t JUMP_DEFAULT_SEARCH_HEIGHT = 10;
    const float JUMP_DEFAULT_MINIMUM_DISTANCE = 2.0f;
    const float JUMP_DEFAULT_MAX_VELOCITY = 1.5f;
    const float JUMP_DEFAULT_SCALE_FACTOR = 0.7f;
    const float JUMP_DEFAULT_MIN_COOLDOWN = 10.0f;
    const float JUMP_DEFAULT_MAX_COOLDOWN = 20.0f;
    const float BEG_DEFAULT_MIN_LOOK_TICKS = 2.0f;
    const float BEG_DEFAULT_MAX_LOOK_TICKS = 4.0f;
    const float CARAVAN_DEFAULT_ENTITY_COUNT = 1.0f;
    const float TAKE_DEFAULT_CHANCE = 0.05f;
    const float TAKE_DEFAULT_MIN_XZ = -1.0f;
    const float TAKE_DEFAULT_MAX_XZ = 1.0f;
    const float TAKE_DEFAULT_MIN_Y = 0.0f;
    const float TAKE_DEFAULT_MAX_Y = 2.0f;
    // the comprehensive goal definition defaults
    const float MOVE_TO_VILLAGE_DEFAULT_RADIUS = 0.5f;
    // the celebrate definition defaults, sound 286
    const char *const CELEBRATE_DEFAULT_SOUND = "celebrate";
    const float CELEBRATE_DEFAULT_SOUND_MIN = 2.0f;
    const float CELEBRATE_DEFAULT_SOUND_MAX = 7.0f;
    const float CELEBRATE_DEFAULT_JUMP_MIN = 1.0f;
    const float CELEBRATE_DEFAULT_JUMP_MAX = 3.5f;
    const float CELEBRATE_DEFAULT_DURATION = 30.0f;
    const float DEFEND_VILLAGE_DEFAULT_CHANCE = 0.05f;
    // the offer flower definition defaults
    const float OFFER_FLOWER_DEFAULT_CHANCE = 0.000125f;
    const float OFFER_FLOWER_DEFAULT_SECONDS = 20.0f;
    const Vector3f OFFER_FLOWER_DEFAULT_AREA(6.0f, 2.0f, 6.0f);
    const float TAKE_FLOWER_DEFAULT_SPEED = 0.5f;
    const float TAKE_FLOWER_DEFAULT_MIN_WAIT = 4.0f;
    const float TAKE_FLOWER_DEFAULT_MAX_WAIT = 20.0f;
    const float TAKE_FLOWER_DEFAULT_ROTATION = 30.0f;
    const float TAKE_FLOWER_DEFAULT_DISTANCE = 2.0f;
    const float STOMP_DEFAULT_RANGE_MULTIPLIER = 2.0f;
    const float STOMP_DEFAULT_NO_DAMAGE_MULTIPLIER = 2.0f;
    // the hide, mingle, play and explore_outskirts definition defaults
    const float HIDE_DEFAULT_DURATION = 1.0f;
    const float MINGLE_DEFAULT_DURATION = 1.0f;
    const float MINGLE_DEFAULT_DISTANCE = 2.0f;
    const float PLAY_DEFAULT_FOLLOW_DISTANCE = 2.0f;
    const Vector3f PLAY_DEFAULT_SEARCH_AREA(6.0f, 3.0f, 6.0f);
    const float PLAY_DEFAULT_SECONDS = 50.0f;
    const float PLAY_DEFAULT_RANGE = 16.0f;
    const float PLAY_DEFAULT_HEIGHT = 3.0f;
    const float EXPLORE_DEFAULT_DISTANCE = 5.0f;
    const float EXPLORE_DEFAULT_MIN_DISTANCE = 2.2f;
    const float EXPLORE_DEFAULT_WAIT_SECONDS = 3.0f;
    const float CELEBRATE_SURVIVE_DEFAULT_MIN = 10.0f;
    const float CELEBRATE_SURVIVE_DEFAULT_MAX = 20.0f;

    float numberOf(const json::Value &component, const char *key, float fallback) {
        const json::Value *value = component.get(key);
        return value == nullptr ? fallback : (float) value->number(fallback);
    }

    // the share_items definition defaults
    const int32_t SHARE_DEFAULT_MAX_DISTANCE = 1;
    // the harvest_farm_block definition defaults
    const float HARVEST_DEFAULT_SPEED = 0.5f;
    const float HARVEST_DEFAULT_RANGE = 16.0f;
    const float HARVEST_DEFAULT_HEIGHT = 1.0f;
    const float HARVEST_DEFAULT_GOAL_RADIUS = 1.5f;
    const float HARVEST_DEFAULT_SEARCH_SECONDS = 1.0f;
    const float HARVEST_DEFAULT_COOLDOWN_SECONDS = 8.0f;
    const float HARVEST_DEFAULT_TASK_SECONDS = 0.5f;
    // the fertilize_farm_block definition defaults
    const float FERTILIZE_DEFAULT_SPEED = 0.5f;
    const float FERTILIZE_DEFAULT_RANGE = 1.0f;
    const float FERTILIZE_DEFAULT_HEIGHT = 1.0f;
    const float FERTILIZE_DEFAULT_COUNT = 9.0f;
    const float FERTILIZE_DEFAULT_GOAL_RADIUS = 1.5f;
    const float FERTILIZE_DEFAULT_USES = 1.0f;
    const float FERTILIZE_DEFAULT_COOLDOWN_SECONDS = 8.0f;
    // the wait after a stuck walk, which no field of the definition sets
    const int32_t FERTILIZE_GIVE_UP_TICKS = 160;
    // the inspect_bookshelf definition defaults
    const float BOOKSHELF_DEFAULT_GOAL_RADIUS = 0.5f;
    const float LIQUID_DEFAULT_GOAL_RADIUS = 0.5f;
    const float BOOKSHELF_DEFAULT_COUNT = 10.0f;
    const float BOOKSHELF_DEFAULT_HEIGHT = 1.0f;
    const int32_t BOOKSHELF_GIVE_UP_TICKS = 160;
    // the move_to_land definition defaults
    const float LAND_DEFAULT_HEIGHT = 1.0f;
    const float LAND_DEFAULT_COUNT = 10.0f;
    const float LAND_DEFAULT_GOAL_RADIUS = 0.5f;
    // the definition's 8 s wait after a stuck walk
    const int32_t LAND_GIVE_UP_TICKS = 160;
    // the trade_interest definition defaults
    const float TRADE_INTEREST_DEFAULT_SECONDS = 45.0f;
    const float TRADE_INTEREST_DEFAULT_REMOVE_SECONDS = 1.0f;
    const float TRADE_INTEREST_DEFAULT_SWITCH_SECONDS = 2.0f;
    const float TRADE_INTEREST_DEFAULT_COOLDOWN_SECONDS = 2.0f;
    // the work_composter definition defaults
    const float COMPOSTER_DEFAULT_USE_MIN = 100.0f;
    const float COMPOSTER_DEFAULT_USE_MAX = 200.0f;
    const float COMPOSTER_DEFAULT_INTERACTIONS = 1.0f;
    const float COMPOSTER_DEFAULT_ITEMS_PER_USE = 20.0f;
    const float COMPOSTER_DEFAULT_MIN_ITEMS = 10.0f;

    const float PUSHED_DEFAULT_PERCENT = 5.0f;

    // vanilla 26.60 nearest_attackable_target defaults: must_see false, forget after 3 s
    const int32_t TARGET_SCAN_INTERVAL = 10;
    const float TARGET_FORGET_DEFAULT_SECONDS = 3.0f;

    std::vector<NearestAttackableTargetGoal::Entry> targetEntries(const json::Value &component) {
        std::vector<NearestAttackableTargetGoal::Entry> entries;
        const json::Value *types = component.get("entity_types");
        if (types == nullptr)
            return entries;

        const auto add = [&entries](const json::Value &type) {
            NearestAttackableTargetGoal::Entry entry;
            if (const json::Value *filters = type.get("filters"))
                entry.mFilters = std::shared_ptr<json::Value>(filters->clone());
            entry.mMaxDistance = numberOf(type, "max_dist", 0.0f);
            if (const json::Value *mustSee = type.get("must_see"))
                entry.mMustSee = mustSee->boolean(false) ? 1 : 0;
            entries.push_back(std::move(entry));
        };

        if (types->isArray()) {
            for (const std::unique_ptr<json::Value> &type: types->mArray)
                add(*type);
        } else {
            add(*types);
        }
        return entries;
    }

    std::vector<CompiledEntityFilter> targetFilters(const json::Value &component) {
        std::vector<CompiledEntityFilter> filters;
        for (NearestAttackableTargetGoal::Entry &entry: targetEntries(component))
            filters.push_back(std::move(entry.mFilters));
        return filters;
    }

    std::shared_ptr<json::Value> firstFilters(const json::Value &component) {
        const json::Value *types = component.get("entity_types");
        if (types == nullptr)
            return nullptr;

        const json::Value *first = types->isArray() ? (types->mArray.empty() ? nullptr : types->mArray[0].get())
                                                    : types;
        const json::Value *filters = first == nullptr ? nullptr : first->get("filters");
        return filters == nullptr ? nullptr : std::shared_ptr<json::Value>(filters->clone());
    }

    NearestAttackableTargetGoal::Sight targetSight(const json::Value &component) {
        NearestAttackableTargetGoal::Sight sight;
        const json::Value *mustSee = component.get("must_see");
        sight.mMustSee = mustSee != nullptr && mustSee->boolean(false);
        // the game truncates seconds * 20 to whole ticks
        sight.mForgetTicks = (int32_t) (numberOf(component, "must_see_forget_duration", TARGET_FORGET_DEFAULT_SECONDS)
                                        * TICKS_PER_SECOND);
        const json::Value *reselect = component.get("reselect_targets");
        sight.mReselect = reselect != nullptr && reselect->boolean(false);
        sight.mSneakMultiplier = numberOf(component, "target_sneak_visibility_multiplier", sight.mSneakMultiplier);
        sight.mInvisibleMultiplier =
                numberOf(component, "target_invisible_visibility_multiplier", sight.mInvisibleMultiplier);
        return sight;
    }

    float targetRange(const MobActor &mob, const json::Value &component) {
        const float radius = numberOf(component, "within_radius", 0.0f);
        if (radius > 0.0f)
            return radius;

        return mob.getFollowRange();
    }

    float rangeValue(const json::Value &component, const char *key, const char *field, float fallback) {
        const json::Value *range = component.get(key);
        if (range == nullptr)
            return fallback;
        if (range->isObject())
            return numberOf(*range, field, fallback);
        if (range->isArray()) {
            if (range->mArray.empty())
                return fallback;
            const bool minimum = std::string(field) == "min";
            return (float) (minimum ? range->mArray.front() : range->mArray.back())->number(fallback);
        }
        return (float) range->number(fallback);
    }

    NearestAttackableTargetGoal::Search targetSearch(const json::Value &component) {
        NearestAttackableTargetGoal::Search search;
        search.mScanInterval = (int32_t) numberOf(component, "scan_interval", (float) TARGET_SCAN_INTERVAL);
        // in seconds; the game only reads the upper bound
        search.mAttackInterval = (int32_t) (rangeValue(component, "attack_interval", "max", 0.0f) * TICKS_PER_SECOND);
        search.mProbability = numberOf(component, "target_acquisition_probability", search.mProbability);
        return search;
    }

    int32_t secondsToTicks(float seconds) {
        return std::max(1, (int32_t) std::lround(seconds * TICKS_PER_SECOND));
    }

    std::vector<AvoidMobTypeGoal::Entry> avoidEntries(const json::Value &component) {
        std::vector<AvoidMobTypeGoal::Entry> entries;
        const json::Value *types = component.get("entity_types");
        if (types == nullptr)
            return entries;

        for (const std::unique_ptr<json::Value> &type: types->mArray) {
            AvoidMobTypeGoal::Entry entry;
            if (const json::Value *filters = type->get("filters"))
                entry.mFilters = std::shared_ptr<json::Value>(filters->clone());
            entry.mMaxDistance = numberOf(*type, "max_dist", AVOID_DEFAULT_DISTANCE);
            entry.mWalkSpeed = numberOf(*type, "walk_speed_multiplier", 1.0f);
            entry.mSprintSpeed = numberOf(*type, "sprint_speed_multiplier", 1.0f);
            entry.mSprintDistance = numberOf(*type, "sprint_distance", AVOID_DEFAULT_SPRINT_DISTANCE);
            const json::Value *outnumbered = type->get("check_if_outnumbered");
            entry.mCheckIfOutnumbered = outnumbered != nullptr && outnumbered->boolean(false);
            entries.push_back(std::move(entry));
        }
        return entries;
    }

    std::vector<std::pair<std::string, std::string>> eatPairs(const json::Value &component) {
        std::vector<std::pair<std::string, std::string>> pairs;
        const json::Value *list = component.get("eat_and_replace_block_pairs");
        if (list == nullptr)
            return pairs;

        for (const std::unique_ptr<json::Value> &pair: list->mArray) {
            const json::Value *eat = pair->get("eat_block");
            const json::Value *replace = pair->get("replace_block");
            if (eat != nullptr && replace != nullptr)
                pairs.emplace_back(BlockStateUpgrades::currentName(eat->string()),
                                   BlockStateUpgrades::currentName(replace->string()));
        }
        return pairs;
    }

    std::string chanceText(const json::Value &component) {
        const json::Value *chance = component.get("success_chance");
        if (chance == nullptr)
            return "0";
        return chance->isString() ? chance->mString : std::to_string(chance->number(0.0));
    }

    std::string eventName(const json::Value *trigger) {
        if (trigger == nullptr)
            return std::string();
        if (trigger->isString())
            return trigger->mString;
        const json::Value *event = trigger->get("event");
        return event == nullptr ? std::string() : event->string();
    }

    bool isFlagSet(const json::Value &component, const char *key) {
        const json::Value *value = component.get(key);
        return value != nullptr && value->boolean(false);
    }

    // seconds truncate to ticks and an unset interval reads as 0
    int32_t truncatedTicks(float seconds) {
        return std::max(0, (int32_t) (seconds * TICKS_PER_SECOND));
    }

    bool hasNavigation(const MobActor &mob) {
        const std::string prefix = "minecraft:navigation.";
        for (const auto &entry: mob.getComponents()) {
            if (entry.first.compare(0, prefix.size(), prefix) == 0)
                return true;
        }
        return false;
    }

    RangedAttackGoal::Settings rangedSettings(const MobActor &mob, const json::Value &component, float speed) {
        RangedAttackGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mHasNavigation = hasNavigation(mob);

        if (component.get("attack_range") != nullptr) {
            settings.mAttackRadiusMin = rangeValue(component, "attack_range", "min", 0.0f);
            settings.mAttackRadius = rangeValue(component, "attack_range", "max", 0.0f);
        } else {
            settings.mAttackRadiusMin = numberOf(component, "attack_radius_min", 0.0f);
            settings.mAttackRadius = numberOf(component, "attack_radius", 0.0f);
        }

        const bool split = component.get("attack_interval_min") != nullptr
                           || component.get("attack_interval_max") != nullptr;
        const float minimum = split ? numberOf(component, "attack_interval_min", 0.0f)
                                    : rangeValue(component, "attack_interval", "min", 0.0f);
        const float maximum = split ? numberOf(component, "attack_interval_max", minimum)
                                    : rangeValue(component, "attack_interval", "max", minimum);
        settings.mIntervalMinTicks = truncatedTicks(minimum);
        settings.mIntervalMaxTicks = std::max(settings.mIntervalMinTicks, truncatedTicks(maximum));

        settings.mBurstShots = (int32_t) numberOf(component, "burst_shots", (float) settings.mBurstShots);
        settings.mBurstIntervalTicks = truncatedTicks(numberOf(component, "burst_interval", 0.0f));
        settings.mTargetInSightTicks = truncatedTicks(numberOf(component, "target_in_sight_time", 1.0f));
        settings.mChargeChargedTriggerTicks = truncatedTicks(numberOf(component, "charge_charged_trigger", 0.0f));
        settings.mChargeShootTriggerTicks = truncatedTicks(numberOf(component, "charge_shoot_trigger", 0.0f));
        settings.mRangedFov = numberOf(component, "ranged_fov", settings.mRangedFov);
        settings.mSwing = isFlagSet(component, "swing");
        settings.mSetPersistent = isFlagSet(component, "set_persistent");
        const json::Value *mode = component.get("in_range_movement_mode");
        settings.mFollowTarget = mode != nullptr && mode->string() == "follow_target";
        return settings;
    }

    int32_t timerFlagIndex(const std::string &behavior) {
        const std::string prefix = TIMER_FLAG_PREFIX;
        if (behavior.size() != prefix.size() + 1 || behavior.compare(0, prefix.size(), prefix) != 0)
            return -1;

        const int32_t index = behavior.back() - '1';
        return index >= 0 && index < (int32_t) (sizeof(TIMER_FLAGS) / sizeof(TIMER_FLAGS[0])) ? index : -1;
    }

    int32_t rangeTicks(const json::Value &component, const char *key, const char *field, float fallback) {
        return std::max(0, (int32_t) std::lround(rangeValue(component, key, field, fallback) * TICKS_PER_SECOND));
    }

    std::shared_ptr<json::Value> triggerOf(const json::Value &component, const char *key) {
        const json::Value *trigger = component.get(key);
        return trigger == nullptr ? nullptr : std::shared_ptr<json::Value>(trigger->clone());
    }

    uint8_t controlFlagsOf(const json::Value &component) {
        const json::Value *flags = component.get("control_flags");
        if (flags == nullptr || !flags->isArray())
            return 0;

        uint8_t result = 0;
        for (const std::unique_ptr<json::Value> &flag: flags->mArray) {
            const std::string name = flag->string();
            if (name == "move")
                result |= (uint8_t) GoalControlFlag::Move;
            else if (name == "look")
                result |= (uint8_t) GoalControlFlag::Look;
            else if (name == "jump")
                result |= (uint8_t) GoalControlFlag::Jump;
        }
        return result;
    }

    float followRange(const MobActor &mob) {
        return mob.getFollowRange();
    }

    int32_t meleeCoolDown(const json::Value &component) {
        return (int32_t) std::lround(numberOf(component, "cooldown_time", 1.0f) * TICKS_PER_SECOND);
    }

    MeleeAttackGoal::Options meleeOptions(const json::Value &component) {
        MeleeAttackGoal::Options options;
        options.mReachMultiplier = numberOf(component, "reach_multiplier", MELEE_DEFAULT_REACH_MULTIPLIER);
        options.mFieldOfView = numberOf(component, "melee_fov", MELEE_BOX_DEFAULT_FOV);
        options.mAttackOnce = isFlagSet(component, "attack_once");
        options.mRandomStopInterval = (int32_t) numberOf(component, "random_stop_interval", 0.0f);
        options.mSpreadsFire = isFlagSet(component, "can_spread_on_fire");
        options.mOnAttack = triggerOf(component, "on_attack");
        options.mOnKill = triggerOf(component, "on_kill");
        return options;
    }

    template <typename Attack>
    std::unique_ptr<Goal> withMeleeOptions(std::unique_ptr<Attack> goal, const json::Value &component) {
        goal->setOptions(meleeOptions(component));
        return goal;
    }

    std::shared_ptr<json::Value> cloneOf(const json::Value *value) {
        return value == nullptr ? nullptr : std::shared_ptr<json::Value>(value->clone());
    }

    std::string blockName(const std::string &name) {
        const std::string itemPrefix = "minecraft:item.";
        if (name.rfind(itemPrefix, 0) == 0)
            return BlockStateUpgrades::currentName("minecraft:" + name.substr(itemPrefix.size()));
        return BlockStateUpgrades::currentName(name);
    }

    std::unordered_set<std::string> blockNames(const json::Value *list) {
        std::unordered_set<std::string> names;
        if (list == nullptr)
            return names;

        if (list->isString()) {
            names.insert(blockName(list->mString));
            return names;
        }

        for (const std::unique_ptr<json::Value> &entry: list->mArray) {
            const json::Value *name = entry->isObject() ? entry->get("name") : entry.get();
            if (name != nullptr && name->isString())
                names.insert(blockName(name->mString));
        }
        return names;
    }

    std::string stringOf(const json::Value &component, const char *key) {
        const json::Value *value = component.get(key);
        return value == nullptr ? std::string() : value->string();
    }

    int32_t soundIntervalTicks(const json::Value &component, bool minimum) {
        const json::Value *interval = component.get("sound_interval");
        if (interval == nullptr || !interval->isObject())
            return secondsToTicks(SOUND_DEFAULT_INTERVAL);

        const float low = numberOf(*interval, "range_min", numberOf(*interval, "min", SOUND_DEFAULT_INTERVAL));
        const float high = numberOf(*interval, "range_max", numberOf(*interval, "max", low));
        return secondsToTicks(minimum ? low : high);
    }

    Vector3f vectorOf(const json::Value &component, const char *key) {
        const json::Value *value = component.get(key);
        if (value == nullptr || !value->isArray() || value->mArray.size() < 3)
            return Vector3f(0.0f, 0.0f, 0.0f);

        return Vector3f((float) value->mArray[0]->number(0.0), (float) value->mArray[1]->number(0.0),
                        (float) value->mArray[2]->number(0.0));
    }

    float homeRadius(const MobActor &mob) {
        const json::Value *home = mob.getComponent(HOME_COMPONENT);
        return home == nullptr ? 0.0f : numberOf(*home, "restriction_radius", 0.0f);
    }

    float randomMovementRadius(const MobActor &mob) {
        const json::Value *home = mob.getComponent(HOME_COMPONENT);
        const json::Value *type = home == nullptr ? nullptr : home->get("restriction_type");
        if (type == nullptr || type->string() == "none")
            return 0.0f;
        return homeRadius(mob);
    }

    RandomHoverGoal::Settings hoverSettings(const MobActor &mob, const json::Value &component, float speed) {
        RandomHoverGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mHorizontalRange = (int32_t) numberOf(component, "xz_dist", HOVER_DEFAULT_XZ_DISTANCE);
        settings.mVerticalRange = (int32_t) numberOf(component, "y_dist", HOVER_DEFAULT_Y_DISTANCE);
        settings.mVerticalOffset = (int32_t) numberOf(component, "y_offset", 0.0f);
        settings.mInterval = (int32_t) numberOf(component, "interval", HOVER_DEFAULT_INTERVAL);
        settings.mHomeRadius = randomMovementRadius(mob);

        const json::Value *height = component.get("hover_height");
        if (height != nullptr && height->isArray() && height->mArray.size() >= 2) {
            settings.mMinHoverHeight = height->mArray[0]->integer(0);
            settings.mMaxHoverHeight = height->mArray[1]->integer(0);
        }
        return settings;
    }

    FloatWanderGoal::Settings floatWanderSettings(const MobActor &mob, const json::Value &component) {
        FloatWanderGoal::Settings settings;
        settings.mHorizontalRange = numberOf(component, "xz_dist", settings.mHorizontalRange);
        settings.mVerticalRange = numberOf(component, "y_dist", settings.mVerticalRange);
        settings.mVerticalOffset = numberOf(component, "y_offset", settings.mVerticalOffset);
        settings.mHomeRadius = isFlagSet(component, "use_home_position_restriction") ? randomMovementRadius(mob) : 0.0f;
        settings.mSurfaceHorizontalRange = (int32_t) numberOf(component, "surface_xz_dist", 0.0f);
        settings.mSurfaceVerticalRange = (int32_t) numberOf(component, "surface_y_dist", 0.0f);
        settings.mRandomReselect = isFlagSet(component, "random_reselect");
        settings.mMustReach = isFlagSet(component, "must_reach");
        settings.mAroundSurface = isFlagSet(component, "navigate_around_surface");
        settings.mThroughLiquids = isFlagSet(component, "allow_navigating_through_liquids");
        const json::Value *hasMoveControl = component.get("float_wander_has_move_control");
        settings.mHasMoveControl = hasMoveControl == nullptr || hasMoveControl->boolean(true);

        const json::Value *duration = component.get("float_duration");
        if (duration != nullptr && duration->isArray() && duration->mArray.size() >= 2) {
            settings.mMinDuration = (float) duration->mArray[0]->number(0.0);
            settings.mMaxDuration = (float) duration->mArray[1]->number(0.0);
        }
        return settings;
    }

    // the game drops the fraction of a tick: seconds * 20, truncated
    int32_t secondsAsTicks(const json::Value &component, const char *key, float fallback) {
        return (int32_t) (numberOf(component, key, fallback) * TICKS_PER_SECOND);
    }

    WorkGoal::Settings workSettings(const json::Value &component) {
        WorkGoal::Settings settings;
        settings.mSpeed = numberOf(component, "speed_multiplier", WORK_DEFAULT_SPEED);
        settings.mActiveTicks = (int32_t) numberOf(component, "active_time", 0.0f);
        settings.mCanWorkInRain = isFlagSet(component, "can_work_in_rain");
        settings.mRainToleranceTicks = (int32_t) numberOf(component, "work_in_rain_tolerance", -1.0f);
        settings.mCooldownTicks = (int32_t) numberOf(component, "goal_cooldown", 0.0f);
        settings.mSoundDelayMin = (int32_t) numberOf(component, "sound_delay_min", 0.0f);
        settings.mSoundDelayMax = (int32_t) numberOf(component, "sound_delay_max", 0.0f);
        settings.mOnArrival = cloneOf(component.get("on_arrival"));
        return settings;
    }

    MoveToBlockGoal::Settings moveToBlockSettings(const json::Value &component, float speed) {
        MoveToBlockGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mTickInterval = (int32_t) numberOf(component, "tick_interval", MOVE_TO_BLOCK_DEFAULT_INTERVAL);
        settings.mStartChance = numberOf(component, "start_chance", 1.0f);
        settings.mSearchRange = (int32_t) numberOf(component, "search_range", 0.0f);
        settings.mSearchHeight = (int32_t) numberOf(component, "search_height", MOVE_TO_BLOCK_DEFAULT_HEIGHT);
        settings.mGoalRadius = numberOf(component, "goal_radius", MOVE_TO_BLOCK_DEFAULT_RADIUS);
        settings.mStayTicks = (int32_t) std::lround(numberOf(component, "stay_duration", 0.0f) * TICKS_PER_SECOND);
        const json::Value *selection = component.get("target_selection_method");
        settings.mRandomTarget = selection != nullptr && selection->string() == "random";
        settings.mTargetOffset = vectorOf(component, "target_offset");
        settings.mTargetBlocks = blockNames(component.get("target_blocks"));
        settings.mTargetFilters = cloneOf(component.get("target_block_filters"));
        settings.mOnReach = cloneOf(component.get("on_reach"));
        settings.mOnStayCompleted = cloneOf(component.get("on_stay_completed"));
        return settings;
    }

    // seconds truncated to ticks, as the summon_entity definition stores them
    int32_t summonTicks(const json::Value &component, const char *key, float fallback) {
        return (int32_t) (numberOf(component, key, fallback) * TICKS_PER_SECOND);
    }

    // "#AARRGGBB", or "#RRGGBB" opaque; anything else keeps the game's white
    int32_t particleColorOf(const json::Value &choice) {
        const std::string text = stringOf(choice, "particle_color");
        const size_t digits = text.size() - 1;
        if (text.empty() || text[0] != '#' || (digits != 6 && digits != 8)
            || text.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos)
            return -1;
        uint32_t value = (uint32_t) std::stoul(text.substr(1), nullptr, 16);
        if (digits == 6)
            value |= 0xFF000000u;
        return (int32_t) value;
    }

    SummonEntityGoal::Spawn summonSpawnOf(const json::Value &entry) {
        SummonEntityGoal::Spawn spawn;
        spawn.mShape = stringOf(entry, "shape") == "circle" ? SummonEntityGoal::Shape::Circle
                                                            : SummonEntityGoal::Shape::Line;
        spawn.mAroundTarget = stringOf(entry, "target") == "target";
        spawn.mSize = numberOf(entry, "size", spawn.mSize);
        spawn.mBaseDelay = summonTicks(entry, "base_delay", 0.0f);
        spawn.mDelayPerSummon = summonTicks(entry, "delay_per_summon", 0.0f);
        spawn.mCount = (int32_t) numberOf(entry, "num_entities_spawned", (float) spawn.mCount);
        spawn.mLifespan = summonTicks(entry, "entity_lifespan", -1.0f);
        spawn.mSummonCap = (int32_t) numberOf(entry, "summon_cap", 0.0f);
        spawn.mSummonCapRadius = numberOf(entry, "summon_cap_radius", 0.0f);
        spawn.mEntityType = stringOf(entry, "entity_type");
        spawn.mSoundEvent = stringOf(entry, "sound_event");
        spawn.mSummonEvent = stringOf(entry, "summon_event");
        return spawn;
    }

    SummonEntityGoal::Choice summonChoiceOf(const json::Value &entry) {
        SummonEntityGoal::Choice choice;
        choice.mMinRange = numberOf(entry, "min_activation_range", choice.mMinRange);
        choice.mMaxRange = numberOf(entry, "max_activation_range", choice.mMaxRange);
        choice.mCooldown = summonTicks(entry, "cooldown_time", 0.0f);
        choice.mWeight = numberOf(entry, "weight", choice.mWeight);
        const json::Value *casting = entry.get("do_casting");
        choice.mDoCasting = casting == nullptr || casting->boolean(true);
        choice.mParticleColor = particleColorOf(entry);
        choice.mFilters = cloneOf(entry.get("filters"));
        choice.mStartSoundEvent = stringOf(entry, "start_sound_event");
        // no cast_duration: the whole sequence's delays
        float sequenceTicks = 0.0f;
        const json::Value *sequence = entry.get("sequence");
        if (sequence != nullptr && sequence->isArray()) {
            for (const std::unique_ptr<json::Value> &step: sequence->mArray) {
                choice.mSequence.push_back(summonSpawnOf(*step));
                const SummonEntityGoal::Spawn &spawn = choice.mSequence.back();
                sequenceTicks += (float) spawn.mBaseDelay;
                if (spawn.mCount >= 2)
                    sequenceTicks += (float) ((spawn.mCount - 1) * spawn.mDelayPerSummon);
            }
        }
        choice.mCastDuration = summonTicks(entry, "cast_duration", sequenceTicks / TICKS_PER_SECOND);
        return choice;
    }

    SendEventGoal::Choice eventChoiceOf(const json::Value &entry) {
        SendEventGoal::Choice choice;
        choice.mMinRange = numberOf(entry, "min_activation_range", choice.mMinRange);
        choice.mMaxRange = numberOf(entry, "max_activation_range", choice.mMaxRange);
        choice.mCooldown = summonTicks(entry, "cooldown_time", 0.0f);
        choice.mWeight = numberOf(entry, "weight", choice.mWeight);
        const json::Value *look = entry.get("look_at_target");
        choice.mLookAtTarget = look == nullptr || look->boolean(true);
        const json::Value *casting = entry.get("do_casting");
        choice.mDoCasting = casting == nullptr || casting->boolean(true);
        choice.mParticleColor = particleColorOf(entry);
        choice.mFilters = cloneOf(entry.get("filters"));
        choice.mStartSoundEvent = stringOf(entry, "start_sound_event");
        // no cast_duration: the sum of the steps' delays
        float sequenceTicks = 0.0f;
        const json::Value *sequence = entry.get("sequence");
        if (sequence != nullptr && sequence->isArray()) {
            for (const std::unique_ptr<json::Value> &item: sequence->mArray) {
                SendEventGoal::Step step;
                step.mBaseDelay = summonTicks(*item, "base_delay", 0.0f);
                step.mEvent = stringOf(*item, "event");
                step.mSoundEvent = stringOf(*item, "sound_event");
                sequenceTicks += (float) step.mBaseDelay;
                choice.mSequence.push_back(step);
            }
        }
        choice.mCastDuration = summonTicks(entry, "cast_duration", sequenceTicks / TICKS_PER_SECOND);
        return choice;
    }
}

void BehaviorGoals::build(MobActor &mob, GoalSelector &selector) {
    const std::string prefix = BEHAVIOR_PREFIX;
    selector.setBuildInputs({mob.getFollowRange(), mob.getComponent("minecraft:attack"),
                             mob.getComponent(HOME_COMPONENT)});

    // when a goal ends the first one able takes its place: tried by name, not in the order of the hash
    std::vector<std::pair<std::string, const json::Value *>> behaviors;
    for (const auto &entry: mob.getComponents()) {
        if (entry.first.rfind(prefix, 0) == 0 && entry.second != nullptr)
            behaviors.emplace_back(entry.first.substr(prefix.size()), entry.second);
    }
    std::sort(behaviors.begin(), behaviors.end());

    for (const auto &[name, component]: behaviors) {
        std::unique_ptr<Goal> goal = _create(mob, name, *component);
        if (goal != nullptr)
            selector.addGoal((int32_t) numberOf(*component, "priority", 0.0f), std::move(goal), component);
    }

    if (mob.getComponent(HOME_COMPONENT) != nullptr)
        mob.settleHome();
}

std::unique_ptr<Goal> BehaviorGoals::_create(const MobActor &mob, const std::string &behavior,
                                             const json::Value &component) {
    const float speed = numberOf(component, "speed_multiplier", 1.0f);

    if (behavior.rfind("dragon", 0) == 0)
        return DragonGoals::create(mob, behavior, component);

    if (behavior.rfind("wither", 0) == 0)
        return WitherGoals::create(mob, behavior, component);

    if (std::unique_ptr<Goal> warden = WardenGoals::create(mob, behavior, component))
        return warden;

    if (behavior == "float") {
        FloatGoal::Settings settings;
        if (const uint8_t flags = controlFlagsOf(component))
            settings.mControlFlags = flags;
        settings.mChance = numberOf(component, "chance_per_tick_to_float", settings.mChance);
        settings.mSinksWithPassengers = isFlagSet(component, "sink_with_passengers");
        settings.mTicksToDismount = (int32_t) std::ceil(
                numberOf(component, "time_under_water_to_dismount_passengers", 0.0f) * (float) TICKS_PER_SECOND);
        return std::make_unique<FloatGoal>(settings);
    }

    if (behavior == "player_ride_tamed")
        return std::make_unique<PlayerRideTamedGoal>();

    if (behavior == "panic") {
        PanicGoal::Settings settings;
        settings.mSpeed = speed;
        const auto flag = [&component](const char *key) {
            const json::Value *value = component.get(key);
            return value != nullptr && value->boolean(false);
        };
        settings.mIgnoreMobDamage = flag("ignore_mob_damage");
        settings.mForce = flag("force");
        settings.mPreferWater = flag("prefer_water");
        if (const json::Value *sources = component.get("damage_sources")) {
            settings.mDamageSources.clear();
            if (sources->isString())
                settings.mDamageSources.push_back(sources->mString);
            else if (sources->isArray()) {
                for (const auto &source: sources->mArray) {
                    if (source != nullptr && source->isString())
                        settings.mDamageSources.push_back(source->mString);
                }
            }
        }
        return std::make_unique<PanicGoal>(std::move(settings));
    }

    if (behavior == "random_stroll") {
        const int32_t range = (int32_t) numberOf(component, "xz_dist", STROLL_DEFAULT_RANGE);
        const int32_t interval = (int32_t) numberOf(component, "interval", (float) STROLL_DEFAULT_INTERVAL);
        const int32_t height = (int32_t) numberOf(component, "y_dist", (float) RandomStrollGoal::DEFAULT_VERTICAL_RANGE);
        return std::make_unique<RandomStrollGoal>(speed, range, height, interval);
    }

    if (behavior == "look_at_player") {
        const float distance = numberOf(component, "look_distance", LOOK_DEFAULT_DISTANCE);
        const float probability = numberOf(component, "probability", LOOK_DEFAULT_PROBABILITY);
        return std::make_unique<LookAtPlayerGoal>(distance, (int32_t) std::lround(probability * LOOK_PROBABILITY_SCALE),
                                                  LOOK_PROBABILITY_SCALE, LOOK_DURATION, 1);
    }

    if (behavior == "hurt_by_target")
        return std::make_unique<HurtByTargetGoal>(firstFilters(component));

    if (behavior == "nearest_attackable_target" || behavior == "nearest_prioritized_attackable_target")
        return std::make_unique<NearestAttackableTargetGoal>(
                targetRange(mob, component), targetEntries(component), targetSearch(component), targetSight(component));

    if (behavior == "defend_village_target")
        return std::make_unique<DefendVillageTargetGoal>(
                numberOf(component, "attack_chance", DEFEND_VILLAGE_DEFAULT_CHANCE), followRange(mob),
                targetFilters(component));

    if (behavior == "target_when_pushed")
        return std::make_unique<TargetWhenPushedGoal>(numberOf(component, "percent_chance", PUSHED_DEFAULT_PERCENT),
                                                      targetFilters(component));

    if (behavior == "owner_hurt_by_target")
        return std::make_unique<OwnerTargetGoal>(OwnerTargetGoal::Mode::OwnerHurtBy);

    if (behavior == "owner_hurt_target")
        return std::make_unique<OwnerTargetGoal>(OwnerTargetGoal::Mode::OwnerHurt);

    if (behavior == "melee_attack")
        return withMeleeOptions(
                std::make_unique<MeleeAttackGoal>(speed, followRange(mob), meleeCoolDown(component), 0.0f), component);

    if (behavior == "eat_mob") {
        return std::make_unique<EatMobGoal>(
                numberOf(component, "run_speed", 2.0f), followRange(mob),
                numberOf(component, "reach_mob_distance", 1.75f), numberOf(component, "pull_in_force", 0.75f),
                std::max(1, secondsToTicks(numberOf(component, "eat_animation_time", 0.3f))),
                stringOf(component, "eat_mob_sound"), stringOf(component, "loot_table"));
    }

    if (behavior == "stalk_and_pounce_on_target") {
        StalkAndPounceGoal::Settings settings;
        settings.mSpeed = numberOf(component, "stalk_speed", 1.2f);
        settings.mStalkRange = numberOf(component, "max_stalk_dist", settings.mStalkRange);
        settings.mPounceRange = numberOf(component, "pounce_max_dist", settings.mPounceRange);
        settings.mStrikeRange = numberOf(component, "strike_dist", settings.mStrikeRange);
        settings.mLeapHeight = numberOf(component, "leap_height", settings.mLeapHeight);
        settings.mLeapForce = numberOf(component, "leap_distance", numberOf(component, "leap_dist", settings.mLeapForce));
        settings.mInterestTicks = secondsToTicks(numberOf(component, "interest_time", 2.0f));
        settings.mStuckTicks = secondsToTicks(numberOf(component, "stuck_time", 2.0f));
        settings.mSetPersistent = isFlagSet(component, "set_persistent");
        settings.mStuckBlocks = cloneOf(component.get("stuck_blocks"));
        return std::make_unique<StalkAndPounceGoal>(std::move(settings));
    }

    if (behavior == "ocelotattack") {
        OcelotAttackGoal::Settings settings;
        settings.mCoolDownTicks = meleeCoolDown(component);
        settings.mMaxDistance = numberOf(component, "max_distance", settings.mMaxDistance);
        settings.mMaxSneakRange = numberOf(component, "max_sneak_range", settings.mMaxSneakRange);
        settings.mMaxSprintRange = numberOf(component, "max_sprint_range", settings.mMaxSprintRange);
        settings.mReachMultiplier = numberOf(component, "reach_multiplier", settings.mReachMultiplier);
        settings.mWalkSpeed = numberOf(component, "walk_speed_multiplier", OCELOT_WALK_SPEED);
        settings.mSneakSpeed = numberOf(component, "sneak_speed_multiplier", OCELOT_SNEAK_SPEED);
        settings.mSprintSpeed = numberOf(component, "sprint_speed_multiplier", OCELOT_SPRINT_SPEED);
        return std::make_unique<OcelotAttackGoal>(settings);
    }

    if (behavior == "delayed_attack") {
        // seconds truncated to ticks; the hit lands that share of the swing in, truncated
        const int32_t duration = (int32_t) (numberOf(component, "attack_duration", 0.75f) * TICKS_PER_SECOND);
        const int32_t hitDelay = (int32_t) ((float) duration * numberOf(component, "hit_delay_pct", 0.5f));
        return withMeleeOptions(
                std::make_unique<DelayedAttackGoal>(speed, followRange(mob),
                                                    numberOf(component, "reach_multiplier", 2.0f), duration, hitDelay),
                component);
    }

    if (behavior == "melee_box_attack")
        return withMeleeOptions(
                std::make_unique<MeleeBoxAttackGoal>(
                        speed, followRange(mob), meleeCoolDown(component),
                        numberOf(component, "horizontal_reach", MELEE_BOX_DEFAULT_HORIZONTAL_REACH),
                        numberOf(component, "melee_fov", MELEE_BOX_DEFAULT_FOV)),
                component);

    if (behavior == "stomp_attack") {
        const float stompMultiplier = numberOf(component, "stomp_range_multiplier", STOMP_DEFAULT_RANGE_MULTIPLIER);
        const float noDamageMultiplier = numberOf(component, "no_damage_range_multiplier",
                                                  STOMP_DEFAULT_NO_DAMAGE_MULTIPLIER);
        return withMeleeOptions(std::make_unique<StompAttackGoal>(speed, followRange(mob), meleeCoolDown(component),
                                                                  stompMultiplier, noDamageMultiplier,
                                                                  isFlagSet(component, "track_target")),
                                component);
    }

    if (behavior == "guardian_attack")
        return std::make_unique<GuardianAttackGoal>();

    if (behavior == "circle_around_anchor") {
        CircleAroundAnchorGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mGoalRadius = numberOf(component, "goal_radius", CIRCLE_DEFAULT_GOAL_RADIUS);
        settings.mMinRadius = rangeValue(component, "radius_range", "min", CIRCLE_DEFAULT_MIN_RADIUS);
        settings.mMaxRadius = rangeValue(component, "radius_range", "max", CIRCLE_DEFAULT_MAX_RADIUS);
        settings.mRadiusChange = numberOf(component, "radius_change", CIRCLE_DEFAULT_RADIUS_CHANGE);
        settings.mRadiusAdjustmentChance = numberOf(component, "radius_adjustment_chance",
                                                    CIRCLE_DEFAULT_RADIUS_CHANCE);
        settings.mHeightAdjustmentChance = numberOf(component, "height_adjustment_chance",
                                                    CIRCLE_DEFAULT_HEIGHT_CHANCE);
        settings.mAngleChange = numberOf(component, "angle_change", CIRCLE_DEFAULT_ANGLE_CHANGE);
        settings.mMinHeightOffset = rangeValue(component, "height_offset_range", "min", 0.0f);
        settings.mMaxHeightOffset = rangeValue(component, "height_offset_range", "max", 0.0f);
        settings.mMinHeightAboveTarget = rangeValue(component, "height_above_target_range", "min", 0.0f);
        settings.mMaxHeightAboveTarget = rangeValue(component, "height_above_target_range", "max", 0.0f);
        return std::make_unique<CircleAroundAnchorGoal>(settings);
    }

    if (behavior == "send_event") {
        std::vector<SendEventGoal::Choice> choices;
        const json::Value *list = component.get("event_choices");
        if (list != nullptr && list->isArray()) {
            for (const std::unique_ptr<json::Value> &entry: list->mArray)
                choices.push_back(eventChoiceOf(*entry));
        }
        return std::make_unique<SendEventGoal>(std::move(choices));
    }

    if (behavior == "summon_entity") {
        std::vector<SummonEntityGoal::Choice> choices;
        const json::Value *list = component.get("summon_choices");
        if (list != nullptr && list->isArray()) {
            for (const std::unique_ptr<json::Value> &entry: list->mArray)
                choices.push_back(summonChoiceOf(*entry));
        }
        return std::make_unique<SummonEntityGoal>(std::move(choices));
    }

    if (behavior == "swoop_attack")
        return std::make_unique<SwoopAttackGoal>(
                speed, numberOf(component, "damage_reach", SWOOP_DEFAULT_DAMAGE_REACH),
                secondsToTicks(rangeValue(component, "delay_range", "min", SWOOP_DEFAULT_MIN_DELAY)),
                secondsToTicks(rangeValue(component, "delay_range", "max", SWOOP_DEFAULT_MAX_DELAY)));

    if (behavior == "ram_attack") {
        RamAttackGoal::Settings settings;
        settings.mRunSpeed = numberOf(component, "run_speed", 1.0f);
        settings.mRamSpeed = numberOf(component, "ram_speed", 1.0f);
        settings.mMinRamDistance = numberOf(component, "min_ram_distance", 0.0f);
        settings.mRamDistance = numberOf(component, "ram_distance", 0.0f);
        settings.mKnockbackForce = numberOf(component, "knockback_force", 0.0f);
        settings.mKnockbackHeight = numberOf(component, "knockback_height", 0.0f);
        settings.mMinCooldownTicks = secondsToTicks(rangeValue(component, "cooldown_range", "min", 0.0f));
        settings.mMaxCooldownTicks = secondsToTicks(rangeValue(component, "cooldown_range", "max", 0.0f));
        settings.mPreRamSound = stringOf(component, "pre_ram_sound");
        settings.mRamImpactSound = stringOf(component, "ram_impact_sound");
        settings.mOnStart = cloneOf(component.get("on_start"));
        if (settings.mRamDistance <= 0.0f)
            return nullptr;
        return std::make_unique<RamAttackGoal>(std::move(settings));
    }

    if (behavior == "jump_to_block") {
        JumpToBlockGoal::Settings settings;
        settings.mSearchWidth = (int32_t) numberOf(component, "search_width", (float) JUMP_DEFAULT_SEARCH_WIDTH);
        settings.mSearchHeight = (int32_t) numberOf(component, "search_height", (float) JUMP_DEFAULT_SEARCH_HEIGHT);
        settings.mMinimumDistance = numberOf(component, "minimum_distance", JUMP_DEFAULT_MINIMUM_DISTANCE);
        settings.mMaxVelocity = numberOf(component, "max_velocity", JUMP_DEFAULT_MAX_VELOCITY);
        settings.mScaleFactor = numberOf(component, "scale_factor", JUMP_DEFAULT_SCALE_FACTOR);
        settings.mMinCooldownTicks = secondsToTicks(
                rangeValue(component, "cooldown_range", "min", JUMP_DEFAULT_MIN_COOLDOWN));
        settings.mMaxCooldownTicks = secondsToTicks(
                rangeValue(component, "cooldown_range", "max", JUMP_DEFAULT_MAX_COOLDOWN));
        settings.mPreferredBlocks = blockNames(component.get("preferred_blocks"));
        settings.mPreferredBlocksChance = numberOf(component, "preferred_blocks_chance", 1.0f);
        settings.mForbiddenBlocks = blockNames(component.get("forbidden_blocks"));
        settings.mControlFlags = controlFlagsOf(component);
        return std::make_unique<JumpToBlockGoal>(std::move(settings));
    }

    if (behavior == "silverfish_merge_with_stone")
        return std::make_unique<SilverfishMergeWithStoneGoal>();

    if (behavior == "silverfish_wake_up_friends")
        return std::make_unique<SilverfishWakeUpFriendsGoal>();

    if (behavior == "follow_target_leader" || behavior == "follow_target_captain") {
        const bool captain = behavior == "follow_target_captain";
        FollowTargetLeaderGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mWithinRadius = numberOf(component, "within_radius", 0.0f);
        settings.mFollowDistance = numberOf(component, "follow_distance", 0.0f);
        settings.mAlwaysLookForLeader = isFlagSet(component, "always_look_for_leader");
        settings.mSearchCooldownTicks = (int32_t) numberOf(
                component, "search_cooldown",
                (float) (captain ? CAPTAIN_SEARCH_COOLDOWN_TICKS : LEADER_DEFAULT_SEARCH_COOLDOWN_TICKS));
        const json::Value *filters = component.get("leader_filters");
        if (filters != nullptr)
            settings.mLeaderFilters = std::shared_ptr<json::Value>(filters->clone());
        else if (captain)
            settings.mLeaderFilters = std::shared_ptr<json::Value>(json::parse(CAPTAIN_LEADER_FILTER));
        // the game refuses a leader goal with nothing to pick its leader by
        if (settings.mLeaderFilters == nullptr)
            return nullptr;
        return std::make_unique<FollowTargetLeaderGoal>(std::move(settings));
    }

    if (behavior == "fire_at_target") {
        const auto ticksOf = [&](const char *key, float fallback) {
            return (int32_t) (numberOf(component, key, fallback) * TICKS_PER_SECOND);
        };
        const auto anchorOf = [&](const char *key, FireAtTargetGoal::Anchor fallback) {
            return (FireAtTargetGoal::Anchor) (int32_t) numberOf(component, key, (float) (int32_t) fallback);
        };
        FireAtTargetGoal::Settings settings;
        const json::Value *projectile = component.get("projectile_def");
        settings.mProjectile = projectile == nullptr ? "" : projectile->string();
        settings.mFilters = cloneOf(component.get("filters"));
        const float minimum = rangeValue(component, "attack_range", "min", 0.0f);
        const float maximum = rangeValue(component, "attack_range", "max", 0.0f);
        settings.mMinRangeSquared = minimum * minimum;
        settings.mMaxRangeSquared = maximum * maximum;
        settings.mCooldown = ticksOf("attack_cooldown", 0.5f);
        settings.mPreShootDelay = ticksOf("pre_shoot_delay", 0.75f);
        settings.mPostShootDelay = ticksOf("post_shoot_delay", 0.2f);
        settings.mOwnerAnchor = anchorOf("owner_anchor", settings.mOwnerAnchor);
        settings.mTargetAnchor = anchorOf("target_anchor", settings.mTargetAnchor);
        settings.mOwnerOffset = vectorOf(component, "owner_offset");
        settings.mTargetOffset = vectorOf(component, "target_offset");
        return std::make_unique<FireAtTargetGoal>(std::move(settings));
    }

    if (behavior == "jump_around_target") {
        const auto ticksOf = [&](const char *key, float fallback) {
            return (int32_t) (numberOf(component, key, fallback) * TICKS_PER_SECOND);
        };
        JumpAroundTargetGoal::Settings settings;
        settings.mFilters = cloneOf(component.get("filters"));
        settings.mCooldown = ticksOf("jump_cooldown_duration", 0.5f);
        settings.mHurtCooldown = ticksOf("jump_cooldown_when_hurt_duration", 0.1f);
        settings.mLastHurtDuration = ticksOf("last_hurt_duration", 2.0f);
        settings.mPrepareDuration = ticksOf("prepare_jump_duration", 0.5f);
        settings.mMaxJumpVelocity = numberOf(component, "max_jump_velocity", settings.mMaxJumpVelocity);
        settings.mBoxScale = numberOf(component, "entity_bounding_box_scale", settings.mBoxScale);
        const json::Value *check = component.get("check_collision");
        settings.mCheckCollision = check != nullptr && check->boolean(false);
        settings.mLineOfSightIgnoredHeight = (int32_t) numberOf(component, "line_of_sight_obstruction_height_ignore",
                                                                (float) settings.mLineOfSightIgnoredHeight);
        settings.mMinTargetDistance = rangeValue(component, "valid_distance_to_target", "min", settings.mMinTargetDistance);
        settings.mMaxTargetDistance = rangeValue(component, "valid_distance_to_target", "max", settings.mMaxTargetDistance);
        settings.mLandingSpreadDegrees =
                numberOf(component, "landing_position_spread_degrees", settings.mLandingSpreadDegrees);
        settings.mMinLandingDistance =
                rangeValue(component, "landing_distance_from_target", "min", settings.mMinLandingDistance);
        settings.mMaxLandingDistance =
                rangeValue(component, "landing_distance_from_target", "max", settings.mMaxLandingDistance);
        settings.mRequiredVerticalSpace =
                (int32_t) numberOf(component, "required_vertical_space", (float) settings.mRequiredVerticalSpace);
        settings.mSnapRange = (int32_t) numberOf(component, "snap_to_surface_block_range", (float) settings.mSnapRange);
        const json::Value *angles = component.get("jump_angles");
        if (angles != nullptr && angles->isArray()) {
            for (const std::unique_ptr<json::Value> &angle: angles->mArray)
                settings.mJumpAngles.push_back((float) angle->number(0.0));
        } else {
            settings.mJumpAngles = {40.0f, 55.0f, 60.0f, 75.0f, 80.0f};
        }
        settings.mControlFlags = controlFlagsOf(component);
        return std::make_unique<JumpAroundTargetGoal>(std::move(settings));
    }

    if (behavior == "move_around_target") {
        MoveAroundTargetGoal::Settings settings;
        settings.mFilters = cloneOf(component.get("filters"));
        settings.mSpeed = numberOf(component, "movement_speed", settings.mSpeed);
        settings.mSpreadDegrees = numberOf(component, "destination_pos_spread_degrees", settings.mSpreadDegrees);
        settings.mMinDistance = rangeValue(component, "destination_position_range", "min", settings.mMinDistance);
        settings.mMaxDistance = rangeValue(component, "destination_position_range", "max", settings.mMaxDistance);
        return std::make_unique<MoveAroundTargetGoal>(std::move(settings));
    }

    if (behavior == "knockback_roar") {
        // seconds truncated to ticks, as the definition stores them
        const auto ticksOf = [&](const char *key, float fallback) {
            return (int32_t) (numberOf(component, key, fallback) * TICKS_PER_SECOND);
        };
        KnockbackRoarGoal::Settings settings;
        settings.mDuration = ticksOf("duration", 1.0f);
        settings.mAttackTime = ticksOf("attack_time", 0.5f);
        settings.mDamage = (int32_t) numberOf(component, "knockback_damage", (float) settings.mDamage);
        settings.mHorizontalStrength =
                (int32_t) numberOf(component, "knockback_horizontal_strength", (float) settings.mHorizontalStrength);
        settings.mHeightCap = numberOf(component, "knockback_height_cap", settings.mHeightCap);
        settings.mRange = (int32_t) numberOf(component, "knockback_range", (float) settings.mRange);
        settings.mCooldown = ticksOf("cooldown_time", 0.1f);
        settings.mKnockbackFilters = cloneOf(component.get("knockback_filters"));
        settings.mDamageFilters = cloneOf(component.get("damage_filters"));
        settings.mOnRoarEnd = triggerOf(component, "on_roar_end");
        return std::make_unique<KnockbackRoarGoal>(std::move(settings));
    }

    if (behavior == "charge_attack") {
        ChargeAttackGoal::Settings settings;
        settings.mMinDistance = numberOf(component, "min_distance", settings.mMinDistance);
        settings.mMaxDistance = numberOf(component, "max_distance", settings.mMaxDistance);
        settings.mSuccessRate = numberOf(component, "success_rate", settings.mSuccessRate);
        settings.mSpeedMultiplier = numberOf(component, "speed_multiplier", settings.mSpeedMultiplier);
        return std::make_unique<ChargeAttackGoal>(settings);
    }

    if (behavior == "drink_potion") {
        std::vector<DrinkPotionGoal::Potion> potions;
        const json::Value *list = component.get("potions");
        if (list != nullptr && list->isArray()) {
            for (const std::unique_ptr<json::Value> &entry: list->mArray) {
                if (entry == nullptr || !entry->isObject())
                    continue;
                DrinkPotionGoal::Potion potion;
                potion.mId = (int32_t) numberOf(*entry, "id", 0.0f);
                potion.mChance = numberOf(*entry, "chance", 1.0f);
                if (const json::Value *filters = entry->get("filters"))
                    potion.mFilters = std::shared_ptr<json::Value>(filters->clone());
                potions.push_back(std::move(potion));
            }
        }
        return std::make_unique<DrinkPotionGoal>(std::move(potions), numberOf(component, "speed_modifier", 0.0f));
    }

    if (behavior == "hold_ground") {
        HoldGroundGoal::Settings settings;
        settings.mMinRadius = numberOf(component, "min_radius", HOLD_GROUND_DEFAULT_MIN_RADIUS);
        settings.mBroadcast = isFlagSet(component, "broadcast");
        settings.mBroadcastRange = numberOf(component, "broadcast_range", 0.0f);
        settings.mWithinRadiusEvent = cloneOf(component.get("within_radius_event"));
        return std::make_unique<HoldGroundGoal>(std::move(settings));
    }

    if (behavior == "move_to_random_block")
        return std::make_unique<MoveToRandomBlockGoal>(
                speed, numberOf(component, "within_radius", 0.0f),
                (int32_t) numberOf(component, "block_distance", (float) RANDOM_BLOCK_DEFAULT_DISTANCE));

    if (behavior == "beg")
        return std::make_unique<BegGoal>(
                BehaviorItems(component.get("items")), numberOf(component, "look_distance", LOOK_DEFAULT_DISTANCE),
                (int32_t) rangeValue(component, "look_time", "min", BEG_DEFAULT_MIN_LOOK_TICKS),
                (int32_t) rangeValue(component, "look_time", "max", BEG_DEFAULT_MAX_LOOK_TICKS));

    if (behavior == "follow_caravan")
        return std::make_unique<FollowCaravanGoal>(
                speed, (int32_t) numberOf(component, "entity_count", CARAVAN_DEFAULT_ENTITY_COUNT),
                firstFilters(component));

    if (behavior == "take_block") {
        TakeBlockGoal::Settings settings;
        settings.mBlocks = blockNames(component.get("blocks"));
        settings.mChance = numberOf(component, "chance", TAKE_DEFAULT_CHANCE);
        settings.mMinXz = (int32_t) rangeValue(component, "xz_range", "min", TAKE_DEFAULT_MIN_XZ);
        settings.mMaxXz = (int32_t) rangeValue(component, "xz_range", "max", TAKE_DEFAULT_MAX_XZ);
        settings.mMinY = (int32_t) rangeValue(component, "y_range", "min", TAKE_DEFAULT_MIN_Y);
        settings.mMaxY = (int32_t) rangeValue(component, "y_range", "max", TAKE_DEFAULT_MAX_Y);
        if (settings.mBlocks.empty())
            return nullptr;
        return std::make_unique<TakeBlockGoal>(std::move(settings));
    }

    if (behavior == "swell") {
        SwellGoal::Settings settings;
        settings.mStartDistance = numberOf(component, "start_distance", settings.mStartDistance);
        settings.mStopDistance = numberOf(component, "stop_distance", settings.mStopDistance);
        return std::make_unique<SwellGoal>(settings);
    }

    if (behavior == "random_look_around")
        return std::make_unique<RandomLookAroundGoal>();

    if (behavior == "random_look_around_and_sit") {
        RandomLookAroundAndSitGoal::Settings settings;
        settings.mProbability = numberOf(component, "probability", settings.mProbability);
        settings.mMinAngle = numberOf(component, "min_angle_of_view_horizontal", settings.mMinAngle);
        settings.mMaxAngle = numberOf(component, "max_angle_of_view_horizontal", settings.mMaxAngle);
        settings.mMinLookCount = (int32_t) numberOf(component, "min_look_count", (float) settings.mMinLookCount);
        settings.mMaxLookCount = (int32_t) numberOf(component, "max_look_count", (float) settings.mMaxLookCount);
        settings.mMinLookTime = (int32_t) numberOf(component, "min_look_time", (float) settings.mMinLookTime);
        settings.mMaxLookTime = (int32_t) numberOf(component, "max_look_time", (float) settings.mMaxLookTime);
        settings.mCooldown = secondsToTicks(numberOf(component, "random_look_around_cooldown", 0.0f));
        settings.mContinueIfLeashed = isFlagSet(component, "continue_if_leashed");
        settings.mResumeSitting = isFlagSet(component, "continue_sitting_on_reload");
        return std::make_unique<RandomLookAroundAndSitGoal>(settings);
    }

    if (behavior == "tempt" || behavior == "float_tempt") {
        const float range = numberOf(component, "within_radius", 0.0f);
        const float reach = range > 0.0f ? range : TEMPT_DEFAULT_RANGE;
        const float stopDistance = numberOf(component, "stop_distance", TEMPT_DEFAULT_STOP_DISTANCE);
        BehaviorItems items(component.get("items"));
        if (behavior == "float_tempt")
            return std::make_unique<FloatTemptGoal>(speed, reach, std::move(items), stopDistance,
                                                    isFlagSet(component, "can_tempt_vertically"));
        return std::make_unique<TemptGoal>(speed, reach, std::move(items), stopDistance);
    }

    if (behavior == "follow_mob") {
        const float range = numberOf(component, "search_range", FOLLOW_MOB_DEFAULT_RANGE);
        if (range <= 0.0f)
            return nullptr;

        return std::make_unique<FollowMobGoal>(speed, range,
                                               numberOf(component, "stop_distance", FOLLOW_MOB_DEFAULT_STOP_DISTANCE),
                                               cloneOf(component.get("filters")));
    }

    if (behavior == "swim_with_entity") {
        SwimWithEntityGoal::Settings settings;
        settings.mSuccessRate = numberOf(component, "success_rate", settings.mSuccessRate);
        settings.mChanceToStop = numberOf(component, "chance_to_stop", settings.mChanceToStop);
        settings.mCheckInterval = std::max(1, secondsToTicks(numberOf(component, "state_check_interval", 0.5f)));
        settings.mCatchUpDistance = numberOf(component, "catch_up_threshold", settings.mCatchUpDistance);
        settings.mMatchDirectionDistance =
                numberOf(component, "match_direction_threshold", settings.mMatchDirectionDistance);
        settings.mCatchUpMultiplier = numberOf(component, "catch_up_multiplier", settings.mCatchUpMultiplier);
        settings.mSpeedMultiplier = numberOf(component, "speed_multiplier", settings.mSpeedMultiplier);
        settings.mSearchRange = numberOf(component, "search_range", settings.mSearchRange);
        settings.mStopDistance = numberOf(component, "stop_distance", settings.mStopDistance);
        settings.mEntries = targetEntries(component);
        return std::make_unique<SwimWithEntityGoal>(std::move(settings));
    }

    if (behavior == "find_underwater_treasure")
        return std::make_unique<FindUnderwaterTreasureGoal>(speed,
                (int32_t) numberOf(component, "search_range", 0.0f), numberOf(component, "stop_distance", 2.0f));

    if (behavior == "float_wander")
        return std::make_unique<FloatWanderGoal>(floatWanderSettings(mob, component));

    if (behavior == "run_around_like_crazy")
        return std::make_unique<RunAroundLikeCrazyGoal>(speed);

    if (behavior == "defend_trusted_target")
        return std::make_unique<DefendTrustedTargetGoal>(
                numberOf(component, "within_radius", followRange(mob)), isFlagSet(component, "must_see"),
                stringOf(component, "aggro_sound"), cloneOf(component.get("on_defend_start")));

    if (behavior == "follow_parent")
        return std::make_unique<FollowParentGoal>(speed);

    if (behavior == "avoid_mob_type") {
        std::vector<AvoidMobTypeGoal::Entry> entries = avoidEntries(component);
        if (entries.empty())
            return nullptr;

        AvoidMobTypeGoal::Options options;
        options.mRemoveTarget = isFlagSet(component, "remove_target");
        options.mIgnoreVisibility = isFlagSet(component, "ignore_visibility");
        options.mMaxDistance = numberOf(component, "max_dist", AVOID_DEFAULT_DISTANCE);
        options.mMaxFlee = numberOf(component, "max_flee", options.mMaxFlee);
        options.mHorizontalRange = std::max(1, (int32_t) numberOf(component, "avoid_target_xz", 16.0f));
        options.mVerticalRange = std::max(1, (int32_t) numberOf(component, "avoid_target_y", 7.0f));
        options.mOnEscape = cloneOf(component.get("on_escape_event"));
        options.mSound = stringOf(component, "avoid_mob_sound");
        options.mMinSoundInterval = soundIntervalTicks(component, true);
        options.mMaxSoundInterval = soundIntervalTicks(component, false);
        return std::make_unique<AvoidMobTypeGoal>(std::move(entries), std::move(options));
    }

    if (behavior == "avoid_block") {
        AvoidBlockGoal::Settings settings;
        settings.mTickInterval = (int32_t) numberOf(component, "tick_interval", 1.0f);
        settings.mSearchRange = (int32_t) numberOf(component, "search_range", 0.0f);
        settings.mSearchHeight = (int32_t) numberOf(component, "search_height", 0.0f);
        settings.mSprintSpeed = numberOf(component, "sprint_speed_modifier", 1.0f);
        const json::Value *selection = component.get("target_selection_method");
        settings.mRandomTarget = selection != nullptr && selection->string() == "random";
        settings.mBlocks = blockNames(component.get("target_blocks"));
        settings.mSound = stringOf(component, "avoid_block_sound");
        settings.mMinSoundInterval = soundIntervalTicks(component, true);
        settings.mMaxSoundInterval = soundIntervalTicks(component, false);
        settings.mOnEscape = cloneOf(component.get("on_escape"));
        if (settings.mBlocks.empty() || settings.mSearchRange <= 0)
            return nullptr;
        return std::make_unique<AvoidBlockGoal>(std::move(settings));
    }

    if (behavior == "admire_item")
        return std::make_unique<AdmireItemGoal>(
                stringOf(component, "admire_item_sound"), soundIntervalTicks(component, true),
                soundIntervalTicks(component, false), cloneOf(component.get("on_admire_item_start")),
                cloneOf(component.get("on_admire_item_stop")));

    if (behavior == "pickup_items")
        return std::make_unique<PickupItemsGoal>(
                speed, numberOf(component, "max_dist", 0.0f),
                numberOf(component, "goal_radius", PICKUP_DEFAULT_GOAL_RADIUS),
                secondsToTicks(numberOf(component, "cooldown_after_being_attacked", 0.0f)),
                isFlagSet(component, "stop_if_holding_item"), cloneOf(component.get("on_pickup_item_start")),
                cloneOf(component.get("on_pickup_item_end")),
                isFlagSet(component, "pickup_same_items_as_in_hand"));

    if (behavior == "snacking") {
        BehaviorItems items(component.get("items"));
        if (items.isEmpty())
            return nullptr;
        return std::make_unique<SnackGoal>(std::move(items), speed,
                secondsToTicks(numberOf(component, "snacking_cooldown_min", 0.5f)),
                secondsToTicks(numberOf(component, "snacking_cooldown", 7.5f)),
                numberOf(component, "snacking_stop_chance", 0.0016666667f));
    }

    if (behavior == "charge_held_item")
        return std::make_unique<ChargeHeldItemGoal>();

    if (behavior == "go_and_give_items_to_owner" || behavior == "go_and_give_items_to_noteblock") {
        const bool noteBlock = behavior == "go_and_give_items_to_noteblock";
        const json::Value *sound = component.get("throw_sound");
        return std::make_unique<GiveItemsGoal>(
                numberOf(component, "run_speed", 1.0f),
                numberOf(component, noteBlock ? "reach_block_distance" : "reach_mob_distance", 3.0f),
                numberOf(component, "throw_force", 0.2f),
                numberOf(component, "vertical_throw_mul", 1.5f), sound == nullptr ? "charge" : sound->string(),
                cloneOf(component.get("on_item_throw")), noteBlock);
    }

    if (behavior == "slime_float")
        return std::make_unique<SlimeFloatGoal>();

    if (behavior == "slime_keep_on_jumping")
        return std::make_unique<SlimeKeepOnJumpingGoal>();

    if (behavior == "slime_random_direction")
        return std::make_unique<SlimeRandomDirectionGoal>();

    if (behavior == "slime_attack")
        return std::make_unique<SlimeAttackGoal>();

    if (behavior == "squid_idle")
        return std::make_unique<SquidIdleGoal>();

    if (behavior == "squid_flee")
        return std::make_unique<SquidFleeGoal>();

    if (behavior == "squid_move_away_from_ground")
        return std::make_unique<SquidMoveAwayFromGroundGoal>();

    if (behavior == "squid_dive")
        return std::make_unique<SquidDiveGoal>();

    if (behavior == "squid_out_of_water")
        return std::make_unique<SquidOutOfWaterGoal>();

    if (behavior == "mount_pathing")
        return std::make_unique<MountPathingGoal>(speed, numberOf(component, "target_dist", 0.0f),
                                                  isFlagSet(component, "track_target"));

    if (behavior == "teleport_to_owner")
        return std::make_unique<TeleportToOwnerGoal>(cloneOf(component.get("filters")));

    // look_at_entity whose only candidate is the mob's target: the game builds the is_target filter itself
    if (behavior == "look_at_target") {
        LookAtEntityGoal::Settings settings;
        settings.mRange = numberOf(component, "look_distance", LOOK_DEFAULT_DISTANCE);
        settings.mProbability = numberOf(component, "probability", LOOK_DEFAULT_PROBABILITY);
        settings.mMinLookTicks = secondsToTicks(
                rangeValue(component, "look_time", "min", LOOK_ENTITY_DEFAULT_MIN_TIME));
        settings.mMaxLookTicks = secondsToTicks(
                rangeValue(component, "look_time", "max", LOOK_ENTITY_DEFAULT_MAX_TIME));
        settings.mHorizontalAngle = numberOf(component, "angle_of_view_horizontal", LOOK_ENTITY_FULL_ANGLE);
        settings.mFilters = std::shared_ptr<json::Value>(json::parse(IS_TARGET_FILTER));
        return std::make_unique<LookAtEntityGoal>(settings);
    }

    if (behavior == "look_at_entity") {
        LookAtEntityGoal::Settings settings;
        settings.mRange = numberOf(component, "look_distance", LOOK_DEFAULT_DISTANCE);
        settings.mProbability = numberOf(component, "probability", LOOK_DEFAULT_PROBABILITY);
        settings.mMinLookTicks = secondsToTicks(
                rangeValue(component, "look_time", "min", LOOK_ENTITY_DEFAULT_MIN_TIME));
        settings.mMaxLookTicks = secondsToTicks(
                rangeValue(component, "look_time", "max", LOOK_ENTITY_DEFAULT_MAX_TIME));
        settings.mHorizontalAngle = numberOf(component, "angle_of_view_horizontal", LOOK_ENTITY_FULL_ANGLE);
        settings.mFilters = cloneOf(component.get("filters"));
        return std::make_unique<LookAtEntityGoal>(settings);
    }

    if (behavior == "scared")
        return std::make_unique<ScaredGoal>((int32_t) numberOf(component, "sound_delay", 0.0f),
                                           (int32_t) numberOf(component, "sound_interval", 0.0f));

    if (behavior == "croak") {
        return std::make_unique<TimerFlagGoal>(
                ActorFlag::Croaking, rangeTicks(component, "duration", "min", 4.5f),
                rangeTicks(component, "duration", "max", 4.5f), rangeTicks(component, "interval", "min", 10.0f),
                rangeTicks(component, "interval", "max", 20.0f), nullptr, nullptr, controlFlagsOf(component),
                cloneOf(component.get("filters")), true);
    }

    if (behavior == "roll")
        return std::make_unique<RollGoal>(numberOf(component, "probability", 0.02f));

    if (behavior == "play_dead") {
        PlayDeadGoal::Settings settings;
        if (const auto *sources = component.get("damage_sources"); sources != nullptr && sources->isArray()) {
            for (const auto &source: sources->mArray)
                settings.mDamageCauses.push_back(source->string());
        }
        settings.mFilters = cloneOf(component.get("filters"));
        settings.mDuration = secondsToTicks(std::clamp(numberOf(component, "duration", 0.0f), 0.0f, 60.0f));
        settings.mForceBelowHealth = (int32_t) std::clamp(numberOf(component, "force_below_health", 0.0f), 0.0f,
                                                           10000.0f);
        settings.mMinDamage = (int32_t) std::clamp(
                rangeValue(component, "random_damage_range", "min", 0.0f), 0.0f, 10000.0f);
        settings.mMaxDamage = (int32_t) std::clamp(
                rangeValue(component, "random_damage_range", "max", 0.0f), (float) settings.mMinDamage, 10000.0f);
        settings.mChance = std::clamp(numberOf(component, "random_start_chance", 0.0f), 0.0f, 1.0f);
        settings.mRegeneration = isFlagSet(component, "apply_regeneration");
        return std::make_unique<PlayDeadGoal>(std::move(settings));
    }

    if (behavior == "lay_egg") {
        BaseMoveToBlockGoal::Settings move;
        move.mSpeed = speed;
        move.mSearchRange = (int32_t) std::clamp(numberOf(component, "search_range", 0.0f), 0.0f, 32.0f);
        move.mSearchHeight = (int32_t) std::clamp(numberOf(component, "search_height", 1.0f), 1.0f, 16.0f);
        move.mGoalRadius = std::clamp(numberOf(component, "goal_radius", 0.5f), 0.25f, 4.0f);
        move.mPathEndRadius = 0.1f;
        std::vector<std::string> supports;
        const auto *blocks = component.get("target_blocks");
        if (blocks != nullptr && blocks->isArray()) {
            for (const auto &block: blocks->mArray)
                supports.push_back(blockName(block->string()));
        } else {
            supports.emplace_back("minecraft:sand");
        }
        const int32_t ticks = secondsToTicks(std::clamp(numberOf(component, "lay_seconds", 10.0f), 0.0f, 60.0f));
        const auto *egg = component.get("egg_type");
        const auto *sound = component.get("lay_egg_sound");
        const auto *animation = component.get("use_default_animation");
        return std::make_unique<LayEggGoal>(move, egg == nullptr ? "minecraft:turtle_egg" : blockName(egg->string()),
                                            std::move(supports), ticks,
                                            sound == nullptr ? "lay_egg" : sound->string(),
                                            cloneOf(component.get("on_lay")),
                                            animation == nullptr || animation->boolean(true),
                                            isFlagSet(component, "allow_laying_from_below"));
    }

    if (behavior == "stomp_turtle_egg")
        return std::make_unique<StompTurtleEggGoal>(speed, (int32_t) numberOf(component, "search_range", 0.0f),
                                                    (int32_t) numberOf(component, "search_height", 0.0f),
                                                    numberOf(component, "goal_radius", PICKUP_DEFAULT_GOAL_RADIUS),
                                                    (int32_t) numberOf(component, "interval", 0.0f));

    if (behavior == "random_swim")
        return std::make_unique<RandomSwimGoal>(speed, (int32_t) numberOf(component, "xz_dist", SWIM_DEFAULT_XZ),
                                                (int32_t) numberOf(component, "y_dist", SWIM_DEFAULT_Y),
                                                (int32_t) numberOf(component, "interval", 0.0f));

    if (behavior == "random_breach")
        return std::make_unique<RandomSwimGoal>(speed, (int32_t) numberOf(component, "xz_dist", 10.0f),
                                                (int32_t) numberOf(component, "y_dist", 7.0f),
                                                (int32_t) numberOf(component, "interval", 120.0f),
                                                secondsToTicks(numberOf(component, "cooldown_time", 0.0f)));

    if (behavior == "swim_wander") {
        const float chance = numberOf(component, "interval", SWIM_WANDER_DEFAULT_CHANCE);
        return std::make_unique<RandomSwimGoal>(
                speed, (int32_t) numberOf(component, "look_ahead", SWIM_WANDER_DEFAULT_LOOK_AHEAD),
                SWIM_WANDER_VERTICAL_RANGE, chance > 0.0f ? (int32_t) std::lround(1.0f / chance) : 1);
    }

    if (behavior == "swim_up_for_breath") {
        const auto *materialSetting = component.get("material_type");
        const std::string material = materialSetting == nullptr ? "water" : materialSetting->string();
        const auto liquid = material == "water" ? LiquidMaterial::Water
                          : material == "lava" ? LiquidMaterial::Lava : LiquidMaterial::None;
        return std::make_unique<SwimUpForBreathGoal>(
                std::clamp(numberOf(component, "speed_mod", 1.4f), 0.0f, 16.0f),
                (int32_t) std::clamp(numberOf(component, "search_radius", 4.0f), 0.0f, 16.0f),
                (int32_t) std::clamp(numberOf(component, "search_height", 16.0f), 1.0f, 64.0f), liquid);
    }

    if (behavior == "swim_idle")
        return std::make_unique<SwimIdleGoal>(secondsToTicks(numberOf(component, "idle_time", SWIM_IDLE_DEFAULT_TIME)),
                                              numberOf(component, "success_rate", SWIM_IDLE_DEFAULT_RATE));

    if (behavior == "move_to_water")
        return std::make_unique<MoveToWaterGoal>(speed, (int32_t) numberOf(component, "search_range", 0.0f),
                                                 (int32_t) numberOf(component, "search_height", 0.0f),
                                                 numberOf(component, "goal_radius", PICKUP_DEFAULT_GOAL_RADIUS));

    if (behavior == "move_to_land") {
        BaseMoveToBlockGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mSearchRange = (int32_t) numberOf(component, "search_range", 0.0f);
        settings.mSearchHeight = (int32_t) numberOf(component, "search_height", LAND_DEFAULT_HEIGHT);
        settings.mSearchCount = (int32_t) numberOf(component, "search_count", LAND_DEFAULT_COUNT);
        settings.mGoalRadius = numberOf(component, "goal_radius", LAND_DEFAULT_GOAL_RADIUS);
        settings.mGiveUpTicks = LAND_GIVE_UP_TICKS;
        return std::make_unique<MoveToLandGoal>(settings);
    }

    if (behavior == "move_to_liquid") {
        // the game's own search scans the box nearest first: search_count stays unused
        BaseMoveToBlockGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mSearchRange = (int32_t) numberOf(component, "search_range", 0.0f);
        settings.mSearchHeight = (int32_t) numberOf(component, "search_height", 0.0f);
        settings.mGoalRadius = numberOf(component, "goal_radius", LIQUID_DEFAULT_GOAL_RADIUS);
        const std::string material = stringOf(component, "material_type");
        const MoveToLiquidGoal::Material liquid = material == "Lava"    ? MoveToLiquidGoal::Material::Lava
                                                  : material == "Water" ? MoveToLiquidGoal::Material::Water
                                                                        : MoveToLiquidGoal::Material::Any;
        return std::make_unique<MoveToLiquidGoal>(settings, liquid);
    }

    if (behavior == "rise_to_liquid_level")
        return std::make_unique<RiseToLiquidLevelGoal>(numberOf(component, "liquid_y_offset", 0.0f),
                                                       numberOf(component, "rise_delta", 0.0f),
                                                       numberOf(component, "sink_delta", 0.0f));

    if (behavior == "barter")
        return std::make_unique<BarterGoal>();

    if (behavior == "equip_item")
        return std::make_unique<EquipItemGoal>();

    if (behavior == "use_kinetic_weapon") {
        UseKineticWeaponGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mApproachDistance = numberOf(component, "approach_distance", settings.mApproachDistance);
        settings.mMinRepositionDistance = rangeValue(component, "reposition_distance", "min",
                                                     settings.mMinRepositionDistance);
        settings.mMaxRepositionDistance = rangeValue(component, "reposition_distance", "max",
                                                     settings.mMinRepositionDistance);
        settings.mMinCooldownDistance = rangeValue(component, "cooldown_distance", "min",
                                                   settings.mMinCooldownDistance);
        settings.mMaxCooldownDistance = rangeValue(component, "cooldown_distance", "max",
                                                   settings.mMinCooldownDistance);
        settings.mReachMultiplier = numberOf(component, "weapon_reach_multiplier", settings.mReachMultiplier);
        settings.mMinSpeedMultiplier = numberOf(component, "weapon_min_speed_multiplier", settings.mMinSpeedMultiplier);
        settings.mHijackMountNavigation = isFlagSet(component, "hijack_mount_navigation");
        return std::make_unique<UseKineticWeaponGoal>(settings);
    }

    if (behavior == "find_mount")
        return std::make_unique<FindMountGoal>(speed, numberOf(component, "within_radius", 0.0f),
                                               (int32_t) numberOf(component, "start_delay", 0.0f),
                                               (int32_t) numberOf(component, "max_failed_attempts", 0.0f));

    if (behavior == "leap_at_target") {
        const json::Value *onGround = component.get("must_be_on_ground");
        return std::make_unique<LeapAtTargetGoal>(numberOf(component, "yd", 0.0f),
                                                  onGround == nullptr || onGround->boolean(true),
                                                  controlFlagsOf(component));
    }

    if (behavior == "flee_sun")
        return std::make_unique<FleeSunGoal>(speed);

    if (behavior == "find_cover")
        return std::make_unique<FleeSunGoal>(speed, secondsToTicks(numberOf(component, "cooldown_time", 0.0f)));

    if (behavior == "nap") {
        NapGoal::Settings settings;
        settings.mConditions = cloneOf(component.get("can_nap_filters"));
        settings.mWakeExceptions = cloneOf(component.get("wake_mob_exceptions"));
        settings.mMinCooldown = secondsToTicks(numberOf(component, "cooldown_min", 0.0f));
        settings.mMaxCooldown = secondsToTicks(numberOf(component, "cooldown_max", 0.0f));
        settings.mDetectDistance = numberOf(component, "mob_detect_dist", settings.mDetectDistance);
        settings.mDetectHeight = numberOf(component, "mob_detect_height", settings.mDetectHeight);
        return std::make_unique<NapGoal>(std::move(settings));
    }

    if (behavior == "breed")
        return std::make_unique<BreedGoal>(speed);

    if (behavior == "follow_owner")
        return std::make_unique<FollowOwnerGoal>(speed, numberOf(component, "start_distance", FOLLOW_OWNER_START),
                numberOf(component, "stop_distance", FOLLOW_OWNER_STOP),
                isFlagSet(component, "ignore_vibration") ? FollowOwnerGoal::Destination::Owner
                                                        : FollowOwnerGoal::Destination::OwnerUnlessNoteBlock);

    if (behavior == "stay_near_noteblock")
        return std::make_unique<FollowOwnerGoal>(numberOf(component, "speed", 1.0f),
                numberOf(component, "start_distance", 10.0f), numberOf(component, "stop_distance", 2.0f),
                FollowOwnerGoal::Destination::NoteBlock);

    if (behavior == "sneeze") {
        SneezeGoal::Settings settings;
        settings.mProbability = numberOf(component, "probability", settings.mProbability);
        settings.mDropChance = numberOf(component, "drop_item_chance", settings.mDropChance);
        settings.mRadius = numberOf(component, "within_radius", settings.mRadius);
        settings.mPrepareTicks = secondsToTicks(numberOf(component, "prepare_time", 1.0f));
        settings.mCooldown = secondsToTicks(numberOf(component, "cooldown_time", 0.0f));
        settings.mPrepareSound = stringOf(component, "prepare_sound");
        settings.mSound = stringOf(component, "sound");
        settings.mLootTable = stringOf(component, "loot_table");
        settings.mAffected = targetEntries(component);
        return std::make_unique<SneezeGoal>(std::move(settings));
    }

    if (behavior == "lay_down")
        return std::make_unique<RandomPoseGoal>(ActorFlag::LyingDown,
                1.0f / std::max(1.0f, numberOf(component, "interval", 120.0f)),
                1.0f / std::max(1.0f, numberOf(component, "random_stop_interval", 120.0f)), 0, 0);

    if (behavior == "random_sitting") {
        const float cooldown = numberOf(component, "cooldown_time", numberOf(component, "cooldown", 100.0f));
        return std::make_unique<RandomPoseGoal>(ActorFlag::Sitting, numberOf(component, "start_chance", 0.1f),
                numberOf(component, "stop_chance", 0.3f), secondsToTicks(numberOf(component, "min_sit_time", 10.0f)),
                secondsToTicks(cooldown));
    }

    if (behavior == "stay_while_sitting")
        return std::make_unique<SitGoal>();

    if (behavior == "eat_carried_item")
        return std::make_unique<EatCarriedItemGoal>(secondsToTicks(numberOf(component, "delay_before_eating", 0.0f)));

    if (behavior == "eat_block") {
        std::vector<std::pair<std::string, std::string>> pairs = eatPairs(component);
        if (pairs.empty())
            return nullptr;
        return std::make_unique<EatBlockGoal>(
                std::move(pairs), chanceText(component),
                secondsToTicks(numberOf(component, "time_until_eat", EAT_DEFAULT_SECONDS)),
                eventName(component.get("on_eat")));
    }

    if (behavior == "place_block")
        return PlaceBlockGoal::create(component);

    if (behavior == "move_to_block") {
        MoveToBlockGoal::Settings settings = moveToBlockSettings(component, speed);
        if (settings.mTargetBlocks.empty())
            return nullptr;
        return std::make_unique<MoveToBlockGoal>(std::move(settings));
    }

    if (behavior == "stroll_towards_village") {
        MoveToVillageGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mCooldownTicks = secondsToTicks(numberOf(component, "cooldown_time", 8.0f));
        settings.mGoalRadius = numberOf(component, "goal_radius", 1.5f);
        settings.mFollowRange = followRange(mob);
        settings.mSearchRadius = (int32_t) numberOf(component, "search_range", 0.0f);
        settings.mStrollChance = numberOf(component, "start_chance", 1.0f);
        return std::make_unique<MoveToVillageGoal>(settings);
    }

    if (behavior == "move_to_village") {
        // the game drops the cooldown's fraction of a second before converting to ticks; search_range only
        // seeds the closest-village search, which takes its first candidate regardless
        MoveToVillageGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mCooldownTicks = TICKS_PER_SECOND * (int64_t) std::fabs(numberOf(component, "cooldown_time", 0.0f));
        settings.mGoalRadius = numberOf(component, "goal_radius", MOVE_TO_VILLAGE_DEFAULT_RADIUS);
        settings.mFollowRange = followRange(mob);
        return std::make_unique<MoveToVillageGoal>(settings);
    }

    if (behavior == "celebrate") {
        CelebrateGoal::Settings settings;
        const json::Value *sound = component.get("celebration_sound");
        settings.mSound = sound == nullptr ? CELEBRATE_DEFAULT_SOUND : sound->string();
        settings.mSoundIntervalMin = rangeValue(component, "sound_interval", "range_min", CELEBRATE_DEFAULT_SOUND_MIN);
        settings.mSoundIntervalMax = rangeValue(component, "sound_interval", "range_max", CELEBRATE_DEFAULT_SOUND_MAX);
        settings.mJumpIntervalMin = rangeValue(component, "jump_interval", "range_min", CELEBRATE_DEFAULT_JUMP_MIN);
        settings.mJumpIntervalMax = rangeValue(component, "jump_interval", "range_max", CELEBRATE_DEFAULT_JUMP_MAX);
        settings.mDuration = numberOf(component, "duration", CELEBRATE_DEFAULT_DURATION);
        settings.mOnEnd = cloneOf(component.get("on_celebration_end_event"));
        return std::make_unique<CelebrateGoal>(std::move(settings));
    }

    if (behavior == "go_home")
        return std::make_unique<GoHomeGoal>(speed, (int32_t) numberOf(component, "interval", GO_HOME_DEFAULT_INTERVAL),
                                            numberOf(component, "goal_radius", GO_HOME_DEFAULT_RADIUS),
                                            cloneOf(component.get("on_home")), cloneOf(component.get("on_failed")));

    if (behavior == "random_hover" || behavior == "random_fly")
        return std::make_unique<RandomHoverGoal>(hoverSettings(mob, component, speed));

    if (behavior == "move_towards_target")
        return std::make_unique<MoveTowardsTargetGoal>(speed, numberOf(component, "within_radius", 0.0f));

    if (behavior == "move_through_village")
        return std::make_unique<MoveThroughVillageGoal>(speed, isFlagSet(component, "only_at_night"));

    if (behavior == "hide")
        return std::make_unique<HideGoal>(speed, PoiType::Bed,
                                          (int32_t) (numberOf(component, "duration", HIDE_DEFAULT_DURATION)
                                                     * TICKS_PER_SECOND));

    if (behavior == "move_indoors" || behavior == "move_outdoors")
        return std::make_unique<MoveIndoorsGoal>(
                behavior == "move_indoors" ? MoveIndoorsGoal::Direction::Indoors : MoveIndoorsGoal::Direction::Outdoors,
                speed, (int32_t) (numberOf(component, "timeout_cooldown", 0.0f) * TICKS_PER_SECOND));

    if (behavior == "celebrate_survive") {
        CelebrateSurviveGoal::Settings settings;
        settings.mDurationTicks = (int32_t) (numberOf(component, "duration", CELEBRATE_DEFAULT_DURATION)
                                             * TICKS_PER_SECOND);
        settings.mFireworksMinTicks = (int32_t) (rangeValue(component, "fireworks_interval", "min",
                                                            CELEBRATE_SURVIVE_DEFAULT_MIN)
                                                 * TICKS_PER_SECOND);
        settings.mFireworksMaxTicks = (int32_t) (rangeValue(component, "fireworks_interval", "max",
                                                            CELEBRATE_SURVIVE_DEFAULT_MAX)
                                                 * TICKS_PER_SECOND);
        settings.mOnEnd = cloneOf(component.get("on_celebration_end_event"));
        return std::make_unique<CelebrateSurviveGoal>(std::move(settings));
    }

    if (behavior == "mingle") {
        MingleGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mDurationTicks = (int32_t) (numberOf(component, "duration", MINGLE_DEFAULT_DURATION)
                                             * TICKS_PER_SECOND);
        settings.mCooldownTicks = (int32_t) (numberOf(component, "cooldown_time", 0.0f) * TICKS_PER_SECOND);
        settings.mMingleDistance = numberOf(component, "mingle_distance", MINGLE_DEFAULT_DISTANCE);
        settings.mPartnerType = stringOf(component, "mingle_partner_type");
        if (settings.mPartnerType.empty())
            settings.mPartnerType = mob.getIdentifier();
        return std::make_unique<MingleGoal>(std::move(settings));
    }

    if (behavior == "play") {
        PlayGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mChanceToStart = numberOf(component, "chance_to_start", 0.0f);
        settings.mFollowDistance = numberOf(component, "follow_distance", PLAY_DEFAULT_FOLLOW_DISTANCE);
        const json::Value *area = component.get("friend_search_area");
        settings.mFriendSearchArea = area != nullptr && area->isArray() && area->mArray.size() >= 3
                                             ? vectorOf(component, "friend_search_area")
                                             : PLAY_DEFAULT_SEARCH_AREA;
        settings.mMaxPlayTicks = (int32_t) (numberOf(component, "max_play_duration_seconds", PLAY_DEFAULT_SECONDS)
                                            * TICKS_PER_SECOND);
        settings.mRandomRange = (int32_t) numberOf(component, "random_pos_search_range", PLAY_DEFAULT_RANGE);
        settings.mRandomHeight = (int32_t) numberOf(component, "random_pos_search_height", PLAY_DEFAULT_HEIGHT);
        const json::Value *friends = component.get("friend_types");
        if (friends != nullptr && friends->isArray()) {
            for (const std::unique_ptr<json::Value> &type: friends->mArray)
                settings.mFriendFilters.push_back(cloneOf(type->get("filters")));
        }
        return std::make_unique<PlayGoal>(std::move(settings));
    }

    if (behavior == "explore_outskirts") {
        ExploreOutskirtsGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mExploreDistance = numberOf(component, "explore_dist", EXPLORE_DEFAULT_DISTANCE);
        settings.mMinDistanceFromTarget = numberOf(component, "min_dist_from_target", EXPLORE_DEFAULT_MIN_DISTANCE);
        settings.mMaxWaitTicks = (int32_t) (numberOf(component, "max_wait_time", EXPLORE_DEFAULT_WAIT_SECONDS)
                                            * TICKS_PER_SECOND);
        return std::make_unique<ExploreOutskirtsGoal>(settings);
    }

    if (behavior == "move_towards_dwelling_restriction")
        return std::make_unique<MoveTowardsDwellingRestrictionGoal>(speed);

    if (behavior == "offer_flower") {
        OfferFlowerGoal::Settings settings;
        settings.mChanceToStart = numberOf(component, "chance_to_start", OFFER_FLOWER_DEFAULT_CHANCE);
        settings.mDurationTicks = (int32_t) (numberOf(component, "max_offer_flower_duration",
                                                      OFFER_FLOWER_DEFAULT_SECONDS)
                                             * TICKS_PER_SECOND);
        const json::Value *area = component.get("search_area");
        settings.mSearchArea = area != nullptr && area->isArray() && area->mArray.size() >= 3
                                       ? vectorOf(component, "search_area")
                                       : OFFER_FLOWER_DEFAULT_AREA;
        settings.mFilters = cloneOf(component.get("filters"));
        return std::make_unique<OfferFlowerGoal>(std::move(settings));
    }

    if (behavior == "take_flower") {
        TakeFlowerGoal::Settings settings;
        settings.mSpeed = numberOf(component, "speed_multiplier", TAKE_FLOWER_DEFAULT_SPEED);
        settings.mMinimumWait = secondsAsTicks(component, "min_wait_time", TAKE_FLOWER_DEFAULT_MIN_WAIT);
        settings.mMaximumWait = secondsAsTicks(component, "max_wait_time", TAKE_FLOWER_DEFAULT_MAX_WAIT);
        const json::Value *area = component.get("search_area");
        settings.mSearchArea = area != nullptr && area->isArray() && area->mArray.size() >= 3
                                       ? vectorOf(component, "search_area")
                                       : OFFER_FLOWER_DEFAULT_AREA;
        settings.mMaxHeadPitch = numberOf(component, "max_rotation_x", TAKE_FLOWER_DEFAULT_ROTATION);
        settings.mMaxHeadYaw = numberOf(component, "max_head_rotation_y", TAKE_FLOWER_DEFAULT_ROTATION);
        settings.mReach = numberOf(component, "min_distance_to_target", TAKE_FLOWER_DEFAULT_DISTANCE);
        settings.mFilters = cloneOf(component.get("filters"));
        settings.mOnTake = cloneOf(component.get("on_take_flower"));
        return std::make_unique<TakeFlowerGoal>(std::move(settings));
    }

    if (behavior == "trade_with_player") {
        const json::Value *filters = component.get("filters");
        return std::make_unique<TradeWithPlayerGoal>(
                filters == nullptr ? nullptr : std::shared_ptr<json::Value>(filters->clone()),
                numberOf(component, "max_distance_from_player", TRADE_DEFAULT_MAX_DISTANCE));
    }

    if (behavior == "work")
        return std::make_unique<WorkGoal>(workSettings(component));

    if (behavior == "look_at_trading_player")
        return std::make_unique<LookAtTradingPlayerGoal>();

    if (behavior == "trade_interest") {
        TradeInterestGoal::Settings settings;
        settings.mRadius = numberOf(component, "within_radius", 0.0f);
        settings.mInterestTicks = secondsAsTicks(component, "interest_time", TRADE_INTEREST_DEFAULT_SECONDS);
        settings.mRemoveItemTicks = secondsAsTicks(component, "remove_item_time", TRADE_INTEREST_DEFAULT_REMOVE_SECONDS);
        settings.mSwitchTicks = secondsAsTicks(component, "carried_item_switch_time",
                                               TRADE_INTEREST_DEFAULT_SWITCH_SECONDS);
        settings.mCooldownTicks = secondsAsTicks(component, "cooldown", TRADE_INTEREST_DEFAULT_COOLDOWN_SECONDS);
        return std::make_unique<TradeInterestGoal>(settings);
    }

    if (behavior == "raid_garden") {
        std::vector<std::string> blocks;
        if (const auto *configured = component.get("blocks"); configured != nullptr && configured->isArray()) {
            for (const auto &block: configured->mArray)
                blocks.push_back(blockName(block->string()));
        }
        if (blocks.empty())
            return nullptr;
        BaseMoveToBlockGoal::Settings move;
        move.mSpeed = speed;
        move.mSearchRange = (int32_t) std::clamp(numberOf(component, "search_range", 0.0f), 0.0f, 32.0f);
        move.mSearchHeight = (int32_t) std::clamp(numberOf(component, "search_height", 1.0f), 1.0f, 16.0f);
        move.mGoalRadius = std::clamp(numberOf(component, "goal_radius", 0.5f), 0.25f, 4.0f);
        move.mTargetYOffset = 0.0f;
        RaidGardenGoal::Timing timing;
        timing.mInitialDelay = secondsToTicks(numberOf(component, "initial_eat_delay", 0.0f));
        timing.mEatDelay = secondsToTicks(numberOf(component, "eat_delay", 2.0f));
        timing.mFullDelay = secondsToTicks(numberOf(component, "full_delay", 100.0f));
        timing.mMaxToEat = (int32_t) numberOf(component, "max_to_eat", 6.0f);
        return std::make_unique<RaidGardenGoal>(move, std::move(blocks), timing);
    }

    if (behavior == "ocelot_sit_on_block") {
        BaseMoveToBlockGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mSearchRange = OCELOT_SIT_SEARCH_RANGE;
        settings.mSearchHeight = OCELOT_SIT_SEARCH_HEIGHT;
        settings.mGoalRadius = OCELOT_SIT_GOAL_RADIUS;
        return std::make_unique<OcelotSitOnBlockGoal>(settings);
    }

    if (behavior == "inspect_bookshelf") {
        BaseMoveToBlockGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mSearchRange = (int32_t) numberOf(component, "search_range", 0.0f);
        settings.mSearchHeight = (int32_t) numberOf(component, "search_height", BOOKSHELF_DEFAULT_HEIGHT);
        settings.mSearchCount = (int32_t) numberOf(component, "search_count", BOOKSHELF_DEFAULT_COUNT);
        settings.mGoalRadius = numberOf(component, "goal_radius", BOOKSHELF_DEFAULT_GOAL_RADIUS);
        settings.mGiveUpTicks = BOOKSHELF_GIVE_UP_TICKS;
        return std::make_unique<InspectBookshelfGoal>(settings);
    }

    if (behavior == "work_composter") {
        WorkComposterGoal::Composting composting;
        composting.mUseBlockMin = (int32_t) numberOf(component, "use_block_min", COMPOSTER_DEFAULT_USE_MIN);
        composting.mUseBlockMax = (int32_t) numberOf(component, "use_block_max", COMPOSTER_DEFAULT_USE_MAX);
        composting.mBlockInteractionMax = (int32_t) numberOf(component, "block_interaction_max",
                                                             COMPOSTER_DEFAULT_INTERACTIONS);
        composting.mItemsPerUseMax =
                (int32_t) numberOf(component, "items_per_use_max", COMPOSTER_DEFAULT_ITEMS_PER_USE);
        composting.mMinItemCount = (int32_t) numberOf(component, "min_item_count", COMPOSTER_DEFAULT_MIN_ITEMS);
        const json::Value *canEmpty = component.get("can_empty_composter");
        composting.mCanEmpty = canEmpty == nullptr || canEmpty->boolean(true);
        const json::Value *canFill = component.get("can_fill_composter");
        composting.mCanFill = canFill == nullptr || canFill->boolean(true);
        return std::make_unique<WorkComposterGoal>(workSettings(component), composting);
    }

    // the game refuses these goals on anything but a villager
    const bool villager = dynamic_cast<const VillagerV2Actor *>(&mob) != nullptr;
    if (behavior == "make_love")
        return villager ? std::make_unique<MakeLoveGoal>() : nullptr;

    if (behavior == "receive_love")
        return villager ? std::make_unique<ReceiveLoveGoal>() : nullptr;

    if (behavior == "share_items") {
        ShareItemsGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mMaxDistance = (int32_t) numberOf(component, "max_dist", (float) SHARE_DEFAULT_MAX_DISTANCE);
        const json::Value *types = component.get("entity_types");
        if (types != nullptr && types->isArray()) {
            for (const std::unique_ptr<json::Value> &type: types->mArray)
                settings.mFilters.push_back(cloneOf(type->get("filters")));
        } else if (types != nullptr) {
            settings.mFilters.push_back(cloneOf(types->get("filters")));
        }
        return std::make_unique<ShareItemsGoal>(std::move(settings));
    }

    if (behavior == "random_search_and_dig") {
        const auto *blocks = component.get("target_blocks");
        if (blocks == nullptr || !blocks->isArray())
            return nullptr;

        BaseMoveToBlockGoal::Settings move;
        move.mSpeed = speed;
        move.mSearchRange = (int32_t) std::clamp(numberOf(component, "search_range_xz", 0.0f), 0.0f, 64.0f);
        move.mSearchHeight = (int32_t) std::clamp(numberOf(component, "search_range_y", 0.0f), 0.0f, 32.0f);
        move.mSearchCount = (int32_t) std::clamp(numberOf(component, "find_valid_position_retries", 1.0f), 1.0f, 32.0f);
        // the game's dig search is its own: each retry tries up to ten positions
        move.mSampleRolls = RandomGroundPosition::DEFAULT_ATTEMPTS;
        move.mGoalRadius = std::clamp(numberOf(component, "goal_radius", 2.0f), 0.25f, 4.0f);
        move.mPathEndRadius = 0.5f;

        SearchAndDigGoal::DigSettings dig;
        for (const auto &block: blocks->mArray) {
            const std::string name = block->string();
            if (!name.empty())
                dig.mBlocks.push_back(name);
        }
        if (dig.mBlocks.empty())
            return nullptr;
        dig.mLootTable = stringOf(component, "item_table");
        dig.mMinDigTicks = std::max(1, secondsToTicks(
                std::clamp(rangeValue(component, "digging_duration_range", "min", 0.0f), 0.0f, 60.0f)));
        dig.mMaxDigTicks = std::max(dig.mMinDigTicks, secondsToTicks(
                std::clamp(rangeValue(component, "digging_duration_range", "max", 0.0f), 0.0f, 60.0f)));
        dig.mDropTick = secondsToTicks(std::clamp(numberOf(component, "spawn_item_after_seconds", 0.0f), 0.0f, 60.0f));
        dig.mDropOffset = std::clamp(numberOf(component, "spawn_item_pos_offset", 0.0f), 0.0f, 8.0f);
        dig.mSearchStarted = cloneOf(component.get("on_searching_start"));
        dig.mSearchFailed = cloneOf(component.get("on_fail_during_searching"));
        dig.mDigStarted = cloneOf(component.get("on_digging_start"));
        dig.mDigFailed = cloneOf(component.get("on_fail_during_digging"));
        dig.mFound = cloneOf(component.get("on_item_found"));
        dig.mSucceeded = cloneOf(component.get("on_success"));
        return std::make_unique<SearchAndDigGoal>(move, std::move(dig), component);
    }

    if (behavior == "harvest_farm_block") {
        BaseMoveToBlockGoal::Settings settings;
        settings.mSpeed = numberOf(component, "speed_multiplier", HARVEST_DEFAULT_SPEED);
        settings.mSearchRange = (int32_t) numberOf(component, "search_range", HARVEST_DEFAULT_RANGE);
        settings.mSearchHeight = (int32_t) numberOf(component, "search_height", HARVEST_DEFAULT_HEIGHT);
        settings.mSearchCount = (int32_t) numberOf(component, "search_count", 0.0f);
        settings.mGoalRadius = numberOf(component, "goal_radius", HARVEST_DEFAULT_GOAL_RADIUS);
        HarvestFarmBlockGoal::Timing timing;
        timing.mMaxTicksBeforeSearch = secondsAsTicks(component, "max_seconds_before_search",
                                                      HARVEST_DEFAULT_SEARCH_SECONDS);
        timing.mSearchCooldownTicks = secondsAsTicks(component, "search_cooldown_max_seconds",
                                                     HARVEST_DEFAULT_COOLDOWN_SECONDS);
        timing.mTicksUntilNewTask = secondsAsTicks(component, "seconds_until_new_task", HARVEST_DEFAULT_TASK_SECONDS);
        return std::make_unique<HarvestFarmBlockGoal>(settings, timing);
    }

    if (behavior == "fertilize_farm_block") {
        BaseMoveToBlockGoal::Settings settings;
        settings.mSpeed = numberOf(component, "speed_multiplier", FERTILIZE_DEFAULT_SPEED);
        settings.mSearchRange = (int32_t) numberOf(component, "search_range", FERTILIZE_DEFAULT_RANGE);
        settings.mSearchHeight = (int32_t) numberOf(component, "search_height", FERTILIZE_DEFAULT_HEIGHT);
        settings.mSearchCount = (int32_t) numberOf(component, "search_count", FERTILIZE_DEFAULT_COUNT);
        settings.mGoalRadius = numberOf(component, "goal_radius", FERTILIZE_DEFAULT_GOAL_RADIUS);
        settings.mGiveUpTicks = FERTILIZE_GIVE_UP_TICKS;
        return std::make_unique<FertilizeFarmBlockGoal>(
                settings, (int32_t) numberOf(component, "max_fertilizer_usage", FERTILIZE_DEFAULT_USES),
                secondsAsTicks(component, "search_cooldown_max_seconds", FERTILIZE_DEFAULT_COOLDOWN_SECONDS));
    }

    if (behavior == "sleep") {
        SleepGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mYOffset = numberOf(component, "sleep_y_offset", SLEEP_DEFAULT_Y_OFFSET);
        settings.mCanSleepWhileRiding = isFlagSet(component, "can_sleep_while_riding");
        settings.mTimeoutTicks = (int32_t) numberOf(component, "timeout_cooldown", 0.0f);
        return std::make_unique<SleepGoal>(settings);
    }

    if (behavior == "pet_sleep_with_owner") {
        PetSleepWithOwnerGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mSearchHeight = (int32_t) numberOf(component, "search_height", PET_SLEEP_DEFAULT_SEARCH_HEIGHT);
        settings.mGoalRadius = numberOf(component, "goal_radius", PET_SLEEP_DEFAULT_GOAL_RADIUS);
        return std::make_unique<PetSleepWithOwnerGoal>(settings);
    }

    if (behavior == "drop_item_for") {
        BaseMoveToBlockGoal::Settings settings;
        settings.mSpeed = speed;
        settings.mSearchRange = (int32_t) numberOf(component, "search_range", 0.0f);
        settings.mSearchHeight = (int32_t) numberOf(component, "search_height", 0.0f);
        settings.mGoalRadius = numberOf(component, "goal_radius", MOVE_TO_BLOCK_DEFAULT_RADIUS);
        DropItemForGoal::Offer offer;
        offer.mCooldownTicks = (int32_t) std::lround(numberOf(component, "cooldown", 0.0f) * TICKS_PER_SECOND);
        offer.mDropChance = numberOf(component, "drop_item_chance", offer.mDropChance);
        offer.mOfferingDistance = numberOf(component, "offering_distance", offer.mOfferingDistance);
        offer.mMinimumTeleportDistance = numberOf(component, "minimum_teleport_distance",
                                                  offer.mMinimumTeleportDistance);
        offer.mPickupDelayTicks = (int32_t) std::lround(numberOf(component, "seconds_before_pickup", 0.0f)
                                                        * TICKS_PER_SECOND);
        offer.mTimeOfDayMin = rangeValue(component, "time_of_day_range", "min", offer.mTimeOfDayMin);
        offer.mTimeOfDayMax = rangeValue(component, "time_of_day_range", "max", offer.mTimeOfDayMax);
        offer.mTargetRange = vectorOf(component, "target_range");
        offer.mTeleportOffset = vectorOf(component, "teleport_offset");
        offer.mEntries = targetEntries(component);
        const json::Value *loot = component.get("loot_table");
        offer.mLootTable = loot == nullptr ? std::string() : loot->string();
        offer.mOnDropAttempt = triggerOf(component, "on_drop_attempt");
        return std::make_unique<DropItemForGoal>(settings, std::move(offer));
    }

    if (behavior == "move_towards_home_restriction")
        return std::make_unique<MoveTowardsHomeRestrictionGoal>(speed, homeRadius(mob));

    if (behavior == "ranged_attack")
        return std::make_unique<RangedAttackGoal>(rangedSettings(mob, component, speed));

    const int32_t timerFlag = timerFlagIndex(behavior);
    if (timerFlag >= 0) {
        // absent: on_end keeps running on interruption as before the field existed
        const json::Value *onEndWhenInterrupted = component.get("trigger_on_end_when_interrupted");
        return std::make_unique<TimerFlagGoal>(
                TIMER_FLAGS[timerFlag], rangeTicks(component, "duration_range", "min", TIMER_FLAG_DEFAULT_DURATION),
                rangeTicks(component, "duration_range", "max", TIMER_FLAG_DEFAULT_DURATION),
                rangeTicks(component, "cooldown_range", "min", TIMER_FLAG_DEFAULT_COOLDOWN),
                rangeTicks(component, "cooldown_range", "max", TIMER_FLAG_DEFAULT_COOLDOWN),
                triggerOf(component, "on_start"), triggerOf(component, "on_end"), controlFlagsOf(component), nullptr,
                // the first start waits for the cooldown too: an armadillo rests 2.5 seconds before it uncurls
                true, onEndWhenInterrupted == nullptr || onEndWhenInterrupted->boolean(true));
    }

    return nullptr;
}
