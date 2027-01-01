#include "World/Actor/Definition/EntityDefinitions.h"

#include "Core/Debug/BedrockLog.h"
#include "Core/Math/MathConstants.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Scripting/BehaviorPackManager.h"
#include "World/Actor/DamageCause.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobEquipment.h"
#include "World/Actor/Movement/PushableByEntity.h"
#include "World/Level/LevelSoundEventIds.h"
#include "EntityDefinitionsJson.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <unordered_map>
#include <utility>

namespace {
    using ComponentId = EntityDefinitions::ComponentId;
    constexpr std::array BUILTIN_NAMES{"minecraft:type_family", "minecraft:inventory", "minecraft:strength",
                                      "minecraft:movement", "minecraft:horse.jump_strength", "minecraft:follow_range",
                                      "minecraft:is_chested", "minecraft:collision_box",
                                      "minecraft:transformation", "minecraft:instant_despawn", "minecraft:spell_effects",
                                      "minecraft:timer", "minecraft:break_blocks", "minecraft:damage_over_time",
                                      "minecraft:scheduler", "minecraft:attack_cooldown", "minecraft:breathable",
                                      "minecraft:is_shaking", "minecraft:burns_in_daylight",
                                      "minecraft:can_stand_on_powder_snow", "minecraft:equippable",
                                      "minecraft:pushable_by_entity", "minecraft:push_through",
                                      "minecraft:entity_sensor", "minecraft:environment_sensor",
                                      "minecraft:hurt_on_condition", "minecraft:target_nearby_sensor",
                                      "minecraft:movement.basic", "minecraft:movement.amphibious",
                                      "minecraft:movement.fly", "minecraft:movement.generic",
                                      "minecraft:movement.hover", "minecraft:movement.jump",
                                      "minecraft:movement.skip", "minecraft:movement.sway",
                                      "minecraft:movement.glide", "minecraft:movement.dolphin",
                                      "minecraft:jump.static",
                                      "minecraft:navigation.generic", "minecraft:navigation.walk",
                                      "minecraft:navigation.swim", "minecraft:navigation.climb",
                                      "minecraft:ageable", "minecraft:breedable", "minecraft:is_baby",
                                      "minecraft:looked_at", "minecraft:variant", "minecraft:mark_variant",
                                      "minecraft:skin_id", "minecraft:spawn_entity",
                                      "minecraft:rideable", "minecraft:mob_effect", "minecraft:teleport",
                                      "minecraft:heartbeat", "minecraft:ambient_sound_interval",
                                      "minecraft:conditional_bandwidth_optimization", "minecraft:item_controllable",
                                      "minecraft:input_ground_controlled", "minecraft:free_camera_controlled",
                                      "minecraft:underwater_movement", "minecraft:flying_speed",
                                      "minecraft:behavior.controlled_by_player", "minecraft:can_power_jump",
                                      "minecraft:dash_action", "minecraft:on_equipment_changed",
                                      "minecraft:trail", "minecraft:scale", "minecraft:scale_by_age",
                                      "minecraft:despawn", "minecraft:angry", "minecraft:home",
                                      "minecraft:persistent", "minecraft:anger_level", "minecraft:drying_out_timer",
                                      "minecraft:inside_block_notifier"};
    static_assert(BUILTIN_NAMES.size() == (size_t) ComponentId::Count);

    struct ComponentIds {
        ComponentIds() {
            for (const char *name: BUILTIN_NAMES)
                intern(name);
        }

        uint32_t intern(std::string_view name) {
            if (const auto found = mIds.find(name); found != mIds.end())
                return found->second;
            mNames.emplace_back(name);
            const auto id = (uint32_t) (mNames.size() - 1);
            mIds.emplace(mNames.back(), id);
            return id;
        }
        // a deque keeps every name in place: the keys of the index point into it
        std::deque<std::string> mNames;
        std::unordered_map<std::string_view, uint32_t> mIds;
    };

    ComponentIds &componentIds() {
        static ComponentIds ids;
        return ids;
    }

    std::map<std::string, std::unique_ptr<json::Value>, std::less<>> packDefinitions;
    std::unordered_map<const json::Value *, EntityDefinitions::FormatVersion> packFormats;

    using CompiledDefinitions = std::unordered_map<const json::Value *, EntityDefinitions::CompiledDefinition>;
    CompiledDefinitions vanillaComponents;
    CompiledDefinitions packComponents;
    std::map<std::string, std::unique_ptr<json::Value>, std::less<>> pluginDefinitions;
    CompiledDefinitions pluginComponents;

    // the fields the game reads under two names, the old one first
    const std::pair<const char *, const char *> OLD_FIELD_NAMES[] = {
            {"allowNameTagRenaming", "allow_name_tag_renaming"},
            {"allowSitting", "allow_sitting"},
            {"alwaysShow", "always_show"},
            {"attemptTemperMod", "attempt_temper_mod"},
            {"autoRejectItems", "auto_reject_items"},
            {"breatheBlocks", "breathe_blocks"},
            {"breathesAir", "breathes_air"},
            {"breathesLava", "breathes_lava"},
            {"breathesSolids", "breathes_solids"},
            {"breathesWater", "breathes_water"},
            {"breedCooldown", "breed_cooldown"},
            {"breedItems", "breed_items"},
            {"causesFire", "causes_fire"},
            {"damagePerHurt", "damage_per_hurt"},
            {"destroyAffectedByGriefing", "destroy_affected_by_griefing"},
            {"extraBabyChance", "extra_baby_chance"},
            {"feedItems", "feed_items"},
            {"fireAffectedByGriefing", "fire_affected_by_griefing"},
            {"fuseLength", "fuse_length"},
            {"fuseLit", "fuse_lit"},
            {"generatesBubbles", "generates_bubbles"},
            {"inhaleTime", "inhale_time"},
            {"maxResistance", "max_resistance"},
            {"maxTemper", "max_temper"},
            {"minTemper", "min_temper"},
            {"nonBreatheBlocks", "non_breathe_blocks"},
            {"replaceItem", "replace_item"},
            {"requireTame", "require_tame"},
            {"suffocateTime", "suffocate_time"},
            {"temperMod", "temper_mod"},
            {"timeBetweenHurt", "time_between_hurt"},
            {"totalSupply", "total_supply"}};

    // leaves only the new names, which is what everything here reads
    void useNewFieldNames(json::Value &value) {
        for (const std::unique_ptr<json::Value> &element: value.mArray)
            useNewFieldNames(*element);
        for (const auto &entry: value.mObject)
            useNewFieldNames(*entry.second);
        for (const auto &[old, current]: OLD_FIELD_NAMES) {
            const auto found = value.mObject.find(old);
            if (found == value.mObject.end() || value.mObject.contains(current))
                continue;
            std::unique_ptr<json::Value> field = std::move(found->second);
            value.mObject.erase(found);
            std::erase(value.mKeys, old);
            value.set(current, std::move(field));
        }
    }

    // the events are left alone: their names are the pack's own
    void useNewFieldNamesIn(json::Value &definition) {
        for (const char *part: {"components", "component_groups"}) {
            const auto found = definition.mObject.find(part);
            if (found != definition.mObject.end())
                useNewFieldNames(*found->second);
        }
    }

    std::optional<float> number(const json::Value *value) {
        return value != nullptr && value->isNumber() ? std::optional<float>((float) value->number()) : std::nullopt;
    }

    std::shared_ptr<const EntityDefinitions::Timer> compileTimer(const json::Value &data) {
        auto timer = std::make_shared<EntityDefinitions::Timer>();
        timer->mTrigger = data.get("time_down_event");
        if (const auto *looping = data.get("looping"))
            timer->mLooping = looping->boolean(true);

        const auto *choices = data.get("random_time_choices");
        if (choices != nullptr && choices->isArray() && !choices->mArray.empty()) {
            timer->mChoices.reserve(choices->mArray.size());
            int64_t weightSum = 0;
            for (const auto &choice: choices->mArray) {
                const auto *weight = choice->get("weight");
                const double amount = weight == nullptr ? 1.0 : weight->number(1.0);
                if (amount > 0.0)
                    weightSum += amount >= (double) INT32_MAX + 1.0 ? 1 : (int32_t) amount;
                timer->mChoices.push_back({weightSum, number(choice->get("value")).value_or(0.0f)});
            }
            return timer;
        }

        const auto *time = data.get("time");
        timer->mMinimumSeconds = number(time).value_or(0.0f);
        timer->mMaximumSeconds = timer->mMinimumSeconds;
        if (time != nullptr && time->isObject()) {
            timer->mMinimumSeconds = number(time->get("min")).value_or(0.0f);
            timer->mMaximumSeconds = number(time->get("max")).value_or(timer->mMinimumSeconds);
        } else if (time != nullptr && time->isArray() && !time->mArray.empty()) {
            const auto *randomInterval = data.get("randomInterval");
            timer->mMinimumSeconds = number(time->mArray.front().get()).value_or(0.0f);
            timer->mMaximumSeconds = randomInterval == nullptr || randomInterval->boolean(true)
                                     ? number(time->mArray.back().get()).value_or(0.0f) : timer->mMinimumSeconds;
        }
        return timer;
    }

    bool boolean(const json::Value *value, bool fallback) {
        return value == nullptr ? fallback : value->boolean(fallback);
    }

    EntityDefinitions::MovementControl::Kind movementKind(ComponentId id) {
        using Kind = EntityDefinitions::MovementControl::Kind;
        switch (id) {
            case ComponentId::MovementGeneric:
                return Kind::Generic;
            case ComponentId::MovementSway:
                return Kind::Sway;
            case ComponentId::MovementSkip:
                return Kind::Skip;
            case ComponentId::MovementJump:
                return Kind::Jump;
            case ComponentId::MovementGlide:
                return Kind::Glide;
            case ComponentId::MovementFly:
                return Kind::Fly;
            case ComponentId::MovementHover:
                return Kind::Hover;
            case ComponentId::MovementAmphibious:
                return Kind::Amphibious;
            case ComponentId::MovementDolphin:
                return Kind::Dolphin;
            default:
                return Kind::Basic;
        }
    }

    // a number, two numbers, or a range whose keys changed with the format
    void compileJumpDelay(const json::Value *delay, EntityDefinitions::MovementControl &movement) {
        if (delay == nullptr)
            return;

        float &minimum = movement.mMinimumJumpDelay;
        float &maximum = movement.mMaximumJumpDelay;
        if (delay->isObject()) {
            const auto *least = delay->get("min");
            const auto *most = delay->get("max");
            minimum = number(least != nullptr ? least : delay->get("range_min")).value_or(0.0f);
            maximum = number(most != nullptr ? most : delay->get("range_max")).value_or(0.0f);
        } else if (delay->isArray()) {
            if (delay->mArray.size() != 2)
                return;
            minimum = number(delay->mArray[0].get()).value_or(0.0f);
            maximum = number(delay->mArray[1].get()).value_or(0.0f);
        } else {
            minimum = maximum = number(delay).value_or(0.0f);
        }
        if (minimum > maximum)
            std::swap(minimum, maximum);
    }

    int32_t truncatedCount(const json::Value *value, int32_t fallback) {
        const float count = number(value).value_or((float) fallback);
        return std::isnan(count) ? fallback
                                 : (int32_t) std::clamp((double) count, (double) INT32_MIN, (double) INT32_MAX);
    }

    EntityDefinitions::EntitySensor compileEntitySensor(const json::Value &data) {
        constexpr float DEFAULT_RANGE = 10.0f;
        EntityDefinitions::EntitySensor sensor;
        sensor.mPlayersOnly = boolean(data.get("find_players_only"), false);
        sensor.mRelativeRange = boolean(data.get("relative_range"), true);

        const auto add = [&](const json::Value &subsensor, const char *rangeKey) {
            float horizontal = DEFAULT_RANGE;
            float vertical = DEFAULT_RANGE;
            if (const auto *range = subsensor.get(rangeKey)) {
                if (range->isArray() && range->mArray.size() >= 2) {
                    horizontal = number(range->mArray[0].get()).value_or(DEFAULT_RANGE);
                    vertical = number(range->mArray[1].get()).value_or(DEFAULT_RANGE);
                } else {
                    horizontal = number(range).value_or(DEFAULT_RANGE);
                    vertical = horizontal;
                }
            }

            const auto *event = subsensor.get("event");
            sensor.mSubsensors.push_back({
                horizontal, vertical, number(subsensor.get("y_offset")).value_or(0.0f),
                truncatedCount(subsensor.get("minimum_count"), 1), truncatedCount(subsensor.get("maximum_count"), -1),
                number(subsensor.get("cooldown")).value_or(-1.0f),
                event == nullptr ? std::nullopt : std::optional(event->string()),
                EntityFilter::compile(subsensor.get("event_filters")), boolean(subsensor.get("require_all"), false)});
        };

        const auto *subsensors = data.get("subsensors");
        if (subsensors == nullptr) {
            // the older formats: the component is its only subsensor
            sensor.mFiresForNobody = false;
            add(data, "sensor_range");
            return sensor;
        }
        if (!subsensors->isArray())
            return sensor;

        sensor.mSubsensors.reserve(subsensors->mArray.size());
        for (const auto &subsensor: subsensors->mArray)
            add(*subsensor, "range");
        return sensor;
    }

    EntityDefinitions::Breedable::Environment compileEnvironment(const json::Value &data) {
        EntityDefinitions::Breedable::Environment environment;
        const auto addBlock = [&environment](const json::Value &block) {
            BlockPlacementFilter::Match match;
            if (BlockPlacementFilter::parseMatch(block, "minecraft:breedable", match))
                environment.mBlocks.push_back(std::move(match));
        };
        const auto *blocks = data.get("blocks");
        if (blocks != nullptr && blocks->isArray()) {
            for (const auto &block: blocks->mArray)
                addBlock(*block);
        } else if (blocks != nullptr) {
            addBlock(*blocks);
        }
        environment.mCount = truncatedCount(data.get("count"), 0);
        environment.mRadius = number(data.get("radius")).value_or(0.0f);
        return environment;
    }

    std::shared_ptr<const EntityDefinitions::Breedable> compileBreedable(const json::Value &data) {
        constexpr float DEFAULT_COOLDOWN_SECONDS = 60.0f;
        constexpr float TICKS_PER_SECOND = 20.0f;
        auto breedable = std::make_shared<EntityDefinitions::Breedable>();
        breedable->mBreedItems = BehaviorItems(data.get("breed_items"));
        breedable->mRequireTame = boolean(data.get("require_tame"), false);
        breedable->mRequireFullHealth = boolean(data.get("require_full_health"), false);
        breedable->mAllowSitting = boolean(data.get("allow_sitting"), false);
        breedable->mCausesPregnancy = boolean(data.get("causes_pregnancy"), false);
        breedable->mCooldownTicks = (int32_t) (number(data.get("breed_cooldown")).value_or(DEFAULT_COOLDOWN_SECONDS)
                                               * TICKS_PER_SECOND);
        breedable->mExtraBabyChance = number(data.get("extra_baby_chance")).value_or(0.0f);
        breedable->mLoveFilter = EntityFilter::compile(data.get("love_filters"));
        if (const auto *environments = data.get("environment_requirements")) {
            if (environments->isArray()) {
                for (const auto &environment: environments->mArray)
                    breedable->mEnvironments.push_back(compileEnvironment(*environment));
            } else {
                breedable->mEnvironments.push_back(compileEnvironment(*environments));
            }
        }

        const auto *breedsWith = data.get("breeds_with");
        if (breedsWith == nullptr)
            return breedable;

        breedable->mHasMateRules = true;
        const auto addMate = [&breedable](std::string type, const json::Value &entry) {
            const auto *baby = entry.get("baby_type");
            const auto *event = entry.get("breed_event");
            breedable->mMates.try_emplace(std::move(type), EntityDefinitions::Breedable::Mate{
                baby != nullptr && baby->isString() ? std::optional(baby->mString) : std::nullopt,
                event != nullptr ? event : &entry});
        };

        if (breedsWith->isArray()) {
            for (const auto &entry: breedsWith->mArray) {
                if (const auto *mate = entry->get("mate_type"))
                    addMate(mate->string(), *entry);
            }
        } else if (const auto *mate = breedsWith->get("mate_type")) {
            addMate(mate->string(), *breedsWith);
        } else {
            for (const auto &type: breedsWith->mKeys)
                addMate(type, *breedsWith->get(type));
        }
        return breedable;
    }

    EntityDefinitions::LookedAt compileLookedAt(const json::Value &data) {
        constexpr float DEFAULT_SEARCH_RADIUS = 10.0f;
        constexpr float DEFAULT_FIELD_OF_VIEW = 26.0f;
        constexpr float HEAD_HEIGHT_RATIO = 0.85f;
        constexpr float BODY_HEIGHT_RATIO = 0.5f;
        constexpr float TICKS_PER_SECOND = 20.0f;

        EntityDefinitions::LookedAt sensor;
        sensor.mRadius = number(data.get("search_radius")).value_or(DEFAULT_SEARCH_RADIUS);
        sensor.mRadiusSquared = sensor.mRadius * sensor.mRadius;
        const float halfAngle = number(data.get("field_of_view")).value_or(DEFAULT_FIELD_OF_VIEW) * 0.5f
                                * MathConstants::DEGREES_TO_RADIANS_F;
        sensor.mTolerance = 1.0f - std::cos(halfAngle);
        sensor.mScaleByDistance = boolean(data.get("scale_fov_by_distance"), true);
        sensor.mPlayersOnly = boolean(data.get("find_players_only"), false);
        if (const auto *cooldown = data.get("looked_at_cooldown")) {
            const bool range = cooldown->isArray() && cooldown->mArray.size() >= 2;
            sensor.mMinimumCooldown = number(range ? cooldown->mArray[0].get() : cooldown).value_or(0.0f);
            sensor.mMaximumCooldown = number(range ? cooldown->mArray[1].get() : cooldown).value_or(0.0f);
        }
        sensor.mMinimumTicks = (int32_t) (number(data.get("min_looked_at_duration")).value_or(0.0f)
                                          * TICKS_PER_SECOND);
        sensor.mFilter = EntityFilter::compile(data.get("filters"));
        sensor.mLookedAtEvent = data.get("looked_at_event");
        sensor.mNotLookedAtEvent = data.get("not_looked_at_event");

        using SetTarget = EntityDefinitions::LookedAt::SetTarget;
        if (const auto *target = data.get("set_target")) {
            const std::string mode = target->string();
            // a boolean in the older formats
            if (mode == "never" || !target->boolean(true))
                sensor.mSetTarget = SetTarget::Never;
            else if (mode == "once_and_keep_scanning")
                sensor.mSetTarget = SetTarget::IfNone;
        }

        const auto *locations = data.get("look_at_locations");
        if (locations != nullptr && locations->isArray()) {
            sensor.mLocations.reserve(locations->mArray.size());
            for (const auto &entry: locations->mArray) {
                const auto *location = entry->isString() ? entry.get() : entry->get("location");
                const std::string name = location == nullptr ? std::string() : location->string();
                const float ratio = name == "feet" ? 0.0f : name == "body" ? BODY_HEIGHT_RATIO : HEAD_HEIGHT_RATIO;
                const float offset = entry->isObject()
                                             ? number(entry->get("vertical_offset")).value_or(0.0f) : 0.0f;
                sensor.mLocations.push_back({ratio, offset});
            }
        }
        if (sensor.mLocations.empty())
            sensor.mLocations.push_back({HEAD_HEIGHT_RATIO, 0.0f});
        return sensor;
    }

    EntityDefinitions::SpawnEntity compileSpawnEntity(const json::Value &data) {
        constexpr float TICKS_PER_SECOND = 20.0f;
        const auto textOf = [](const json::Value &entry, const char *key, const char *fallback) {
            const auto *value = entry.get(key);
            return value == nullptr ? std::string(fallback) : value->string();
        };
        const auto compileEntry = [&](const json::Value &data) {
            EntityDefinitions::SpawnEntity::Entry entry;
            entry.mEntity = textOf(data, "spawn_entity", "");
            if (entry.mEntity.empty()) {
                entry.mItem = textOf(data, "spawn_item", "egg");
                entry.mItemEvent = data.get("spawn_item_event");
            } else {
                if (entry.mEntity.find(':') == std::string::npos)
                    entry.mEntity.insert(0, "minecraft:");
                entry.mSpawnEvent = textOf(data, "spawn_event", "minecraft:entity_born");
            }

            entry.mSound = textOf(data, "spawn_sound", LevelSoundEvent::PLOP);
            entry.mFilter = EntityFilter::compile(data.get("filters"));
            entry.mMinimumWait = (int32_t) std::lround(number(data.get("min_wait_time")).value_or(300.0f)
                                                      * TICKS_PER_SECOND);
            entry.mMaximumWait = (int32_t) std::lround(number(data.get("max_wait_time")).value_or(600.0f)
                                                      * TICKS_PER_SECOND);
            if (const auto *count = data.get("num_to_spawn"))
                entry.mCount = std::max(1, count->integer(1));
            entry.mSingleUse = boolean(data.get("single_use"), false);
            entry.mBorn = textOf(data, "spawn_method", "born") == "born";
            entry.mLeashed = boolean(data.get("should_leash"), false);
            return entry;
        };

        EntityDefinitions::SpawnEntity settings;
        if (const auto *list = data.get("entities")) {
            if (list->isArray()) {
                settings.mEntries.reserve(list->mArray.size());
                for (const auto &entry: list->mArray)
                    settings.mEntries.push_back(compileEntry(*entry));
            } else {
                settings.mEntries.push_back(compileEntry(*list));
            }
        }
        return settings;
    }

    EntityDefinitions::Rideable::Seat compileSeat(const json::Value &seat) {
        EntityDefinitions::Rideable::Seat result;
        if (const auto *position = seat.get("position");
            position != nullptr && position->isArray() && position->mArray.size() >= 3) {
            result.mPosition.emplace(number(position->mArray[0].get()).value_or(0.0f),
                                     number(position->mArray[1].get()).value_or(0.0f),
                                     number(position->mArray[2].get()).value_or(0.0f));
        }

        result.mMinimumRiders = truncatedCount(seat.get("min_rider_count"), 0);
        const auto *maximum = seat.get("max_rider_count");
        if (const auto count = number(maximum); count && !std::isnan(*count))
            result.mMaximumRiders = truncatedCount(maximum, 0);
        result.mRotationLimit = number(seat.get("lock_rider_rotation"));
        if (const auto *rotation = seat.get("rotate_rider_by"); rotation != nullptr && rotation->isString())
            result.mRotationExpression = rotation->mString;
        else
            result.mRotation = number(rotation);
        result.mCameraRadius = number(seat.get("third_person_camera_radius"));
        result.mCameraSmoothing = number(seat.get("camera_relax_distance_smoothing"));
        return result;
    }

    std::shared_ptr<const EntityDefinitions::Trail> compileTrail(const json::Value &data) {
        using Trail = EntityDefinitions::Trail;
        auto trail = std::make_shared<Trail>();
        if (const auto *block = data.get("block_type"); block != nullptr && block->isString())
            trail->mBlock = block->mString.find(':') == std::string::npos ? "minecraft:" + block->mString
                                                                          : block->mString;

        // the names before format 1.26.70; the fields added since keep their defaults, the old behaviour
        const auto *filter = data.get("placement_filter");
        trail->mFilter = EntityFilter::compile(filter != nullptr ? filter : data.get("spawn_filter"));
        const auto *offset = data.get("offset");
        if (offset == nullptr)
            offset = data.get("spawn_offset");
        if (offset != nullptr && offset->isArray() && offset->mArray.size() >= 3) {
            trail->mOffset = Vector3f(number(offset->mArray[0].get()).value_or(0.0f),
                                      number(offset->mArray[1].get()).value_or(0.0f),
                                      number(offset->mArray[2].get()).value_or(0.0f));
        }

        if (const auto *shape = data.get("shape"); shape != nullptr && shape->isString()) {
            if (shape->mString == "square")
                trail->mShape = Trail::Shape::Square;
            else if (shape->mString == "circle")
                trail->mShape = Trail::Shape::Circle;
        }
        trail->mExtent = truncatedCount(data.get("extent"), 0);
        if (const auto *checks = data.get("placement_checks"); checks != nullptr && checks->isString()) {
            if (checks->mString == "none")
                trail->mChecks = Trail::Checks::None;
            else if (checks->mString == "standard")
                trail->mChecks = Trail::Checks::Standard;
        }
        trail->mOnlyOnBlockChange = boolean(data.get("place_only_on_block_position_change"), false);

        const auto *conditions = data.get("placement_conditions");
        if (conditions == nullptr || !conditions->isArray()) {
            Trail::Condition air;
            air.mBlocks.push_back({"minecraft:air", {}, {}, false});
            trail->mConditions.push_back(std::move(air));
            return trail;
        }
        const std::string owner = "minecraft:trail";
        for (const auto &entry: conditions->mArray) {
            Trail::Condition condition;
            condition.mYOffset = truncatedCount(entry->get("y_offset"), 0);
            if (const auto *blocks = entry->get("block_types"); blocks != nullptr && blocks->isArray()) {
                for (const auto &block: blocks->mArray) {
                    BlockPlacementFilter::Match match;
                    if (BlockPlacementFilter::parseMatch(*block, owner, match))
                        condition.mBlocks.push_back(std::move(match));
                }
            }
            trail->mConditions.push_back(std::move(condition));
        }
        return trail;
    }

    EntityDefinitions::Despawn compileDespawn(const json::Value &data) {
        constexpr int32_t TICKS_PER_SECOND = 20;
        EntityDefinitions::Despawn despawn;
        despawn.mFilter = EntityFilter::compile(data.get("filters"));
        despawn.mFromInactivity = boolean(data.get("despawn_from_inactivity"), true);
        despawn.mFromChance = boolean(data.get("despawn_from_chance"), true);
        despawn.mFromSimulationEdge = boolean(data.get("despawn_from_simulation_edge"), true);
        despawn.mRemovesChildren = boolean(data.get("remove_child_entities"), false);
        const int32_t seconds = truncatedCount(data.get("min_range_inactivity_timer"), 30);
        despawn.mInactivityTicks = std::clamp(seconds, 0, INT32_MAX / TICKS_PER_SECOND) * TICKS_PER_SECOND;
        despawn.mRandomChance = std::max(0, truncatedCount(data.get("min_range_random_chance"), 800));
        if (const auto *distance = data.get("despawn_from_distance")) {
            despawn.mFromDistance = true;
            despawn.mMinimumDistance = (float) truncatedCount(distance->get("min_distance"), 32);
            despawn.mMaximumDistance = (float) truncatedCount(distance->get("max_distance"), 128);
        }
        return despawn;
    }

    std::shared_ptr<const EntityDefinitions::Angry> compileAngry(const json::Value &data) {
        // the older packs, and a few of the game's own files, write the names in camel case
        const auto field = [&data](const char *name, const char *olderName) {
            const auto *value = data.get(name);
            return value != nullptr ? value : data.get(olderName);
        };
        auto angry = std::make_shared<EntityDefinitions::Angry>();
        angry->mDuration = truncatedCount(data.get("duration"), angry->mDuration);
        angry->mDurationDelta = truncatedCount(field("duration_delta", "durationDelta"), 0);
        angry->mBroadcastRange = truncatedCount(field("broadcast_range", "broadcastRange"), angry->mBroadcastRange);
        angry->mBroadcasts = boolean(field("broadcast_anger", "broadcastAnger"), false);
        angry->mBroadcastsOnAttack = boolean(data.get("broadcast_anger_on_attack"), false);
        angry->mBroadcastsWhenAttacked = boolean(data.get("broadcast_anger_on_being_attacked"), false);
        angry->mBroadcastsWhenDying = boolean(field("broadcast_anger_when_dying", "broadcastAngerWhenDying"), true);
        if (const auto *targets = data.get("broadcast_targets"); targets != nullptr && targets->isArray()) {
            for (const auto &family: targets->mArray)
                angry->mBroadcastTargets.push_back(family->string());
        }
        angry->mFilter = EntityFilter::compile(data.get("filters"));
        angry->mBroadcastFilter = EntityFilter::compile(field("broadcast_filters", "broadcastFilters"));
        angry->mCalmEvent = data.get("calm_event");
        if (const auto *sound = field("angry_sound", "angrySound"))
            angry->mSound = sound->string();
        if (const auto *interval = field("sound_interval", "soundInterval")) {
            const auto *least = interval->isObject() ? interval->get("range_min") : interval;
            const auto *most = interval->isObject() ? interval->get("range_max") : interval;
            angry->mMinimumSoundSeconds = number(least).value_or(0.0f);
            angry->mMaximumSoundSeconds = number(most).value_or(angry->mMinimumSoundSeconds);
        }
        return angry;
    }

    BandwidthOptimization::Values bandwidthValues(const json::Value &section) {
        BandwidthOptimization::Values values;
        values.mMaxOptimizedDistance = number(section.get("max_optimized_distance")).value_or(
                values.mMaxOptimizedDistance);
        if (const auto *dropped = section.get("max_dropped_ticks")) {
            const double ticks = dropped->number((double) values.mMaxDroppedTicks);
            constexpr double EXCLUSIVE_MAX = -(double) INT64_MIN;
            if (ticks >= (double) INT64_MIN && ticks < EXCLUSIVE_MAX)
                values.mMaxDroppedTicks = (int64_t) ticks;
        }
        values.mUseMotionPredictionHints = boolean(section.get("use_motion_prediction_hints"), false);
        return values;
    }

    EntityDefinitions::Component compileComponent(uint32_t id, const json::Value &data) {
        EntityDefinitions::Component result{id, &data, {}};
        switch ((ComponentId) id) {
            case ComponentId::TypeFamily: {
                auto &families = result.mFields.emplace<std::vector<std::string>>();
                if (const auto *list = data.get("family")) {
                    families.reserve(list->mArray.size());
                    for (const auto &value: list->mArray)
                        families.push_back(value->string());
                }
                break;
            }
            case ComponentId::Inventory: {
                const auto *type = data.get("container_type");
                EntityDefinitions::Inventory inventory;
                inventory.mSize = number(data.get("inventory_size")).value_or(inventory.mSize);
                inventory.mSlotsPerStrength =
                        number(data.get("additional_slots_per_strength")).value_or(inventory.mSlotsPerStrength);
                inventory.mMount = type != nullptr && type->string() == "horse";
                result.mFields = inventory;
                break;
            }
            case ComponentId::Equippable: {
                constexpr int32_t BODY_SLOT = 1;
                auto &entries = result.mFields.emplace<EntityDefinitions::Equippable>().mSlots;
                if (const auto *slots = data.get("slots"); slots != nullptr && slots->isArray()) {
                    entries.reserve(slots->mArray.size());
                    for (const auto &slot: slots->mArray) {
                        const auto *number = slot->get("slot");
                        const auto *accepted = slot->get("accepted_items");
                        entries.push_back({number != nullptr && number->integer(-1) == BODY_SLOT,
                            accepted == nullptr ? std::nullopt : std::optional<BehaviorItems>(std::in_place, accepted),
                            slot->get("on_equip"), slot->get("on_unequip")});
                    }
                }
                break;
            }
            case ComponentId::Ageable: {
                constexpr float DEFAULT_SECONDS = 1200.0f;
                constexpr float TICKS_PER_SECOND = 20.0f;
                const auto *feed = data.get("feed_items");
                result.mFields = EntityDefinitions::Ageable{
                    number(data.get("duration")).value_or(DEFAULT_SECONDS) * TICKS_PER_SECOND,
                    data.get("grow_up"), feed == nullptr ? nullptr : std::make_shared<const BehaviorItems>(feed)};
                break;
            }
            case ComponentId::Breedable:
                result.mFields = compileBreedable(data);
                break;
            case ComponentId::ItemControllable:
                result.mFields = EntityDefinitions::ItemControllable{BehaviorItems(data.get("control_items"))};
                break;
            case ComponentId::FreeCameraControlled: {
                auto &camera = result.mFields.emplace<EntityDefinitions::FreeCameraControl>();
                camera.mStrafeModifier = number(data.get("strafe_speed_modifier")).value_or(camera.mStrafeModifier);
                camera.mBackwardsModifier =
                        number(data.get("backwards_movement_modifier")).value_or(camera.mBackwardsModifier);
                break;
            }
            case ComponentId::FlyingSpeed:
            case ComponentId::UnderwaterMovement:
                result.mFields.emplace<EntityDefinitions::NumericValue>().mValue = number(data.get("value"));
                break;
            case ComponentId::ControlledByPlayer: {
                auto &control = result.mFields.emplace<EntityDefinitions::ControlledByPlayer>();
                control.mMountSpeedMultiplier =
                        number(data.get("mount_speed_multiplier")).value_or(control.mMountSpeedMultiplier);
                control.mFractionalRotation =
                        number(data.get("fractional_rotation")).value_or(control.mFractionalRotation);
                control.mFractionalRotationLimit =
                        number(data.get("fractional_rotation_limit")).value_or(control.mFractionalRotationLimit);
                break;
            }
            case ComponentId::DashAction: {
                auto &dash = result.mFields.emplace<EntityDefinitions::DashAction>();
                dash.mHorizontalMomentum = number(data.get("horizontal_momentum")).value_or(dash.mHorizontalMomentum);
                dash.mVerticalMomentum = number(data.get("vertical_momentum")).value_or(dash.mVerticalMomentum);
                dash.mCooldownSeconds = std::max(0.0f, number(data.get("cooldown_time")).value_or(dash.mCooldownSeconds));
                dash.mCanDashUnderwater = boolean(data.get("can_dash_underwater"), false);
                if (const auto *value = data.get("direction")) {
                    using Direction = EntityDefinitions::DashAction::Direction;
                    const auto direction = value->string();
                    if (direction == "passenger")
                        dash.mDirection = Direction::Passenger;
                    else if (direction != "entity")
                        // Unrecognized directions use the rider's yaw with zero pitch.
                        dash.mDirection = Direction::PassengerYawOnly;
                }
                break;
            }
            case ComponentId::Rideable:
                result.mFields = EntityDefinitions::compileRideable(data);
                break;
            case ComponentId::Trail:
                result.mFields = compileTrail(data);
                break;
            case ComponentId::Despawn:
                result.mFields = compileDespawn(data);
                break;
            case ComponentId::Angry:
                result.mFields = compileAngry(data);
                break;
            case ComponentId::DryingOutTimer: {
                constexpr float TICKS_PER_SECOND = 20.0f;
                auto &timer = result.mFields.emplace<EntityDefinitions::DryingOutTimer>();
                timer.mTotalTicks = (int32_t) (number(data.get("total_time")).value_or(0.0f) * TICKS_PER_SECOND);
                timer.mRefillTicks =
                        (int32_t) (number(data.get("water_bottle_refill_time")).value_or(0.0f) * TICKS_PER_SECOND);
                timer.mDriedOutEvent = data.get("dried_out_event");
                timer.mRecoverEvent = data.get("recover_after_dried_out_event");
                timer.mStoppedEvent = data.get("stopped_drying_out_event");
                break;
            }
            case ComponentId::InsideBlockNotifier: {
                auto &entries = result.mFields.emplace<EntityDefinitions::InsideBlockNotifier>().mEntries;
                if (const auto *list = data.get("block_list"); list != nullptr && list->isArray()) {
                    for (const auto &entry: list->mArray) {
                        const auto *block = entry->get("block");
                        BlockPlacementFilter::Match match;
                        if (block != nullptr
                            && BlockPlacementFilter::parseMatch(*block, "minecraft:inside_block_notifier", match))
                            entries.push_back({std::move(match), entry->get("entered_block_event"),
                                               entry->get("exited_block_event")});
                    }
                }
                break;
            }
            case ComponentId::Home: {
                auto &blocks = result.mFields.emplace<EntityDefinitions::Home>().mBlocks;
                if (const auto *list = data.get("home_block_list"); list != nullptr && list->isArray()) {
                    for (const auto &block: list->mArray) {
                        const std::string name = block->string();
                        blocks.push_back(name.find(':') == std::string::npos ? "minecraft:" + name : name);
                    }
                }
                break;
            }
            case ComponentId::OnEquipmentChanged: {
                auto &events = result.mFields.emplace<EntityDefinitions::OnEquipmentChanged>();
                if (const auto *slots = data.get("slots"); slots != nullptr && slots->isArray()) {
                    events.reserve(slots->mArray.size());
                    for (const auto &slot: slots->mArray) {
                        const auto *name = slot->get("slot");
                        const int index = name == nullptr ? -1 : MobEquipment::slotIndexOf(name->string());
                        if (index >= 0 && index < MobEquipment::SLOT_COUNT)
                            events.push_back({index, slot->get("on_equip"), slot->get("on_unequip")});
                    }
                }
                break;
            }
            case ComponentId::Strength:
                result.mFields = EntityDefinitions::Strength{number(data.get("value")).value_or(0.0f),
                    number(data.get("max")).value_or(5.0f)};
                break;
            case ComponentId::CollisionBox:
                result.mFields = EntityDefinitions::CollisionBox{number(data.get("width")), number(data.get("height"))};
                break;
            case ComponentId::Timer:
                result.mFields = compileTimer(data);
                break;
            case ComponentId::AttackCooldown: {
                auto &cooldown = result.mFields.emplace<EntityDefinitions::AttackCooldown>();
                cooldown.mTrigger = data.get("attack_cooldown_complete_event");
                const auto *time = data.get("attack_cooldown_time");
                if (time != nullptr && time->isArray() && !time->mArray.empty()) {
                    cooldown.mMinimumSeconds = number(time->mArray.front().get()).value_or(0.0f);
                    cooldown.mMaximumSeconds =
                            number(time->mArray.back().get()).value_or(cooldown.mMinimumSeconds);
                } else {
                    cooldown.mMinimumSeconds = number(time).value_or(0.0f);
                    cooldown.mMaximumSeconds = cooldown.mMinimumSeconds;
                }
                break;
            }
            case ComponentId::Scheduler: {
                auto &scheduler = result.mFields.emplace<EntityDefinitions::Scheduler>();
                if (const auto *events = data.get("scheduled_events"); events != nullptr && events->isArray()) {
                    scheduler.reserve(events->mArray.size());
                    for (const auto &entry: events->mArray)
                        scheduler.push_back({entry.get(), EntityFilter::compile(entry->get("filters"))});
                }
                break;
            }
            case ComponentId::EffectAura: {
                constexpr float TICKS_PER_SECOND = 20.0f;
                auto &aura = result.mFields.emplace<EntityDefinitions::EffectAura>();
                const auto *name = data.get("mob_effect");
                MobEffectId effect;
                if (name == nullptr || !parseMobEffect(name->string(), effect))
                    break;

                aura.mEffect = effect;
                aura.mRange = number(data.get("effect_range")).value_or(0.2f);
                aura.mCooldown = (int64_t) std::lround(number(data.get("cooldown_time")).value_or(0.0f)
                                                       * TICKS_PER_SECOND);
                aura.mDuration = (int32_t) std::lround(number(data.get("effect_time")).value_or(10.0f)
                                                       * TICKS_PER_SECOND);
                aura.mAmbient = boolean(data.get("ambient"), false);
                aura.mFilter = EntityFilter::compile(data.get("entity_filter"));
                break;
            }
            case ComponentId::Heartbeat: {
                const auto *interval = data.get("interval");
                result.mFields = EntityDefinitions::Heartbeat{
                    interval == nullptr ? std::string("1.00")
                    : interval->isString() ? interval->string() : std::to_string(interval->number(1.0))};
                break;
            }
            case ComponentId::AmbientSoundInterval: {
                constexpr float TICKS_PER_SECOND = 20.0f;
                auto &ambient = result.mFields.emplace<EntityDefinitions::AmbientSoundInterval>();
                ambient.mSeconds = number(data.get("value")).value_or(ambient.mSeconds);
                ambient.mRange = number(data.get("range")).value_or(ambient.mRange);
                // The client waits at least one second. Leave room for the tick after this interval.
                ambient.mIntervalTicks = (int32_t) std::clamp(
                        (double) (ambient.mSeconds * TICKS_PER_SECOND), 20.0, (double) INT32_MAX - 1.0);
                if (const auto *name = data.get("event_name"))
                    ambient.mName = name->string();
                if (const auto *events = data.get("event_names"); events != nullptr && events->isArray()) {
                    ambient.mEvents.reserve(events->mArray.size());
                    for (const auto &entry: events->mArray) {
                        const auto *condition = entry->get("condition");
                        const auto *name = entry->get("event_name");
                        if (condition != nullptr && name != nullptr)
                            ambient.mEvents.push_back({condition->string(), name->string()});
                    }
                }
                break;
            }
            case ComponentId::BandwidthOptimization: {
                auto &settings = result.mFields.emplace<EntityDefinitions::BandwidthSettings>();
                if (const auto *defaults = data.get("default_values"))
                    settings.mDefaults = bandwidthValues(*defaults);
                if (const auto *rules = data.get("conditional_values"); rules != nullptr && rules->isArray()) {
                    settings.mRules.reserve(rules->mArray.size());
                    for (const auto &entry: rules->mArray) {
                        settings.mRules.push_back({bandwidthValues(*entry),
                                                  EntityFilter::compile(entry->get("conditional_values"))});
                    }
                }
                break;
            }
            case ComponentId::Teleport: {
                constexpr float TICKS_PER_SECOND = 20.0f;
                auto &teleport = result.mFields.emplace<EntityDefinitions::Teleport>();
                const float distance = number(data.get("target_distance")).value_or(16.0f);
                teleport.mTargetDistanceSquared = distance * distance;
                teleport.mTargetChance = number(data.get("target_teleport_chance")).value_or(1.0f);
                teleport.mLightChance = number(data.get("light_teleport_chance")).value_or(0.01f);
                teleport.mDarkChance = number(data.get("dark_teleport_chance")).value_or(0.01f);
                teleport.mMinimumTicks = (int32_t) (number(data.get("min_random_teleport_time")).value_or(0.0f)
                                                    * TICKS_PER_SECOND);
                teleport.mMaximumTicks = (int32_t) (number(data.get("max_random_teleport_time")).value_or(20.0f)
                                                    * TICKS_PER_SECOND);
                teleport.mRandomTeleports = boolean(data.get("random_teleports"), true);
                teleport.mDodgeProjectiles = boolean(data.get("teleports_on_projectile_hit"), false);
                teleport.mProjectileFilter = EntityFilter::compile(data.get("projectile_filter"));
                if (const auto *cube = data.get("random_teleport_cube"); cube != nullptr && cube->mArray.size() >= 3) {
                    teleport.mRandomCube = Vector3f(number(cube->mArray[0].get()).value_or(teleport.mRandomCube.x),
                                                     number(cube->mArray[1].get()).value_or(teleport.mRandomCube.y),
                                                     number(cube->mArray[2].get()).value_or(teleport.mRandomCube.z));
                }
                if (const auto *range = data.get("target_teleport_distance");
                    range != nullptr && range->isArray() && range->mArray.size() >= 2) {
                    teleport.mTargetMinimumDistance =
                            number(range->mArray[0].get()).value_or(teleport.mTargetMinimumDistance);
                    teleport.mTargetMaximumDistance =
                            number(range->mArray[1].get()).value_or(teleport.mTargetMaximumDistance);
                }
                if (const auto *offset = data.get("target_teleport_offset");
                    offset != nullptr && offset->isArray() && offset->mArray.size() >= 3) {
                    const Vector3f fallback = teleport.mTargetOffset;
                    teleport.mTargetOffset = Vector3f(number(offset->mArray[0].get()).value_or(fallback.x),
                                                       number(offset->mArray[1].get()).value_or(fallback.y),
                                                       number(offset->mArray[2].get()).value_or(fallback.z));
                }
                if (const auto *sound = data.get("on_teleport_sound"); sound != nullptr && sound->isString())
                    teleport.mSound = LevelSoundEventIds::fromName(sound->mString);
                teleport.mIntoLiquid = boolean(data.get("can_teleport_into_liquid"), false);
                break;
            }
            case ComponentId::EntitySensor:
                result.mFields = compileEntitySensor(data);
                break;
            case ComponentId::LookedAt:
                result.mFields = std::make_shared<const EntityDefinitions::LookedAt>(compileLookedAt(data));
                break;
            case ComponentId::SpawnEntity:
                result.mFields = compileSpawnEntity(data);
                break;
            case ComponentId::EnvironmentSensor: {
                auto &sensor = result.mFields.emplace<EntityDefinitions::EnvironmentSensor>();
                if (const auto *triggers = data.get("triggers")) {
                    if (triggers->isArray()) {
                        sensor.mTriggers.reserve(triggers->mArray.size());
                        for (const auto &trigger: triggers->mArray)
                            sensor.mTriggers.push_back({trigger.get(), EntityFilter::compile(trigger->get("filters"))});
                    } else {
                        sensor.mTriggers.push_back({triggers, EntityFilter::compile(triggers->get("filters"))});
                    }
                }
                break;
            }
            case ComponentId::HurtOnCondition: {
                auto &conditions = result.mFields.emplace<EntityDefinitions::HurtOnCondition>();
                if (const auto *list = data.get("damage_conditions"); list != nullptr && list->isArray()) {
                    conditions.reserve(list->mArray.size());
                    for (const auto &entry: list->mArray) {
                        const auto *cause = entry->get("cause");
                        const char *key = cause == nullptr ? nullptr : DamageCause::findDeathMessageKey(cause->string());
                        conditions.push_back({number(entry->get("damage_per_tick")).value_or(1.0f),
                            key == nullptr ? "death.attack.generic" : key, EntityFilter::compile(entry->get("filters"))});
                    }
                }
                break;
            }
            case ComponentId::PushableByEntity: {
                auto presets = std::make_shared<PushableByEntityPresets>();
                presets->refresh(&data);
                result.mFields = std::move(presets);
                break;
            }
            case ComponentId::PushThrough:
                result.mFields = EntityDefinitions::PushThrough{number(data.get("value")).value_or(0.0f)};
                break;
            case ComponentId::Variant:
            case ComponentId::MarkVariant:
            case ComponentId::SkinId: {
                auto &variant = result.mFields.emplace<EntityDefinitions::VariantValue>();
                const auto *value = data.get("value");
                if (value != nullptr && value->isNumber()) {
                    // filtering uses the original number, while actor metadata and NBT use float rounding
                    const double exact = std::trunc(value->number());
                    const double rounded = std::trunc((double) (float) value->number());
                    if (exact >= INT32_MIN && exact <= INT32_MAX)
                        variant.mFilterValue = (int32_t) exact;
                    if (rounded >= INT32_MIN && rounded <= INT32_MAX)
                        variant.mDataValue = (int32_t) rounded;
                }
                break;
            }
            case ComponentId::MovementBasic:
            case ComponentId::MovementAmphibious:
            case ComponentId::MovementFly:
            case ComponentId::MovementGeneric:
            case ComponentId::MovementHover:
            case ComponentId::MovementJump:
            case ComponentId::MovementSkip:
            case ComponentId::MovementSway:
            case ComponentId::MovementGlide:
            case ComponentId::MovementDolphin: {
                auto &movement = result.mFields.emplace<EntityDefinitions::MovementControl>();
                movement.mKind = movementKind((ComponentId) id);
                movement.mMaxTurn = number(data.get("max_turn")).value_or(movement.mMaxTurn);
                compileJumpDelay(data.get("jump_delay"), movement);
                movement.mStartSpeed = number(data.get("start_speed")).value_or(movement.mStartSpeed);
                movement.mTurningSpeed = number(data.get("speed_when_turning")).value_or(movement.mTurningSpeed);
                movement.mSwayAmplitude = number(data.get("sway_amplitude")).value_or(movement.mSwayAmplitude);
                movement.mSwayFrequency = number(data.get("sway_frequency")).value_or(movement.mSwayFrequency);
                break;
            }
            case ComponentId::StaticJump: {
                auto &jump = result.mFields.emplace<EntityDefinitions::StaticJump>();
                jump.mPower = number(data.get("jump_power")).value_or(jump.mPower);
                break;
            }
            case ComponentId::NavigationGeneric:
            case ComponentId::NavigationWalk:
            case ComponentId::NavigationSwim:
            case ComponentId::NavigationClimb: {
                auto &navigation = result.mFields.emplace<EntityDefinitions::NavigationCapabilities>();
                navigation.mCanWalk = boolean(data.get("can_walk"), navigation.mCanWalk);
                navigation.mCanSwim = boolean(data.get("can_swim"), navigation.mCanSwim);
                break;
            }
            case ComponentId::TargetNearbySensor: {
                const float inside = number(data.get("inside_range")).value_or(1.0f);
                const float outside = number(data.get("outside_range")).value_or(5.0f);
                result.mFields = EntityDefinitions::TargetNearbySensor{
                    data.get("on_inside_range"), data.get("on_outside_range"), data.get("on_vision_lost_inside_range"),
                    inside * inside, outside * outside, boolean(data.get("must_see"), false)};
                break;
            }
            case ComponentId::DamageOverTime:
                result.mFields = EntityDefinitions::DamageOverTime{
                    number(data.get("time_between_hurt")).value_or(0.0f),
                    number(data.get("damage_per_hurt")).value_or(1.0f)};
                break;
            case ComponentId::Breathable: {
                constexpr float TICKS_PER_SECOND = 20.0f;
                auto &breathing = result.mFields.emplace<EntityDefinitions::Breathable>();
                if (const auto seconds = number(data.get("total_supply"))) {
                    const double ticks = std::round((double) (*seconds * TICKS_PER_SECOND));
                    if (!std::isnan(ticks))
                        breathing.mTotalSupplyTicks = (int32_t) std::clamp(ticks, 1.0, (double) INT32_MAX);
                }
                if (const auto *air = data.get("breathes_air"))
                    breathing.mBreathesAir = air->boolean(breathing.mBreathesAir);
                if (const auto *water = data.get("breathes_water"))
                    breathing.mBreathesWater = water->boolean(breathing.mBreathesWater);
                if (const auto *lava = data.get("breathes_lava"))
                    breathing.mBreathesLava = lava->boolean(breathing.mBreathesLava);
                break;
            }
            case ComponentId::Movement:
            case ComponentId::JumpStrength:
            case ComponentId::FollowRange:
            case ComponentId::Scale: {
                const auto *value = data.get("value");
                auto &fields = result.mFields.emplace<EntityDefinitions::NumericValue>();
                fields.mRange = value != nullptr && value->isObject();
                if (fields.mRange) {
                    fields.mMinimum = number(value->get("range_min"));
                    fields.mMaximum = number(value->get("range_max"));
                } else {
                    fields.mValue = number(value);
                }
                break;
            }
            case ComponentId::ScaleByAge: {
                auto &fields = result.mFields.emplace<EntityDefinitions::NumericValue>();
                fields.mRange = true;
                fields.mMinimum = number(data.get("start_scale")).value_or(1.0f);
                fields.mMaximum = number(data.get("end_scale")).value_or(1.0f);
                break;
            }
            default:
                break;
        }
        return result;
    }

    void compileComponents(const json::Value &data, EntityDefinitions::ComponentGroup &out) {
        out.reserve(data.mKeys.size());
        const auto add = [&out](std::string_view name, const json::Value &component) {
            out.push_back(compileComponent(componentIds().intern(name), component));
        };
        for (const auto &name: data.mKeys)
            add(name, *data.mObject.at(name));

        // the older minecraft:pushable stands for the two components that took its place
        const json::Value *pushable = data.get("minecraft:pushable");
        if (pushable == nullptr)
            return;
        static const std::unique_ptr<json::Value> plain = json::Value::ofObject();
        const auto stands = [&](const char *setting, const char *component) {
            const json::Value *value = pushable->get(setting);
            if ((value == nullptr || value->boolean(true)) && data.get(component) == nullptr)
                add(component, *plain);
        };
        stands("is_pushable", "minecraft:pushable_by_entity");
        stands("is_pushable_by_piston", "minecraft:pushable_by_block");
    }

    EntityDefinitions::CompiledDefinition compileDefinition(const json::Value &definition) {
        EntityDefinitions::CompiledDefinition result;
        const auto compileGroup = [&result](const json::Value *data, EntityDefinitions::ComponentGroup &out) {
            if (data == nullptr)
                return;
            compileComponents(*data, out);
            for (const auto &component: out)
                result.mComponentSlots = std::max(result.mComponentSlots, (size_t) component.mId + 1);
        };
        compileGroup(definition.get("components"), result.mBase);
        const auto bandwidth = std::find_if(result.mBase.begin(), result.mBase.end(), [](const auto &component) {
            return component.mId == (uint32_t) ComponentId::BandwidthOptimization;
        });
        if (bandwidth != result.mBase.end())
            result.mBaseBandwidthIndex = (size_t) (bandwidth - result.mBase.begin());
        if (const auto *groups = definition.get("component_groups")) {
            for (const auto &group: groups->mKeys)
                compileGroup(groups->get(group), result.mGroups[group]);
        }
        return result;
    }
}

std::unique_ptr<json::Value> &EntityDefinitions::_root() {
    static std::unique_ptr<json::Value> root;
    return root;
}

std::map<std::string, std::vector<ActorPropertyDescription>> &EntityDefinitions::_properties() {
    static std::map<std::string, std::vector<ActorPropertyDescription>> properties;
    return properties;
}

void EntityDefinitions::initialize() {
    // the compiled filters point into the definitions they come from
    EntityFilter::compileDefinitions(nullptr);
    vanillaComponents.clear();
    _root() = json::parse(FalconEntityData::kEntityDefinitionsJson);
    _properties().clear();
    if (_root() == nullptr || !_root()->isObject()) {
        _root().reset();
        LOG_WARN(LogAreaID::Server, "Could not parse the embedded entity definitions");
        return;
    }

    for (const std::string &identifier: _root()->mKeys) {
        const json::Value *definition = _root()->get(identifier);
        vanillaComponents.emplace(definition, compileDefinition(*definition));

        const json::Value *description = definition->get("description");
        const json::Value *properties = description == nullptr ? nullptr : description->get("properties");
        if (properties == nullptr)
            continue;

        std::vector<ActorPropertyDescription> schema = ActorPropertySchema::parse(*properties);
        if (!schema.empty())
            _properties()[identifier] = std::move(schema);
    }
    EntityFilter::compileDefinitions(_root().get());
}

void EntityDefinitions::loadPacks(const std::vector<BehaviorPack> &packs) {
    EntityFilter::clearPackDefinitions();
    packComponents.clear();
    packDefinitions.clear();
    packFormats.clear();
    for (const auto &pack: packs) {
        pack.visitJson("entities", [](const json::Value &doc) {
            const auto *definition = doc.get("minecraft:entity");
            const auto *description = definition == nullptr ? nullptr : definition->get("description");
            const auto *identifier = description == nullptr ? nullptr : description->get("identifier");
            if (identifier == nullptr || !identifier->isString() || identifier->mString.empty())
                return;

            auto &stored = packDefinitions[identifier->mString];
            if (stored != nullptr)
                packFormats.erase(stored.get());
            stored = definition->clone();
            useNewFieldNamesIn(*stored);
            packFormats[stored.get()] = parseFormatVersion(doc.get("format_version"));
        });
    }
    for (const auto &[identifier, definition]: packDefinitions) {
        packComponents.emplace(definition.get(), compileDefinition(*definition));
        EntityFilter::compilePackDefinition(*definition);
    }
    // cleared with those of the packs above
    for (const auto &[identifier, definition]: pluginDefinitions)
        EntityFilter::compilePackDefinition(*definition);
}

void EntityDefinitions::addPluginDefinition(const std::string &identifier, std::unique_ptr<json::Value> components) {
    std::unique_ptr<json::Value> description = json::Value::ofObject();
    description->set("identifier", json::Value::ofString(identifier));
    std::unique_ptr<json::Value> definition = json::Value::ofObject();
    definition->set("description", std::move(description));
    definition->set("components", std::move(components));
    useNewFieldNamesIn(*definition);

    const auto [stored, added] = pluginDefinitions.try_emplace(identifier, std::move(definition));
    // an actor alive may still point into the first one
    if (!added)
        return;
    pluginComponents.emplace(stored->second.get(), compileDefinition(*stored->second));
    EntityFilter::compilePackDefinition(*stored->second);
}

void EntityDefinitions::clearPluginDefinitions() {
    pluginComponents.clear();
    pluginDefinitions.clear();
}

const EntityDefinitions::OwnComponent *EntityDefinitions::internOwn(const std::string &name, const std::string &text,
                                                                    bool saved) {
    constexpr size_t MAX_NAME = 128;
    constexpr size_t MAX_TOGETHER = 16 * 1024 * 1024;
    static std::unordered_map<std::string, OwnComponent> components;
    static size_t together = 0;

    if (name.size() > MAX_NAME || name.find(':') == std::string::npos || text.size() > MAX_OWN_COMPONENT_TEXT)
        return nullptr;

    // no name holds a line break: the two never read as another pair
    std::string key = name + '\n' + text;
    if (const auto found = components.find(key); found != components.end())
        return &found->second;
    if (name.find('\n') != std::string::npos || (!saved && together + key.size() > MAX_TOGETHER))
        return nullptr;

    std::unique_ptr<json::Value> value = json::parse(text);
    const bool hides = value != nullptr && value->mType == json::Value::Type::Null;
    if (value == nullptr || (!hides && !value->isObject()))
        return nullptr;

    OwnComponent component;
    component.mName = name;
    component.mText = text;
    component.mGroup = json::Value::ofObject();
    if (!hides) {
        useNewFieldNames(*value);
        component.mGroup->set(name, std::move(value));
        compileComponents(*component.mGroup, component.mCompiled);
        EntityFilter::compileOwnComponent(*component.mGroup);
    } else {
        const auto hide = [&component](std::string_view hidden) {
            component.mCompiled.push_back({componentIds().intern(hidden), nullptr, {}});
        };
        hide(name);
        // what compileComponents makes it stand for
        if (name == "minecraft:pushable") {
            hide("minecraft:pushable_by_entity");
            hide("minecraft:pushable_by_block");
        }
    }
    together += key.size();
    return &components.emplace(std::move(key), std::move(component)).first->second;
}

std::shared_ptr<const EntityDefinitions::Rideable> EntityDefinitions::compileRideable(const json::Value &data) {
    auto rideable = std::make_shared<EntityDefinitions::Rideable>();
    if (const auto *mode = data.get("dismount_mode"))
        rideable->mDismountOnTop = mode->string() == "on_top_center";
    rideable->mSeatCount = (size_t) std::max(0, truncatedCount(data.get("seat_count"), 1));
    if (const auto *event = data.get("on_rider_enter_event"))
        rideable->mOnRiderEnter = event->string();
    if (const auto *event = data.get("on_rider_exit_event"))
        rideable->mOnRiderExit = event->string();

    if (const auto *seats = data.get("seats")) {
        if (seats->isArray()) {
            rideable->mSeats.reserve(seats->mArray.size());
            for (const auto &seat: seats->mArray)
                rideable->mSeats.push_back(compileSeat(*seat));
        } else {
            rideable->mSingleSeat = true;
            rideable->mSeats.push_back(compileSeat(*seats));
        }
    }
    return rideable;
}

const EntityDefinitions::Rideable::Seat *EntityDefinitions::Rideable::seatFor(size_t index, size_t riderCount) const {
    if (mSingleSeat)
        return &mSeats.front();

    const auto count = (int32_t) riderCount;
    for (const Seat &seat: mSeats) {
        if (count < seat.mMinimumRiders || (seat.mMaximumRiders && count > *seat.mMaximumRiders))
            continue;

        if (index-- == 0)
            return &seat;
    }
    return nullptr;
}

const EntityDefinitions::CompiledDefinition *EntityDefinitions::findCompiled(const json::Value *definition) {
    if (const auto pack = packComponents.find(definition); pack != packComponents.end())
        return &pack->second;
    if (const auto plugin = pluginComponents.find(definition); plugin != pluginComponents.end())
        return &plugin->second;
    const auto vanilla = vanillaComponents.find(definition);
    return vanilla == vanillaComponents.end() ? nullptr : &vanilla->second;
}

const json::Value *EntityDefinitions::find(const std::string &identifier) {
    if (const auto pack = packDefinitions.find(identifier); pack != packDefinitions.end())
        return pack->second.get();
    if (const auto plugin = pluginDefinitions.find(identifier); plugin != pluginDefinitions.end())
        return plugin->second.get();
    return _root() == nullptr ? nullptr : _root()->get(identifier);
}

EntityDefinitions::FormatVersion EntityDefinitions::parseFormatVersion(const json::Value *formatVersion) {
    FormatVersion version{0, 0, 0};
    if (formatVersion == nullptr || !formatVersion->isString())
        return version;
    const std::string &text = formatVersion->mString;
    size_t start = 0;
    for (int32_t &part: version) {
        const size_t end = text.find('.', start);
        part = std::atoi(text.substr(start, end == std::string::npos ? std::string::npos : end - start).c_str());
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    return version;
}

bool EntityDefinitions::predatesFormat(const json::Value *definition, const FormatVersion &version) {
    const auto found = packFormats.find(definition);
    return found != packFormats.end() && found->second < version;
}

uint32_t EntityDefinitions::findComponentId(std::string_view name) {
    const ComponentIds &ids = componentIds();
    const auto found = ids.mIds.find(name);
    return found == ids.mIds.end() ? NO_COMPONENT : found->second;
}

const std::string &EntityDefinitions::getComponentName(uint32_t id) {
    return componentIds().mNames[id];
}

const std::vector<ActorPropertyDescription> *EntityDefinitions::findProperties(const std::string &identifier) {
    const auto found = _properties().find(identifier);
    return found == _properties().end() ? nullptr : &found->second;
}

const std::map<std::string, std::vector<ActorPropertyDescription>> &EntityDefinitions::getAllProperties() {
    return _properties();
}
