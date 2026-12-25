#include "World/Actor/Mob/MobActor.h"
#include "Protocol/Packets/UpdateTradePacket.h"
#include "World/Actor/Misc/BalloonActor.h"
#include "World/Actor/Movement/MobTravelSystem.h"
#include "World/Actor/Movement/MovementPhysics.h"

#include "Core/Color/DyeColor.h"
#include "Core/Math/AxisAlignedBB.h"
#include "Core/Math/VectorMath.h"
#include "Network/Handler/BlockActionHandler.h"
#include "World/Actor/AI/Control/BodyControl.h"
#include "World/Actor/AI/Goal/BehaviorGoals.h"
#include "World/Actor/AI/Navigation/DoorAnnotations.h"
#include "World/Actor/Component/ActorDataJumpDurationComponent.h"
#include "World/Actor/Component/AmbientSoundServerComponent.h"
#include "World/Actor/Component/AngerLevelComponent.h"
#include "World/Actor/Component/AngryComponent.h"
#include "World/Actor/Component/BoostableComponent.h"
#include "World/Actor/Component/BreakDoorAnnotationComponent.h"
#include "World/Actor/Component/BribeableComponent.h"
#include "World/Actor/Component/CanSeeInvisibleFlagComponent.h"
#include "World/Actor/Component/DashCooldownTimerComponent.h"
#include "World/Actor/Component/DryingOutTimerComponent.h"
#include "World/Actor/Component/GeneticsComponent.h"
#include "World/Actor/Component/GiveableComponent.h"
#include "World/Actor/Component/HeartbeatServerComponent.h"
#include "World/Actor/Component/InsideBlockNotifierComponent.h"
#include "World/Actor/Component/IsChasingDuringPlayFlagComponent.h"
#include "World/Actor/Component/IsPanickingFlagComponent.h"
#include "World/Actor/Component/OnEquipmentChangedComponent.h"
#include "World/Actor/Component/OpenDoorAnnotationComponent.h"
#include "World/Actor/Component/PushedByComponent.h"
#include "World/Actor/Component/SuspectTrackingComponent.h"
#include "World/Actor/Component/TargetNearbyComponent.h"
#include "World/Actor/Component/TransformationComponent.h"
#include "World/Actor/Component/TrustComponent.h"
#include "World/Actor/Component/GoalSelectorComponent.h"
#include "World/Actor/Component/HorseStandCounterComponent.h"
#include "World/Actor/Component/JumpPendingScaleComponent.h"
#include "World/Actor/Component/JumpRidingScaleComponent.h"
#include "World/Actor/Component/JumpTicksComponent.h"
#include "World/Actor/Component/MaxAutoStepComponent.h"
#include "World/Actor/Component/MobIsJumpingFlagComponent.h"
#include "World/Actor/AI/Goal/BehaviorItems.h"
#include "World/Actor/DamageCause.h"
#include "World/Actor/Definition/DefinitionTimer.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Definition/LookedAtSensor.h"
#include "World/Actor/Definition/Molang.h"
#include "World/Actor/Definition/SpellEffects.h"
#include "World/Actor/Mob/Component/MobAmbientSounds.h"
#include "World/Actor/Mob/Hostile/WitherActor.h"
#include "World/Actor/Mob/MobEntitySpawner.h"
#include "World/Actor/Mob/MobOffspring.h"
#include "World/Actor/Component/SpawnActorComponent.h"
#include "World/Actor/Component/StrengthComponent.h"
#include "World/Actor/Component/MobEffectComponent.h"
#include "World/Actor/Movement/BuoyancySystem.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockClip.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/CropBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Systems/CopperSystem.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Block/Systems/PrecipitationSystem.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Storage/BlockStateUpgrades.h"
#include "World/Level/Storage/FalconDataVersion.h"
#include "World/Level/Storage/Loot/LegacyItemMapper.h"
#include "World/Level/Storage/Loot/LootItems.h"
#include "World/Level/Storage/Loot/LootTableRegistry.h"
#include "World/Level/Explosion.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"
#include "World/Level/Vibration/MovementGameEvents.h"
#include "World/Level/World.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/AnimatePacket.h"
#include "Protocol/Types/StartGameTypes.h"
#include "World/Item/BucketItem.h"
#include "World/Item/CraftingRecipeTable.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/ItemProperties.h"
#include "World/Item/MobBucket.h"
#include "World/Item/SpawnEggItem.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <random>
#include <utility>

namespace {
    // per-mob subsystems that only tick when their component exists, so standard mobs skip the lookups
    enum TickSystemBits : uint32_t {
        TICK_TRANSFORMATION = 1u << 0,
        TICK_SHAKING = 1u << 1,
    };

    const float FALL_BLOCK_PROBE_DEPTH = 0.2f;
    const float FALL_BIG_DAMAGE = 4.0f;
    const char *const FALL_SOUND = "fall";
    const char *const FALL_BIG_SOUND = "fall.big";
    const char *const FALL_SMALL_SOUND = "fall.small";

    struct InteractParticle {
        const char *mType;
        int32_t mParticle;
    };

    const InteractParticle INTERACT_PARTICLES[] = {{"smoke", 5}, {"largeexplode", 16}};
    // not a particle of its own: the crumbs of the held item
    const char *const FOOD_PARTICLE = "food";
    // the level event that shows the particle its data names
    const int32_t PARTICLE_EVENT = 2009;
    const int32_t CROP_GROWTH_EVENT = 2005;
    const char *const GROWS_CROP_COMPONENT = "minecraft:grows_crop";
    const float DEFAULT_GROWS_CROP_CHARGES = 10.0f;
    const int32_t PAUSE_GROWTH_PARTICLE = 99;
    const int32_t RESET_GROWTH_PARTICLE = 100;
    const int32_t DYE_EVENT = 1065;

    struct CopperInteractEvent {
        const char *mName;
        int32_t mLevelEvent;
    };

    // the level events copper blocks use for the same action
    const CopperInteractEvent COPPER_INTERACT_EVENTS[] = {{"wax_on", CopperSystem::WAX_ON_EVENT},
                                                          {"wax_off", CopperSystem::WAX_OFF_EVENT},
                                                          {"scrape", CopperSystem::SCRAPE_EVENT}};

    // the game's smallest box, whatever the scale
    const float MINIMUM_BOX_SIDE = 0.005f;
    const int32_t BOX_DATA_IDS[] = {ActorFlags::SCALE_DATA_ID, ActorFlags::WIDTH_DATA_ID, ActorFlags::HEIGHT_DATA_ID};
    const char *const SPAWNED_EVENT = "minecraft:entity_spawned";
    const char *const BORN_EVENT = "minecraft:entity_born";
    const char *const TRANSFORMED_EVENT = "minecraft:entity_transformed";
    // the villagers a cure reaches: a box 16 blocks out on every axis
    const float CURE_REACH = 16.0f;
    const int32_t CURE_VILLAGE_SEARCH = 1000;
    const int32_t CURE_STANDING = 5;
    const char *const TAG_COMPONENT_GROUPS = "ComponentGroups";
    const char *const TAG_AGE = "AgeTicks";
    const char *const TAG_ACTOR_VERSION = "ActorVersion";
    const char *const TAG_BREED_COOLDOWN = "BreedCooldown";
    const char *const TAG_GROWTH_PAUSED = "FalconGrowthPaused";
    const char *const TAG_LOVE_CAUSE = "LoveCause";
    // what foxes were saved with before every mob kept its love cause
    const char *const TAG_LEGACY_LOVE_CAUSE = "FalconFedBy";
    const char *const TAG_TRUSTED_COUNT = "TrustedPlayersAmount";
    const char *const TAG_TRUSTED_PLAYER = "TrustedPlayer";
    const char *const TAG_TRUSTING = "IsTrusting";
    const char *const TAG_PREGNANT = "IsPregnant";
    const char *const TAG_BRIBE_TIME = "BribeTime";
    const char *const TAG_GENES = "GeneArray";
    const char *const TAG_MAIN_ALLELE = "MainAllele";
    const char *const TAG_HIDDEN_ALLELE = "HiddenAllele";
    const char *const TAG_TAMED_BY = "TamedBy";
    const char *const TAG_OWNER = "OwnerNew";
    const char *const TAG_SITTING = "Sitting";
    const char *const TAG_HOME = "HomePos";
    const char *const TAG_HOME_DIMENSION = "HomeDimensionId";
    // the block of a home is looked at every that many ticks and one more
    const int32_t HOME_CHECK_TICKS = 100;
    const float DEFAULT_MOVEMENT_SPEED = 0.25f;
    const float DEFAULT_FOLLOW_RANGE = 16.0f;
    const int32_t LOVE_TICKS = 600;
    const int32_t LOVE_HEARTS_INTERVAL = 16;
    // a bribed mob refuses more for ten seconds
    const int32_t BRIBE_TICKS = 200;
    const int32_t TICKS_PER_SECOND = 20;
    const char *const LOOT_TABLE_PREFIX = "loot_tables/";
    const int64_t OWNER_SYNC_INTERVAL = 20;
    const char *const TIMER_COMPONENT = "minecraft:timer";
    // the box the game breaks blocks in: the mob's, a tenth wider on x and z
    const float BREAK_BLOCKS_MARGIN = 0.1f;
    const char *const CELEBRATE_HUNT_COMPONENT = "minecraft:celebrate_hunt";
    const char *const NAMEABLE_COMPONENT = "minecraft:nameable";
    const char *const SPAWN_EGG_INTERACTION_COMPONENT = "minecraft:spawn_egg_interaction";
    const char *const COLOR_COMPONENT = "minecraft:color";
    const char *const IS_DYEABLE_COMPONENT = "minecraft:is_dyeable";
    const char *const HEALABLE_COMPONENT = "minecraft:healable";
    const char *const DYE_SUFFIX = "_dye";
    const char *const TAG_COLOR = "Color";
    const char *const LEASHABLE_COMPONENT = "minecraft:leashable";
    const char *const NAME_TAG_ITEM = "minecraft:name_tag";
    const char *const LEAD_ITEM = "minecraft:lead";
    const char *const ITEM_DISPLAY_TAG = "display";
    const char *const ITEM_DISPLAY_NAME_TAG = "Name";
    const char *const EXPERIENCE_REWARD_COMPONENT = "minecraft:experience_reward";
    const char *const CAN_CLIMB_COMPONENT = "minecraft:can_climb";
    const char *const BLOCK_CLIMBER_COMPONENT = "minecraft:block_climber";
    const char *const PHYSICS_COMPONENT = "minecraft:physics";
    const char *const MOB_EFFECT_IMMUNITY_COMPONENT = "minecraft:mob_effect_immunity";
    const char *const SLOWDOWN_IMMUNITY_COMPONENT = "minecraft:block_movement_slowdown_immunity";
    // a liquid's height counts down from its top: this much is a full block
    const float FULL_LIQUID_HEIGHT = 0.1111111f;
    const int32_t AIR_REFILL_PER_TICK = 5;
    const int32_t DROWNING_AIR = MobActor::MIN_AIR_SUPPLY;
    const float DROWNING_DAMAGE = 2.0f;
    const float UNCOVERED_PULL = 0.1f;
    const char *const FLOP_SOUND = "flop";
    const char *const TAG_AIR = "Air";

    const char *const DAMAGE_SENSOR_COMPONENT = "minecraft:damage_sensor";
    const char *const NO_CAUSE = "none";
    const char *const BODY_ROTATION_BLOCKED_COMPONENT = "minecraft:body_rotation_blocked";
    const char *const YAW_FOLLOWS_HEAD_COMPONENT = "minecraft:entity_rotation_always_follows_head";
    const char *const IS_ILLAGER_CAPTAIN_COMPONENT = "minecraft:is_illager_captain";
    const char *const IS_STUNNED_COMPONENT = "minecraft:is_stunned";
    const char *const RAVAGER_BLOCKED_COMPONENT = "minecraft:ravager_blocked";
    // knockback strengths are scaled to motion, as for the roar
    const float BLOCKED_KNOCKBACK_SCALE = 0.4f;
    const float DEFAULT_BLOCKED_KNOCKBACK = 3.0f;
    const char *const KNOCKBACK_RESISTANCE_COMPONENT = "minecraft:knockback_resistance";
    const char *const KNOCKBACK_RESISTANCE_ATTRIBUTE = "minecraft:knockback_resistance";
    const char *const BOUNCINESS_COMPONENT = "minecraft:bounciness";
    const char *const FRICTION_MODIFIER_COMPONENT = "minecraft:friction_modifier";
    const char *const AIR_DRAG_MODIFIER_COMPONENT = "minecraft:air_drag_modifier";
    const char *const UNIFORM_AIR_DRAG_COMPONENT = "minecraft:uses_uniform_air_drag";
    const char *const BUOYANT_COMPONENT = "minecraft:buoyant";
    const char *const AUTO_STEP_COMPONENT = "minecraft:variable_max_auto_step";
    const char *const FLYING_SPEED_COMPONENT = "minecraft:flying_speed";
    const char *const UNDERWATER_MOVEMENT_COMPONENT = "minecraft:underwater_movement";
    const char *const LAVA_MOVEMENT_COMPONENT = "minecraft:lava_movement";
    const char *const WATER_MOVEMENT_COMPONENT = "minecraft:water_movement";
    const char *const FLOAT_NAVIGATION_COMPONENT = "minecraft:navigation.float";
    const char *const DYNAMIC_JUMP_COMPONENT = "minecraft:jump.dynamic";
    // the power minecraft:jump.dynamic gives a jump that is not one of its skips
    const float DYNAMIC_JUMP_POWER = 0.4f;
    const char *const HEALTH_COMPONENT = "minecraft:health";
    using ComponentId = EntityDefinitions::ComponentId;
    constexpr ComponentId NAVIGATION_COMPONENTS[] = {ComponentId::NavigationGeneric, ComponentId::NavigationWalk,
                                                     ComponentId::NavigationSwim, ComponentId::NavigationClimb};

    struct MovementAttribute {
        const char *mComponent;
        const char *mAttribute;
        float mMinimum;
        float mMaximum;
        float mDefault;
    };

    // ranges and defaults registered by
    const MovementAttribute MOVEMENT_ATTRIBUTES[] = {
            {"minecraft:friction_modifier", "minecraft:friction_modifier", 0.0f, 256.0f, 1.0f},
            {"minecraft:bounciness", "minecraft:bounciness", 0.0f, 1.0f, 0.0f},
            {"minecraft:air_drag_modifier", "minecraft:air_drag_modifier", 0.0f, 256.0f, 1.0f}};
    const char *const LEGACY_ZOMBIE_PIGMAN = "minecraft:pig_zombie";
    const char *const ZOMBIE_PIGMAN = "minecraft:zombie_pigman";
    // bounds the players a save lists
    const int32_t MAX_TRUSTED_PLAYERS = 64;
    // bounds the slots a pack lists
    const int32_t MAX_EQUIPPABLE_SLOTS = 64;
    // a monster brighter than this at its eyes idles faster, by that much more a tick
    const float IDLE_BRIGHTNESS = 0.5f;
    const int32_t BRIGHT_IDLE_TICKS = 2;
    // a simulation of that many chunks or less: whoever is that far from every player despawns
    const int32_t SHORT_SIMULATION_CHUNKS = 4;
    const float SHORT_SIMULATION_REACH = 44.0f;
    // a definition with several keeps the first in the game's order
    constexpr ComponentId MOVEMENT_COMPONENTS[] = {ComponentId::MovementBasic, ComponentId::MovementGeneric,
                                                   ComponentId::MovementSway, ComponentId::MovementSkip,
                                                   ComponentId::MovementJump, ComponentId::MovementGlide,
                                                   ComponentId::MovementFly, ComponentId::MovementHover,
                                                   ComponentId::MovementAmphibious, ComponentId::MovementDolphin};
    const float SIGHT_EYE_RATIO = 0.85f;
    using MovementPhysics::PLAYER_EYE_HEIGHT;
    const char *const RIDEABLE_COMPONENT = "minecraft:rideable";
    const char *const ADD_RIDER_COMPONENT = "minecraft:addrider";
    const char *const TRADE_RESUPPLY_COMPONENT = "minecraft:trade_resupply";
    const char *const TAMEMOUNT_COMPONENT = "minecraft:tamemount";
    const char *const JUMP_STRENGTH_COMPONENT = "minecraft:horse.jump_strength";
    const char *const PLAYER_FAMILY = "player";
    const char *const MAD_SOUND = "mad";
    const int32_t DEFAULT_TEMPER_ATTEMPT_MOD = 5;
    const int32_t TAMING_TICKS = 60;
    const float DEFAULT_JUMP_STRENGTH = 0.7f;
    const char *const TAG_TEMPER = "Temper";
    const char *const TAG_TARGET_CAPTAIN = "TargetCaptainID";
    const char *const ON_HURT_COMPONENT = "minecraft:on_hurt";
    const char *const ON_HURT_BY_PLAYER_COMPONENT = "minecraft:on_hurt_by_player";
    const char *const TAG_MOVEMENT_SPEED = "RolledMovementSpeed";
    const char *const TAG_JUMP_STRENGTH = "RolledJumpStrength";
    const char *const TAG_CARRIED_BLOCK = "carriedBlock";

    std::mt19937 &lifecycleRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    float numberIn(const json::Value *component, const char *key, float fallback) {
        const json::Value *value = component == nullptr ? nullptr : component->get(key);
        return value == nullptr ? fallback : (float) value->number(fallback);
    }

    float attributeIn(const Tag &data, const std::string &name, float fallback) {
        const Tag *attributes = data.get("Attributes");
        if (attributes == nullptr || !attributes->isList())
            return fallback;

        for (const Tag &attribute: attributes->getList()) {
            if (attribute.isCompound() && attribute.getString("Name", std::string()) == name)
                return attribute.getFloat("Base", fallback);
        }
        return fallback;
    }

    bool flagIn(const json::Value &component, const char *key) {
        const json::Value *value = component.get(key);
        return value != nullptr && value->boolean(false);
    }

    // the id over the damage: what the client reads in an eating event
    int32_t itemEventData(const ItemStack &item) {
        if (item.mDefinition == nullptr)
            return 0;
        return (int32_t) (((item.mDefinition->getRuntimeId() & 0xffff) << 16) | (item.mDamage & 0xffff));
    }

    int32_t secondsToTicks(float seconds) {
        return std::max(1, (int32_t) std::lround(seconds * (float) TICKS_PER_SECOND));
    }

    // a weighted pick from a non-empty array; with no weight at all, the first entry
    const json::Value &weightedPick(const json::Value &choices) {
        int32_t total = 0;
        for (const std::unique_ptr<json::Value> &choice: choices.mArray)
            total += std::max(0, choice->get("weight") != nullptr ? choice->get("weight")->integer(1) : 1);

        if (total <= 0)
            return *choices.mArray.front();

        int32_t roll = std::uniform_int_distribution<int32_t>(0, total - 1)(lifecycleRandom());
        for (const std::unique_ptr<json::Value> &choice: choices.mArray) {
            roll -= std::max(0, choice->get("weight") != nullptr ? choice->get("weight")->integer(1) : 1);
            if (roll < 0)
                return *choice;
        }
        return *choices.mArray.back();
    }

    // time_between_hurt in seconds, truncated to ticks: 0 hurts every tick
    int32_t hurtIntervalTicks(const EntityDefinitions::DamageOverTime &fields) {
        return (int32_t) (fields.mSecondsBetweenHurt * 20.0f);
    }

    // value, then a random part of the range, its top left out
    int32_t transformationTicks(const json::Value &transformation) {
        const json::Value *delay = transformation.get("delay");
        if (delay == nullptr)
            return 0;
        if (!delay->isObject())
            return (int32_t) ((float) delay->number(0.0) * (float) TICKS_PER_SECOND);

        const int32_t ticks = (int32_t) (numberIn(delay, "value", 0.0f) * (float) TICKS_PER_SECOND);
        const int32_t rangeMin = (int32_t) (numberIn(delay, "range_min", 0.0f) * (float) TICKS_PER_SECOND);
        const int32_t rangeMax = (int32_t) (numberIn(delay, "range_max", 0.0f) * (float) TICKS_PER_SECOND);
        if (rangeMax <= rangeMin)
            return ticks + rangeMin;
        return ticks + std::uniform_int_distribution<int32_t>(rangeMin, rangeMax - 1)(lifecycleRandom());
    }

    bool isAssistBlock(const json::Value &types, const std::string &name) {
        for (const std::unique_ptr<json::Value> &type: types.mArray) {
            const std::string identifier = type->string();
            if (identifier == name || "minecraft:" + identifier == name)
                return true;
        }
        return false;
    }

    // the name an anvil gave it, empty without one
    std::string itemNameOf(const ItemStack &item) {
        const Tag *display = item.mTag.isCompound() ? item.mTag.get(ITEM_DISPLAY_TAG) : nullptr;
        return display == nullptr || !display->isCompound()
                       ? std::string()
                       : display->getString(ITEM_DISPLAY_NAME_TAG, std::string());
    }

    std::mt19937 &experienceRandom() {
        static std::mt19937 generator(0x9E3779B9u);
        return generator;
    }

    std::mt19937 &lootRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }
}

float MobActor::getArmorKnockbackResistance() const {
    float resistance = 0.0f;
    // the body slot counts: netherite horse and nautilus armor resist like a netherite piece
    for (int slot = MobEquipment::HEAD; slot <= MobEquipment::BODY; ++slot)
        resistance += ItemProperties::getArmorKnockbackResistance(getEquipment().getSlot(slot));
    return resistance;
}

int MobActor::getArmorFireProtection() const {
    int levels = 0;
    for (int slot = MobEquipment::HEAD; slot <= MobEquipment::BODY; ++slot)
        levels += ItemEnchantments::getLevel(getEquipment().getSlot(slot), EnchantmentIds::FIRE_PROTECTION);
    return levels;
}

bool MobActor::canStandOnPowderSnow() const {
    if (getComponent(ComponentId::CanStandOnPowderSnow) != nullptr)
        return true;
    const ItemStack &boots = getEquipment().getSlot(MobEquipment::FEET);
    return !boots.isAir() && boots.mDefinition->getIdentifier() == MovementPhysics::LEATHER_BOOTS;
}

MobActor::MobActor(uint64_t runtimeId, const std::string &identifier)
        : ServerActor(runtimeId, identifier),
          mBoxData(&_entity().emplace<ActorDataBoundingBoxComponent>()),
          mOffsets(&_entity().emplace<OffsetsComponent>()),
          mDefinitionState(
                  _entity().emplace<MobDefinitionComponent>(std::make_shared<MobDefinitionState>()).mState.get()),
          mNavigation(&_entity().emplace<NavigationComponent>()),
          mMoveControl(&_entity().emplace<MoveControlComponent>()),
          mLookControl(&_entity().emplace<LookControlComponent>()),
          mJumpControl(&_entity().emplace<JumpControlComponent>()),
          mBodyControl(&_entity().emplace<BodyControlComponent>()),
          mLocalMoveVelocity(&_entity().emplace<LocalMoveVelocityComponent>()),
          mTravelSpeed(&_entity().emplace<MovementSpeedComponent>()),
          mJump(&_entity().emplace<MobJumpComponent>()),
          mEquipment(&_entity().emplace<ActorEquipmentComponent>()) {
    const entt::handle entity = _entity();
    mBreedableComponent = &entity.emplace<BreedableComponent>();
    mAgeableComponent = &entity.emplace<AgeableComponent>();
    mInteract = &entity.emplace<InteractComponent>();
    mSitComponent = &entity.emplace<SitComponent>();
    mMountTamingComponent = &entity.emplace<MountTamingComponent>();
    mBreathing = &entity.emplace<BreathableComponent>();
    mNoActionTime = &entity.emplace<NoActionTimeComponent>();
    _emplaceBodyRotationComponent();
    _addKind<MobFlagComponent>();
}

void MobActor::startDefinition(ServerNetworkHandler &owner) {
    if (mDefinitionStarted)
        return;

    mDefinitionStarted = true;
    if (const json::Value *definition = getDefinition()) {
        const json::Value *components = definition->get("components");
        if (components != nullptr)
            mAddRider.queue(components->get(ADD_RIDER_COMPONENT));
        // a transformation names the mob it came from as the other of its event
        // a copy: the event can move the mob to another world's registry
        const std::string spawnEvent = getSpawnEvent();
        if (spawnEvent.empty() && mTransformedFrom != nullptr)
            fireEvent(owner, TRANSFORMED_EVENT, mTransformedFrom);
        else
            fireEvent(owner, !spawnEvent.empty() ? spawnEvent : mBorn ? BORN_EVENT : SPAWNED_EVENT);
        mTransformedFrom = nullptr;
        MobOffspring::expressGenes(owner, *this);
        if (!mEquipmentInherited)
            getEquipment().equipFromTable(owner, *this);
    }
}

void MobActor::useSpawnEquipment(ServerNetworkHandler &owner, const std::string &table, float dropChance) {
    if (getEquipment().equipFromTable(owner, *this, table)) {
        mEquipmentInherited = true;
        getEquipment().setDropChanceOverride(dropChance);
    }
}

void MobActor::upgradeDefinition(ServerNetworkHandler &owner, bool loaded) {
    mActorVersion = EntityEvents::upgrade(owner, *this, loaded ? mActorVersion : INT32_MAX);
}

void MobActor::tick(ServerNetworkHandler &owner) {
    mHitTransformation.clear();
    startDefinition(owner);
    spawnPendingRiders(owner);

    if (mTickSystemsDirty)
        _refreshTickSystemsMask();

    if ((mTickSystemsMask & TICK_TRANSFORMATION) != 0)
        _tickTransformation(owner);
    if (mTransformed)
        return;

    _tickNoActionTime(owner);
    if (_tickInstantDespawn(owner) || _tickDespawn(owner))
        return;
    _tickHome(owner);
    _tickDryingOut(owner);
    _tickInsideBlockNotifier(owner);

    const bool aiEnabled = owner.isMobAiEnabled();
    if (!mGoalsRegistered || mGoalsDirty)
        _registerGoals(owner);

    if (mBodyDirty)
        _syncBody(owner);

    _tickLifecycle(owner);
    if (aiEnabled)
        _tickSensors(owner);
    // sensors and lifecycle events add components mid-tick: a stale mask would delay its systems a tick
    if (mTickSystemsDirty)
        _refreshTickSystemsMask();
    MobEquipmentChanged::tick(owner, *this);
    if (aiEnabled && !hasOwnAreaAttack())
        mAreaAttack.tick(owner, *this);
    if (!mExplode.tick(owner, *this))
        return;
    SpellEffects::tick(owner, *this, *mDefinitionState, getComponent(ComponentId::SpellEffects));
    DefinitionTimer::tick(owner, *this, _entity(), _component(ComponentId::Timer));
    _tickBreakBlocks(owner);
    _tickDamageOverTime(owner);
    _tickScheduler(owner);
    _tickAttackCooldown(owner);
    _tickBreathing(owner);
    _tickFlopping(owner);
    if ((mTickSystemsMask & TICK_SHAKING) != 0)
        _tickShaking(owner);
    _tickCelebration(owner);
    MobAnger::tick(owner, *this);
    if (_component(ComponentId::AngerLevel) != nullptr)
        getAngerLevel().tick(owner, *this);
    MobAmbientSounds::tick(owner, *this);
    MobEffectAura{}.tick(owner, *this);
    if (aiEnabled) {
        MobTeleport{}.tick(owner, *this);
        DoorAnnotations::tick(owner, *this);
    }
    mAdmiration.tick(owner, *this);
    mDweller.tick(owner, *this);
    mEconomy.tick(owner, *this);

    _dropSeatlessRiders(owner);
    _tickMountTaming(owner);
    const bool wasSteered = mRideControl.mSteered;
    mRideControl.mSteered = RideControlSystem::tick(owner, *this);
    _updateMaxAutoStep(owner.getLevelFor(*this));
    if (mRideControl.mSteered) {
        if (!wasSteered)
            getNavigation().stop(*this);
        ServerActor::tick(owner);
        mTrail.tick(owner, *this);
        MovementGameEvents::track(owner, *this);
        RideSystem::syncPassengerPositions(owner, *this);
        if (aiEnabled && mGoalSelector != nullptr)
            mGoalSelector->tickSteered(owner, *this);
        getJumpControl().tick(owner, *this);
        return;
    }

    const bool deferAi = aiEnabled && runsGoals() && owner._queuePostMoveMobAi(*this);
    if (!deferAi) {
        if (aiEnabled && runsGoals())
            _tickGoalSelector(owner);
        _syncTarget(owner);
        if (_tickInstantDespawn(owner))
            return;
    } else if (getComponent(ComponentId::InstantDespawn) != nullptr && _tickInstantDespawn(owner)) {
        return;
    }

    mLeash.tick(owner, *this);
    if (!deferAi) {
        if (aiEnabled && runsGoals())
            getNavigation().tick(owner, *this);
        tickControls(owner);
    }
    ServerActor::tick(owner);
    _tickHopAnimation();
    mTrail.tick(owner, *this);
    MovementGameEvents::track(owner, *this);
    RideSystem::syncPassengerPositions(owner, *this);
}

void MobActor::tickDeath(ServerNetworkHandler &owner) {
    if (mConvertsOnDeath && !mTransformed)
        _tickTransformation(owner);
}

MoveControl &MobActor::getMoveControl() {
    return mMoveControl->mMoveControl;
}

LookControl &MobActor::getLookControl() {
    return mLookControl->mLookControl;
}

JumpControl &MobActor::getJumpControl() {
    return mJumpControl->mJumpControl;
}

PathNavigation &MobActor::getNavigation() {
    return mNavigation->mNavigation;
}

const PathNavigation &MobActor::getNavigation() const {
    return mNavigation->mNavigation;
}

void MobActor::removeBehaviors(ServerNetworkHandler &owner) {
    mBehaviorsRemoved = true;
    if (mGoalSelector != nullptr)
        mGoalSelector->clear(owner, *this);
}

void MobActor::_registerGoals(ServerNetworkHandler &owner) {
    mGoalsDirty = false;
    const auto &groups = mDefinitionState->mComponentGroups;
    const bool sameGroups = mGoalGroups.size() == groups.size()
                            && std::is_permutation(mGoalGroups.begin(), mGoalGroups.end(), groups.begin())
                            && mGoalOwnComponents == mDefinitionState->mOwnComponents;
    if (mGoalsRegistered && sameGroups)
        return;

    mGoalGroups = groups;
    mGoalOwnComponents = mDefinitionState->mOwnComponents;
    PathOptions options = PathOptions::read(*this);
    const std::optional<EntityDefinitions::MovementControl> &movement = _getDefinitionPhysics().mMovement;
    getMoveControl().setDefinition(movement);
    // a control that is gone no longer takes back what it asked for: a sulfur cube fed in a hop would slide away
    if (!movement.has_value()) {
        setTravelSpeed(0.0f);
        clearLocalMoveVelocity();
    }
    getNavigation().setOptions(std::move(options));

    GoalSelector next;
    if (!mBehaviorsRemoved) {
        registerGoals(next);
        if (next.isEmpty())
            BehaviorGoals::build(*this, next);
    }
    if (mGoalSelector != nullptr) {
        mGoalSelector->rebuild(owner, *this, std::move(next));
    } else if (!next.isEmpty()) {
        mGoalSelector = _entity()
                                .emplace<GoalSelectorComponent>(std::make_shared<GoalSelector>(std::move(next)))
                                .mSelector.get();
    }

    mGoalsRegistered = true;
}

void MobActor::_setFlag(ServerNetworkHandler &owner, ActorFlag flag, bool value) {
    if (getFlags().get(flag) == value)
        return;

    getFlags().set(flag, value);
    owner.syncActorFlags(*this);
}

void MobActor::_tickLifecycle(ServerNetworkHandler &owner) {
    _tickLove(owner);

    if (mInteract->mCooldownCounter > 0)
        --mInteract->mCooldownCounter;

    if (getFlags().get(ActorFlag::Bribed)) {
        auto *bribe = _entity().try_get<BribeableComponent>();
        if (bribe != nullptr && --bribe->mBribeTicks <= 0)
            _entity().remove<BribeableComponent>();
    }

    if (isTamed() && owner.getCurrentTick() % OWNER_SYNC_INTERVAL == 0)
        _syncOwner(owner);

    _tickGrowth(owner);
    if (mGrowsCrop != nullptr && mGrowsCrop->mCharges > 0)
        _tickGrowsCrop(owner);
}

void MobActor::_syncGrowsCrop() {
    const json::Value *component = getComponent(GROWS_CROP_COMPONENT);
    if (component == nullptr) {
        if (mGrowsCrop != nullptr)
            _entity().remove<GrowsCropComponent>();
        mGrowsCrop = nullptr;
    } else if (mGrowsCrop == nullptr) {
        mGrowsCrop = &_entity().emplace<GrowsCropComponent>();
        mGrowsCrop->mCharges = (int32_t) numberIn(component, "charges", DEFAULT_GROWS_CROP_CHARGES);
        mGrowsCrop->mChance = numberIn(component, "chance", 0.0f);
    }
}

// a bee full of pollen grows the plant at its feet or the one below by a stage
void MobActor::_tickGrowsCrop(ServerNetworkHandler &owner) {
    const Vector3f &feet = getPosition();
    const Vector3i block((int32_t) std::floor(feet.x), (int32_t) std::floor(feet.y), (int32_t) std::floor(feet.z));
    Level &level = owner.getLevelFor(*this);
    for (int32_t depth = 0; depth < 2; ++depth) {
        const Vector3i position(block.x, block.y - depth, block.z);
        const BlockState *found = mGrowsCrop->mLastCrop == position
                                          ? nullptr
                                          : level.peekBlockPtr(position.x, position.y, position.z);
        const auto *crop = found == nullptr ? nullptr : dynamic_cast<const CropBlock *>(VanillaBlocks::fromState(*found));
        if (crop == nullptr)
            continue;

        const BlockState state = *found;
        if (std::uniform_real_distribution<float>(0.0f, 1.0f)(lifecycleRandom()) > mGrowsCrop->mChance
            || !crop->growBy(level, position, state, 1, nullptr))
            return;
        owner.broadcastLevelEvent(level, CROP_GROWTH_EVENT,
                                  Vector3f((float) position.x, (float) position.y, (float) position.z), 0);
        mGrowsCrop->mLastCrop = position;
        --mGrowsCrop->mCharges;
        return;
    }
}

void MobActor::_tickLove(ServerNetworkHandler &owner) {
    int32_t &love = mBreedableComponent->mLoveTicks;
    int32_t &cooldown = mBreedableComponent->mBreedCooldown;
    const auto *breedable = getBreedable();
    // a baby able to breed waits a whole cooldown once it is grown
    if (breedable != nullptr && _component(ComponentId::IsBaby) != nullptr)
        cooldown = breedable->mCooldownTicks;
    else if (cooldown > 0)
        --cooldown;
    if (love <= 0)
        return;

    if (love % LOVE_HEARTS_INTERVAL == 0)
        owner.broadcastActorEvent(*this, EntityEventType::LoveHearts);
    love = cooldown > 0 ? 0 : love - 1;
    if (love == 0)
        _setFlag(owner, ActorFlag::InLove, false);
}

void MobActor::_tickGrowth(ServerNetworkHandler &owner) {
    const auto *ageable = _fields<EntityDefinitions::Ageable>(ComponentId::Ageable);
    // a duration of -1 never grows
    if (ageable == nullptr || ageable->mDurationTicks < 0.0f || mAgeableComponent->mGrown || mAgeableComponent->mPaused)
        return;

    int32_t &ageTicks = mAgeableComponent->mAgeTicks;
    if (++ageTicks < (int32_t) ageable->mDurationTicks)
        return;

    ageTicks = 0;
    mAgeableComponent->mGrown = true;
    // before the event: it can take the component away
    const json::Value *drops = _component(ComponentId::Ageable)->mJson->get("drop_items");
    std::vector<ItemStack> dropped;
    if (drops != nullptr && drops->isArray()) {
        for (const std::unique_ptr<json::Value> &item: drops->mArray) {
            LootDrop drop;
            LegacyItemMapper::splitData(item->string(), drop.mIdentifier, drop.mData);
            dropped.push_back(LootItems::toItemStack(owner, drop));
        }
    }
    EntityEvents::fireTrigger(owner, *this, ageable->mGrowUp);
    for (const ItemStack &item: dropped) {
        if (!item.isAir())
            owner.dropItem(owner.getLevelFor(*this), getPosition(), item, ItemActorHandler::randomDropMotion(),
                           ItemActorHandler::DROP_PICKUP_DELAY);
    }
}

void MobActor::_fireComponentEvent(ServerNetworkHandler &owner, const char *component) {
    EntityEvents::fireTrigger(owner, *this, getComponent(component), getTarget(owner));
}

void MobActor::_tickSensors(ServerNetworkHandler &owner) {
    if (mTargetAcquired) {
        mTargetAcquired = false;
        _fireComponentEvent(owner, "minecraft:on_target_acquired");
    }

    if (mTargetEscaped) {
        mTargetEscaped = false;
        _fireComponentEvent(owner, "minecraft:on_target_escape");
    }

    LookedAtSensor{}.tick(owner, *this);
    _tickEntitySensor(owner);
    _tickTargetNearbySensor(owner);
    _tickHurtOnCondition(owner);

    if (const auto *sensor = _fields<EntityDefinitions::EnvironmentSensor>(ComponentId::EnvironmentSensor))
        EntityEvents::fireSensor(owner, *this, *sensor);
}

EntitySensorComponent &MobActor::_entitySensor() {
    return _entity().get_or_emplace<EntitySensorComponent>();
}

void MobActor::_tickEntitySensor(ServerNetworkHandler &owner) {
    const auto *sensor = _fields<EntityDefinitions::EntitySensor>(ComponentId::EntitySensor);
    if (sensor == nullptr || sensor->mSubsensors.empty()) {
        _entity().remove<EntitySensorComponent>();
        return;
    }

    _entitySensor().mEntityCooldowns.resize(sensor->mSubsensors.size(), 0);
    for (size_t index = 0; index < sensor->mSubsensors.size(); ++index) {
        // an event can transfer the mob: look up the cooldown slot again after every callback
        int32_t &cooldown = _entitySensor().mEntityCooldowns[index];
        if (cooldown > 0) {
            --cooldown;
            continue;
        }

        const auto &subsensor = sensor->mSubsensors[index];
        // looking around costs the cooldown, whatever it finds
        if (subsensor.mCooldown > 0.0f)
            cooldown = secondsToTicks(subsensor.mCooldown);
        const std::optional<int32_t> count = _countSensedEntities(owner, *sensor, subsensor);
        if (!count.has_value() || *count < subsensor.mMinimumCount
            || (subsensor.mMaximumCount >= 0 && *count > subsensor.mMaximumCount)
            || (*count == 0 && !sensor->mFiresForNobody))
            continue;

        if (subsensor.mEvent)
            fireEvent(owner, *subsensor.mEvent);
    }
}

std::optional<int32_t> MobActor::_countSensedEntities(ServerNetworkHandler &owner,
                                                      const EntityDefinitions::EntitySensor &sensor,
                                                      const EntityDefinitions::EntitySensor::Subsensor &subsensor) {
    float horizontal = subsensor.mHorizontalRange;
    float vertical = subsensor.mVerticalRange;
    Vector3f center = getPosition();
    if (sensor.mRelativeRange) {
        const AxisAlignedBB box = ActorPushSystem::boundingBoxOf(*this);
        center = Vector3f((box.mMinX + box.mMaxX) * 0.5f, (box.mMinY + box.mMaxY) * 0.5f,
                          (box.mMinZ + box.mMaxZ) * 0.5f);
        horizontal += (box.mMaxX - box.mMinX) * 0.5f;
        vertical += (box.mMaxY - box.mMinY) * 0.5f;
    }
    center.y += subsensor.mYOffset;
    const AxisAlignedBB area(center.x - horizontal, center.y - vertical, center.z - horizontal, center.x + horizontal,
                             center.y + vertical, center.z + horizontal);

    int32_t count = 0;
    bool failed = false;
    const auto sense = [&](const Actor &actor) {
        if (failed || &actor == this || !actor.sharesLevelWith(*this)
            || !area.intersectsWith(ActorPushSystem::boundingBoxOf(actor), 0.0f))
            return;
        if (subsensor.mFilter == nullptr || EntityFilter::test(*subsensor.mFilter, owner, *this, &actor))
            ++count;
        else
            failed = subsensor.mRequireAll;
    };

    owner.forEachPlayerNear(center, horizontal, [&](ServerPlayer &player) {
        if (player.isSpawned() && !player.isSpectator())
            sense(player);
    });
    // the index holds every actor around: the exact range is checked on each
    if (!sensor.mPlayersOnly)
        owner.forEachActorNear(center, horizontal, [&](ServerActor &actor) { sense(actor); });
    return failed ? std::nullopt : std::optional<int32_t>(count);
}

// minecraft:target_nearby_sensor, as the game runs it: the range is the gap between the two collision boxes, and
// the events fire on transitions only, from what the sensor saw on its previous tick:
// - on_inside_range: the target came closer than inside_range, or came back into sight there;
// - on_outside_range: it went farther than outside_range;
// - on_vision_lost_inside_range: it was in sight and no longer is, anywhere up to outside_range
void MobActor::_tickTargetNearbySensor(ServerNetworkHandler &owner) {
    const auto *sensor = _fields<EntityDefinitions::TargetNearbySensor>(ComponentId::TargetNearbySensor);
    const Actor *target = sensor == nullptr ? nullptr : getTarget(owner);
    if (target == nullptr) {
        _entity().remove<TargetNearbyComponent>();
        return;
    }

    auto &state = _entity().get_or_emplace<TargetNearbyComponent>();
    const float gap = boxDistanceTo(*target);
    const float gapSquared = gap * gap;
    const bool inside = gapSquared < sensor->mInsideRangeSquared;
    const bool outside = gapSquared > sensor->mOutsideRangeSquared;
    bool entered = false;
    bool lostSight = false;
    bool seen = false;
    if (sensor->mMustSee) {
        seen = canSee(owner, *target);
        if (inside && seen)
            entered = !state.mInsideRange || !state.mSeen;
        else if (!seen && !outside)
            lostSight = state.mSeen;
    } else {
        entered = inside && !state.mInsideRange;
    }
    const bool left = outside && !state.mOutsideRange;
    state = {inside, outside, seen};

    // one transition at most: entering needs inside, leaving outside, and losing sight not outside
    if (entered)
        EntityEvents::fireTrigger(owner, *this, sensor->mOnInsideRange, getTarget(owner));
    else if (left)
        EntityEvents::fireTrigger(owner, *this, sensor->mOnOutsideRange, getTarget(owner));
    else if (lostSight)
        EntityEvents::fireTrigger(owner, *this, sensor->mOnVisionLostInsideRange, getTarget(owner));
}

void MobActor::_tickHurtOnCondition(ServerNetworkHandler &owner) {
    const auto *conditions = _fields<EntityDefinitions::HurtOnCondition>(ComponentId::HurtOnCondition);
    if (conditions == nullptr)
        return;

    for (const auto &condition: *conditions) {
        if (condition.mFilter != nullptr && !EntityFilter::test(*condition.mFilter, owner, *this))
            continue;

        hurt(owner, condition.mDamage, ActorDamageSource::environment(condition.mDeathMessageKey, getName()));
        if (isDead())
            return;
    }
}

void MobActor::_tickNoActionTime(ServerNetworkHandler &owner) {
    ++mNoActionTime->mTicks;
    if (idlesFasterInLight() && getBrightness(owner.getLevelFor(*this)) > IDLE_BRIGHTNESS)
        mNoActionTime->mTicks += BRIGHT_IDLE_TICKS;
}

bool MobActor::_tickDespawn(ServerNetworkHandler &owner) {
    const auto *despawn = _fields<EntityDefinitions::Despawn>(ComponentId::Despawn);
    if (despawn == nullptr || !_shouldDespawn(owner, *despawn))
        return false;

    mDespawned = true;
    if (!despawn->mRemovesChildren)
        return true;

    for (const auto &entry: owner.getActorMap()) {
        auto *child = dynamic_cast<MobActor *>(entry.second.get());
        if (child != nullptr && child->getLeash().getHolderId() == getUniqueId() && child->sharesLevelWith(*this))
            child->despawn();
    }
    return true;
}

// the odds of a mob left alone come first, then how far the players are
bool MobActor::_shouldDespawn(ServerNetworkHandler &owner, const EntityDefinitions::Despawn &despawn) {
    if (despawn.mFilter == nullptr && isPersistent())
        return false;

    std::optional<float> nearest;
    for (const auto &entry: owner.getPlayers()) {
        const ServerPlayer &player = entry.second;
        if (!player.isSpawned() || player.isDead() || player.isSpectator() || !player.sharesLevelWith(*this))
            continue;
        const float distance = distanceSquaredTo(player);
        nearest = nearest.has_value() ? std::min(*nearest, distance) : distance;
    }
    // nobody in the dimension: nothing goes
    if (!nearest.has_value())
        return false;
    if (despawn.mFilter != nullptr)
        return EntityFilter::test(*despawn.mFilter, owner, *this);
    if (!despawn.mFromInactivity && !despawn.mFromChance && !despawn.mFromDistance && !despawn.mFromSimulationEdge)
        return true;

    bool leaves = despawn.mFromInactivity || despawn.mFromChance || despawn.mFromDistance;
    if (despawn.mFromInactivity && mNoActionTime->mTicks < despawn.mInactivityTicks)
        leaves = false;
    if (leaves && despawn.mFromChance && randomRange(0, despawn.mRandomChance - 1) != 0)
        leaves = false;
    if (despawn.mFromDistance && *nearest < despawn.mMinimumDistance * despawn.mMinimumDistance) {
        mNoActionTime->mTicks = 0;
        return false;
    }
    if (leaves)
        return true;
    if (!despawn.mFromDistance && !despawn.mFromSimulationEdge)
        return false;

    // the simulation reaches further than that around a player, on every side
    const float reach = std::min(SHORT_SIMULATION_REACH, despawn.mMaximumDistance);
    if (*nearest < reach * reach)
        return false;
    if (despawn.mFromDistance && *nearest >= despawn.mMaximumDistance * despawn.mMaximumDistance)
        return true;
    if (owner.getProperties().getTickDistance() <= SHORT_SIMULATION_CHUNKS)
        return true;
    if (!despawn.mFromSimulationEdge)
        return false;

    const Level &level = owner.getLevelFor(*this);
    const int32_t chunkX = (int32_t) std::floor(getPosition().x) >> 4;
    const int32_t chunkZ = (int32_t) std::floor(getPosition().z) >> 4;
    for (int32_t dx = -1; dx <= 1; ++dx) {
        for (int32_t dz = -1; dz <= 1; ++dz) {
            if (!level.isColumnActive(chunkX + dx, chunkZ + dz))
                return true;
        }
    }
    return false;
}

float MobActor::getMaxTurn() const {
    return _getDefinitionPhysics().mMovement.value_or(EntityDefinitions::MovementControl()).mMaxTurn;
}

float MobActor::getJumpPower() const {
    return _getDefinitionPhysics().mJump.mPower;
}

bool MobActor::canSee(ServerNetworkHandler &owner, const Actor &other) const {
    // target goals ask about the same pair several times a tick
    const int64_t tick = owner.getCurrentTick();
    if (mSightCache.mTick == tick && mSightCache.mTargetId == other.getRuntimeId())
        return mSightCache.mVisible;

    mSightCache.mTick = tick;
    mSightCache.mTargetId = other.getRuntimeId();
    mSightCache.mVisible = _traceSight(owner, other);
    return mSightCache.mVisible;
}

bool MobActor::_traceSight(ServerNetworkHandler &owner, const Actor &other) const {
    const Vector3f from = getPosition();
    const Vector3f to = other.getPosition();
    const ServerActor *otherActor = dynamic_cast<const ServerActor *>(&other);
    const float otherEyes = other.isPlayer() || otherActor == nullptr ? PLAYER_EYE_HEIGHT
                                                                      : otherActor->getSize().mHeight * SIGHT_EYE_RATIO;
    // the whole line, not points along it: a door or a pane is thinner than any step worth taking
    BlockClipHit hit;
    return !BlockClip::clip(owner.getLevelFor(*this),
                            Vector3f(from.x, from.y + getSize().mHeight * SIGHT_EYE_RATIO, from.z),
                            Vector3f(to.x, to.y + otherEyes, to.z), nullptr, hit);
}

void MobActor::onPushedBy(ServerNetworkHandler &owner, int64_t pusherId) {
    (void) owner;
    _entity().emplace_or_replace<PushedByComponent>(pusherId);
}

void MobActor::causeFallDamage(ServerNetworkHandler &owner, float distance) {
    Level &level = owner.getLevelFor(*this);
    const Vector3f position = getPosition();
    // the game takes the landing block a little under the feet rather than at them
    const Vector3f below(position.x, position.y - FALL_BLOCK_PROBE_DEPTH, position.z);
    const BlockState *landedOn = level.peekBlockPtr((int32_t) std::floor(below.x), (int32_t) std::floor(below.y),
                                                    (int32_t) std::floor(below.z));

    const Block *block = landedOn == nullptr ? nullptr : VanillaBlocks::fromIdentifier(landedOn->mName);
    float damage = computeFallDamage(block == nullptr ? distance : distance * block->getFallDistanceMultiplier());
    if (block != nullptr) {
        const std::optional<float> blockDamage = block->getFallDamage(*this, damage);
        if (blockDamage.has_value())
            damage = *blockDamage;
    }

    if (damage <= 0.0f)
        return;

    if (!hurt(owner, damage, ActorDamageSource::environment("death.fell.accident.generic", getName())))
        return;

    owner.playLevelSound(level, damage > FALL_BIG_DAMAGE ? FALL_BIG_SOUND : FALL_SMALL_SOUND, position,
                         getIdentifier());
    if (landedOn != nullptr)
        owner.playBlockSound(level, FALL_SOUND, position, BlockStateHasher::hash(landedOn->mName, landedOn->mStates),
                             getIdentifier());
}

namespace {
    std::string transformationTarget(const json::Value *transformation) {
        const json::Value *into = transformation == nullptr ? nullptr : transformation->get("into");
        return into != nullptr && into->isString() ? into->mString : std::string();
    }

    MobActor::DealsDamage dealsDamage(const json::Value &trigger) {
        const json::Value *deals = trigger.get("deals_damage");
        if (deals == nullptr)
            return MobActor::DealsDamage::Yes;
        if (!deals->isString())
            return deals->boolean(true) ? MobActor::DealsDamage::Yes : MobActor::DealsDamage::No;
        if (deals->mString == "no")
            return MobActor::DealsDamage::No;
        if (deals->mString == "no_but_side_effects_apply")
            return MobActor::DealsDamage::SideEffects;
        if (deals->mString == "no_but_entity_effects_apply")
            return MobActor::DealsDamage::EntityEffects;
        return MobActor::DealsDamage::Yes;
    }
}

// a refusing trigger answers every hit, the window after the last one included; the others wait for the damage
bool MobActor::senseDamage(ServerNetworkHandler &owner, float &amount, const ActorDamageSource &source) {
    mHitTransformation.clear();
    const json::Value *trigger = _damageTrigger(owner, amount, source);
    mSensedDamage = trigger == nullptr ? DealsDamage::Yes : dealsDamage(*trigger);
    if (mSensedDamage == DealsDamage::Yes)
        return true;

    _fireDamageTrigger(owner, *trigger, amount, source);
    return false;
}

bool MobActor::onDamageRefused(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) {
    const DealsDamage sensed = std::exchange(mSensedDamage, DealsDamage::Yes);
    if (sensed != DealsDamage::EntityEffects)
        return sensed == DealsDamage::SideEffects;
    if (!isAlive() || getNoDamageTicks() > 0)
        return false;

    // no damage whatever the listeners ask: the sensor refused it
    float damage = 0.0f;
    int32_t immunityTicks = HIT_IMMUNITY_TICKS;
    if (!owner.allowHit(*this, source, damage, immunityTicks))
        return false;

    setNoDamageTicks(immunityTicks);
    setLastDamageAmount(0.0f);
    owner.strikeThorns(*this, source);
    owner.knockBackFrom(*this, source, amount);
    owner.broadcastActorEvent(*this, EntityEventType::HurtWithoutDamage);
    return true;
}

float MobActor::adjustDamage(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) {
    const json::Value *trigger = amount > 0.0f ? _damageTrigger(owner, amount, source) : nullptr;
    if (trigger == nullptr)
        return amount;

    const float modified = amount + numberIn(trigger, "damage_modifier", 0.0f);
    if (modified <= 0.0f)
        return 0.0f;
    // what the modifier leaves never falls under one
    return std::max(1.0f, modified * numberIn(trigger, "damage_multiplier", 1.0f));
}

void MobActor::onDamageLanding(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) {
    const json::Value *trigger = _damageTrigger(owner, amount, source);
    if (trigger != nullptr)
        _fireDamageTrigger(owner, *trigger, amount, source);
}

const json::Value *MobActor::_damageTrigger(ServerNetworkHandler &owner, float amount,
                                            const ActorDamageSource &source) {
    const json::Value *sensor = getComponent(DAMAGE_SENSOR_COMPONENT);
    const json::Value *triggers = sensor == nullptr ? nullptr : sensor->get("triggers");
    if (triggers == nullptr || DamageCause::matches("self_destruct", source))
        return nullptr;

    Actor *other = source.mAttacker != nullptr ? source.mAttacker : source.mDamager;
    const EntityFilter::DamageScope damageScope(source, amount);
    const auto answers = [&](const json::Value &trigger) {
        const json::Value *cause = trigger.get("cause");
        if (cause != nullptr && cause->string() != NO_CAUSE && !DamageCause::matches(cause->string(), source))
            return false;

        const json::Value *onDamage = trigger.get("on_damage");
        const json::Value *filters = onDamage == nullptr ? nullptr : onDamage->get("filters");
        return filters == nullptr || EntityFilter::test(*filters, owner, *this, other);
    };
    if (!triggers->isArray())
        return answers(*triggers) ? triggers : nullptr;

    for (const std::unique_ptr<json::Value> &entry: triggers->mArray) {
        if (entry != nullptr && answers(*entry))
            return entry.get();
    }
    return nullptr;
}

void MobActor::_fireDamageTrigger(ServerNetworkHandler &owner, const json::Value &trigger, float amount,
                                  const ActorDamageSource &source) {
    const json::Value *sound = trigger.get("on_damage_sound_event");
    const std::string soundEvent = sound == nullptr ? std::string() : sound->string();
    const std::string before = transformationTarget(getComponent(ComponentId::Transformation));
    {
        const EntityFilter::DamageScope damageScope(source, amount);
        EntityEvents::fireTrigger(owner, *this, trigger.get("on_damage"),
                                  source.mAttacker != nullptr ? source.mAttacker : source.mDamager);
    }
    const std::string after = transformationTarget(getComponent(ComponentId::Transformation));
    if (after != before)
        mHitTransformation = after;
    if (!soundEvent.empty())
        playDefinitionSound(owner, soundEvent);
}

void MobActor::_tickBreakBlocks(ServerNetworkHandler &owner) {
    // its paths go through the same blocks
    const std::unordered_set<std::string> &breakable = getNavigation().getOptions().mBreakableBlocks;
    if (breakable.empty())
        return;

    Level &level = owner.getLevelFor(*this);
    if (!level.getGameRules().getBool("mobgriefing"))
        return;

    AxisAlignedBB box = ActorPushSystem::boundingBoxOf(*this);
    box.mMinX -= BREAK_BLOCKS_MARGIN;
    box.mMaxX += BREAK_BLOCKS_MARGIN;
    box.mMinZ -= BREAK_BLOCKS_MARGIN;
    box.mMaxZ += BREAK_BLOCKS_MARGIN;
    const int32_t maxX = (int32_t) std::ceil(box.mMaxX);
    const int32_t maxY = (int32_t) std::ceil(box.mMaxY);
    const int32_t maxZ = (int32_t) std::ceil(box.mMaxZ);
    for (int32_t x = (int32_t) std::floor(box.mMinX); x <= maxX; x++) {
        for (int32_t z = (int32_t) std::floor(box.mMinZ); z <= maxZ; z++) {
            for (int32_t y = (int32_t) std::floor(box.mMinY); y <= maxY; y++) {
                const BlockState *state = level.peekBlockPtr(x, y, z);
                if (state == nullptr || breakable.count(state->mName) == 0)
                    continue;
                // no outline shapes here: a block without collision counts as its whole cell
                AxisAlignedBB shape = BlockShape::getShapeAt(*state, x, y, z, this);
                if (shape.mMaxY <= shape.mMinY)
                    shape = AxisAlignedBB((float) x, (float) y, (float) z, (float) x + 1.0f, (float) y + 1.0f,
                                          (float) z + 1.0f);
                if (!box.intersectsWith(shape))
                    continue;
                const BlockState broken = *state;
                BlockActionHandler::destroyBlock(owner, level, Vector3i(x, y, z), broken, true, ItemStack::air(),
                                                 this);
            }
        }
    }
}

void MobActor::_copyComponentsTo(entt::handle destination) const {
    ServerActor::_copyComponentsTo(destination);
    const auto source = _entity();
    destination.emplace<ActorDataBoundingBoxComponent>(*mBoxData);
    destination.emplace<OffsetsComponent>(_offsetsIn(getSize()));
    destination.emplace<BreedableComponent>(*mBreedableComponent);
    destination.emplace<AgeableComponent>(*mAgeableComponent);
    destination.emplace<InteractComponent>(*mInteract);
    if (mGrowsCrop != nullptr)
        destination.emplace<GrowsCropComponent>(*mGrowsCrop);
    if (const auto *bribe = source.try_get<BribeableComponent>())
        destination.emplace<BribeableComponent>(*bribe);
    if (const auto *angry = source.try_get<AngryComponent>())
        destination.emplace<AngryComponent>(*angry);
    if (const auto *ambient = source.try_get<AmbientSoundServerComponent>())
        destination.emplace<AmbientSoundServerComponent>(*ambient);
    if (const auto *heartbeat = source.try_get<HeartbeatServerComponent>())
        destination.emplace<HeartbeatServerComponent>(*heartbeat);
    if (const auto *home = source.try_get<HomeComponent>())
        destination.emplace<HomeComponent>(*home);
    if (const auto *anger = source.try_get<AngerLevelComponent>())
        destination.emplace<AngerLevelComponent>(*anger);
    if (const auto *suspect = source.try_get<SuspectTrackingComponent>())
        destination.emplace<SuspectTrackingComponent>(*suspect);
    if (isPanicking())
        destination.emplace<IsPanickingFlagComponent>();
    if (canSeeInvisible())
        destination.emplace<CanSeeInvisibleFlagComponent>();
    if (isChasingDuringPlay())
        destination.emplace<IsChasingDuringPlayFlagComponent>();
    if (const auto *drying = source.try_get<DryingOutTimerComponent>())
        destination.emplace<DryingOutTimerComponent>(*drying);
    if (const auto *notifier = source.try_get<InsideBlockNotifierComponent>())
        destination.emplace<InsideBlockNotifierComponent>(*notifier);
    if (const auto *transformation = source.try_get<TransformationComponent>())
        destination.emplace<TransformationComponent>(*transformation);
    if (const auto *opened = source.try_get<OpenDoorAnnotationComponent>())
        destination.emplace<OpenDoorAnnotationComponent>(*opened);
    if (const auto *breaking = source.try_get<BreakDoorAnnotationComponent>())
        destination.emplace<BreakDoorAnnotationComponent>(*breaking);
    if (const auto *giveable = source.try_get<GiveableComponent>())
        destination.emplace<GiveableComponent>(*giveable);
    if (const auto *trust = source.try_get<TrustComponent>())
        destination.emplace<TrustComponent>(*trust);
    if (const auto *genetics = source.try_get<GeneticsComponent>())
        destination.emplace<GeneticsComponent>(*genetics);
    destination.emplace<SitComponent>(*mSitComponent);
    destination.emplace<MountTamingComponent>(*mMountTamingComponent);
    destination.emplace<BreathableComponent>(*mBreathing);
    destination.emplace<NoActionTimeComponent>(*mNoActionTime);
    destination.emplace<MobDefinitionComponent>(source.get<MobDefinitionComponent>());
    if (const auto *selector = source.try_get<GoalSelectorComponent>())
        destination.emplace<GoalSelectorComponent>(*selector);
    destination.emplace<NavigationComponent>(*mNavigation);
    destination.emplace<MoveControlComponent>(*mMoveControl);
    destination.emplace<LookControlComponent>(*mLookControl);
    destination.emplace<JumpControlComponent>(*mJumpControl);
    destination.emplace<BodyControlComponent>(*mBodyControl);
    destination.emplace<LocalMoveVelocityComponent>(*mLocalMoveVelocity);
    destination.emplace<MovementSpeedComponent>(*mTravelSpeed);
    destination.emplace<MobJumpComponent>(*mJump);
    if (isJumping())
        destination.emplace<MobIsJumpingFlagComponent>();
    if (const auto *cooldown = source.try_get<DashCooldownTimerComponent>())
        destination.emplace<DashCooldownTimerComponent>(*cooldown);
    if (const auto *stand = source.try_get<HorseStandCounterComponent>())
        destination.emplace<HorseStandCounterComponent>(*stand);
    if (const auto *strength = source.try_get<StrengthComponent>())
        destination.emplace<StrengthComponent>(*strength);
    if (const auto *boost = source.try_get<BoostableComponent>())
        destination.emplace<BoostableComponent>(*boost);
    if (const auto *hop = source.try_get<JumpTicksComponent>()) {
        destination.emplace<JumpTicksComponent>(*hop);
        destination.emplace<ActorDataJumpDurationComponent>(source.get<ActorDataJumpDurationComponent>());
    }
    if (const auto *sensor = source.try_get<EntitySensorComponent>())
        destination.emplace<EntitySensorComponent>(*sensor);
    if (const auto *nearby = source.try_get<TargetNearbyComponent>())
        destination.emplace<TargetNearbyComponent>(*nearby);
    if (const auto *lookedAt = source.try_get<LookedAtComponent>())
        destination.emplace<LookedAtComponent>(*lookedAt);
    const auto *state = source.try_get<DamageOverTimeComponent>();
    if (state != nullptr && state->mSource != nullptr)
        destination.emplace<DamageOverTimeComponent>(*state);
    const auto *timer = source.try_get<TimerComponent>();
    if (timer != nullptr && (timer->mSource != nullptr || timer->mLoaded))
        destination.emplace<TimerComponent>(*timer);
    const auto *scheduler = source.try_get<SchedulerComponent>();
    if (scheduler != nullptr && scheduler->mSource != nullptr)
        destination.emplace<SchedulerComponent>(*scheduler);
    const auto *attackCooldown = source.try_get<AttackCooldownComponent>();
    if (attackCooldown != nullptr && attackCooldown->mSource != nullptr)
        destination.emplace<AttackCooldownComponent>(*attackCooldown);
    if (const auto spawner = _findEntitySpawner())
        destination.emplace<SpawnActorComponent>(spawner);
    const auto *aura = source.try_get<MobEffectComponent>();
    if (aura != nullptr && aura->mNextTick)
        destination.emplace<MobEffectComponent>(*aura);
    if (const auto *teleport = source.try_get<TeleportComponent>())
        destination.emplace<TeleportComponent>(*teleport);
    destination.emplace<ActorEquipmentComponent>(*mEquipment);
    const auto *equipmentChanged = source.try_get<OnEquipmentChangedComponent>();
    if (equipmentChanged != nullptr && equipmentChanged->mItems != nullptr)
        destination.emplace<OnEquipmentChangedComponent>(*equipmentChanged);
}

void MobActor::_bindComponents() noexcept {
    ServerActor::_bindComponents();
    const auto entity = _entity();
    mBoxData = &entity.get<ActorDataBoundingBoxComponent>();
    mOffsets = &entity.get<OffsetsComponent>();
    mBreedableComponent = &entity.get<BreedableComponent>();
    mAgeableComponent = &entity.get<AgeableComponent>();
    mInteract = &entity.get<InteractComponent>();
    mGrowsCrop = entity.try_get<GrowsCropComponent>();
    mSitComponent = &entity.get<SitComponent>();
    mMountTamingComponent = &entity.get<MountTamingComponent>();
    mBreathing = &entity.get<BreathableComponent>();
    mNoActionTime = &entity.get<NoActionTimeComponent>();
    mEquipment = &entity.get<ActorEquipmentComponent>();
    mNavigation = &entity.get<NavigationComponent>();
    mMoveControl = &entity.get<MoveControlComponent>();
    mLookControl = &entity.get<LookControlComponent>();
    mJumpControl = &entity.get<JumpControlComponent>();
    mBodyControl = &entity.get<BodyControlComponent>();
    mLocalMoveVelocity = &entity.get<LocalMoveVelocityComponent>();
    mTravelSpeed = &entity.get<MovementSpeedComponent>();
    mJump = &entity.get<MobJumpComponent>();
}

OffsetsComponent MobActor::_offsetsIn(const ActorSize &size) const {
    const AABBRelativeSizeUpdateComponent shares = getPointShares();
    OffsetsComponent offsets;
    offsets.mHead = Vector3f(0.0f, shares.mHeadUp * size.mHeight, shares.mHeadAhead * size.mWidth);
    offsets.mBreathing = Vector3f(0.0f, shares.mBreathingUp * size.mHeight, shares.mBreathingAhead * size.mWidth);
    return offsets;
}

void MobActor::sizeChanged() {
    *mOffsets = _offsetsIn(getSize());
}

void MobActor::setLocalMoveVelocity(std::optional<float> side, std::optional<float> up, std::optional<float> forward) {
    Vector3f &velocity = mLocalMoveVelocity->mValue;
    velocity = Vector3f(side.value_or(velocity.x), up.value_or(velocity.y), forward.value_or(velocity.z));
}

bool MobActor::isImmobile() const {
    return getFlags().get(ActorFlag::Rearing) && isOnGround() && !isJumping()
           && !_entity().all_of<JumpPendingScaleComponent>();
}

bool MobActor::isJumping() const {
    return _entity().all_of<MobIsJumpingFlagComponent>();
}

void MobActor::setJumping(bool jumping) {
    if (jumping)
        _entity().emplace_or_replace<MobIsJumpingFlagComponent>();
    else
        _entity().remove<MobIsJumpingFlagComponent>();
}

void MobActor::setTravelSpeed(float speed) {
    mTravelSpeed->mSpeed = speed;
    mLocalMoveVelocity->mValue.z = speed;
}

void MobActor::_tickDamageOverTime(ServerNetworkHandler &owner) {
    const auto *source = _component(ComponentId::DamageOverTime);
    const auto entity = _entity();
    if (source == nullptr) {
        entity.remove<DamageOverTimeComponent>();
        return;
    }

    const auto &fields = std::get<EntityDefinitions::DamageOverTime>(source->mFields);
    auto &state = entity.get_or_emplace<DamageOverTimeComponent>();
    if (state.mSource != source) {
        state.mSource = source;
        state.mHurtCountdown = hurtIntervalTicks(fields);
    }

    // a dead mob keeps counting down; the countdown only restarts on a hurt
    if (--state.mHurtCountdown > 0 || !isAlive())
        return;

    state.mHurtCountdown = hurtIntervalTicks(fields);
    const float damage = (float) (int32_t) fields.mDamagePerHurt;
    hurt(owner, damage, ActorDamageSource::environment("death.attack.generic", getName()));
}

void MobActor::_tickScheduler(ServerNetworkHandler &owner) {
    const auto *source = _component(ComponentId::Scheduler);
    const auto entity = _entity();
    auto *state = entity.try_get<SchedulerComponent>();
    if (source == nullptr) {
        if (state != nullptr)
            entity.remove<SchedulerComponent>();
        return;
    }
    if (state == nullptr)
        state = &entity.emplace<SchedulerComponent>();
    if (source != state->mSource)
        *state = SchedulerComponent{source};

    const auto &events = std::get<EntityDefinitions::Scheduler>(source->mFields);
    const auto holds = [this, &owner](const EntityDefinitions::ScheduledEvent &entry) {
        return entry.mFilter == nullptr || EntityFilter::test(*entry.mFilter, owner, *this);
    };

    // nothing fires while the last event's filters still hold: it runs once per change of slot
    const int32_t count = (int32_t) events.size();
    const int32_t previous = state->mScheduledEvent;
    if (previous >= 0 && previous < count && holds(events[(size_t) previous]))
        return;

    state->mScheduledEvent = -1;
    for (int32_t index = 0; index < count; ++index) {
        const auto &entry = events[(size_t) index];
        if (!holds(entry))
            continue;

        state->mScheduledEvent = index;
        EntityEvents::fireTrigger(owner, *this, entry.mTrigger);
        return;
    }
}

void MobActor::_tickAttackCooldown(ServerNetworkHandler &owner) {
    const auto *source = _component(ComponentId::AttackCooldown);
    const auto entity = _entity();
    if (source == nullptr) {
        entity.remove<AttackCooldownComponent>();
        return;
    }

    auto &state = entity.get_or_emplace<AttackCooldownComponent>();
    const auto &fields = std::get<EntityDefinitions::AttackCooldown>(source->mFields);
    if (state.mSource != source) {
        const float minimum = fields.mMinimumSeconds;
        const float maximum = fields.mMaximumSeconds;
        const float seconds = maximum > minimum ? std::uniform_real_distribution<float>(minimum, maximum)(lifecycleRandom())
                                                 : minimum;
        state = {source, secondsToTicks(seconds)};
    }

    if (state.mTicksRemaining > 0 && --state.mTicksRemaining == 0)
        EntityEvents::fireTrigger(owner, *this, fields.mTrigger);
}

int32_t MobActor::getAirSupply() const {
    const int32_t supply = mBreathing->mAirSupply;
    return supply == BreathableComponent::UNSET_AIR_SUPPLY ? getMaxAirSupply() : supply;
}

void MobActor::setAirSupply(int32_t ticks) {
    mBreathing->mAirSupply = ticks;
}

int32_t MobActor::getMaxAirSupply() const {
    const auto *source = _component(ComponentId::Breathable);
    if (source == nullptr)
        return EntityDefinitions::Breathable{}.mTotalSupplyTicks;
    return std::get<EntityDefinitions::Breathable>(source->mFields).mTotalSupplyTicks;
}

LiquidInfo MobActor::_liquidAtHead(Level &level) const {
    const Vector3f position = getPosition();
    const float eyes = position.y + getOffsets().mBreathing.y;
    const float block = std::floor(eyes);
    const LiquidInfo info = level.getLiquidInfo((int32_t) std::floor(position.x), (int32_t) block,
                                                (int32_t) std::floor(position.z));
    // a bubble column fills its block, a liquid stops at its surface
    return info.bubble || eyes < block + 1.0f - (info.height - FULL_LIQUID_HEIGHT) ? info : LiquidInfo();
}

bool MobActor::isHeadInWater(Level &level) const {
    const LiquidInfo info = _liquidAtHead(level);
    return info.water || info.bubble;
}

void MobActor::_tickBreathing(ServerNetworkHandler &owner) {
    const auto *source = _component(ComponentId::Breathable);
    if (source == nullptr)
        return;

    const auto &breathable = std::get<EntityDefinitions::Breathable>(source->mFields);
    const int32_t totalSupply = breathable.mTotalSupplyTicks;
    if (mBreathing->mAirSupply == BreathableComponent::UNSET_AIR_SUPPLY || mBreathing->mAirSupply > totalSupply)
        mBreathing->mAirSupply = totalSupply;

    const LiquidInfo around = _liquidAtHead(owner.getLevelFor(*this));

    bool breathing;
    if (around.water && !around.bubble)
        breathing = breathable.mBreathesWater || hasEffect(MobEffectId::WaterBreathing)
                    || hasEffect(MobEffectId::ConduitPower);
    else if (around.lava)
        breathing = breathable.mBreathesLava;
    else
        breathing = breathable.mBreathesAir;

    _setFlag(owner, ActorFlag::Breathing, breathing);

    if (breathing) {
        const auto refilled = (int64_t) mBreathing->mAirSupply + AIR_REFILL_PER_TICK;
        mBreathing->mAirSupply = (int32_t) std::min<int64_t>(totalSupply, refilled);
        return;
    }

    if (--mBreathing->mAirSupply > DROWNING_AIR)
        return;

    mBreathing->mAirSupply = 0;
    if (owner.getWorldFor(*this).getOverworld().getGameRules().getBool("drowningdamage"))
        hurt(owner, DROWNING_DAMAGE, ActorDamageSource::environment("death.attack.drown", getName()));
}

void MobActor::_updateMaxAutoStep(Level &level) {
    const DefinitionPhysics &definition = _getDefinitionPhysics();
    if (!definition.mHasAutoStep)
        return;

    float step = mRideControl.mSteered ? definition.mControlledAutoStep : definition.mAutoStep;
    // a block that holds the jumps back holds the steps too
    if (isOnGround() && MovementPhysics::jumpFactor(level, getPosition()) < 1.0f)
        step = definition.mJumpPreventedAutoStep;
    _entity().get_or_emplace<MaxAutoStepComponent>().mMaxStep = step;
}

void MobActor::startHopAnimation(int8_t ticks) {
    const entt::handle entity = _entity();
    entity.emplace_or_replace<JumpTicksComponent>();
    // a hop as long as the one still drawn is not told again
    auto &duration = entity.get_or_emplace<ActorDataJumpDurationComponent>();
    if (duration.mTicks == ticks)
        return;
    duration.mTicks = ticks;
    markDataDirty(ActorFlags::JUMP_DURATION_DATA_ID);
}

void MobActor::_tickHopAnimation() {
    const entt::handle entity = _entity();
    auto *hop = entity.try_get<JumpTicksComponent>();
    if (hop == nullptr)
        return;

    if (hop->mTicks < entity.get<ActorDataJumpDurationComponent>().mTicks) {
        hop->mTicks++;
        return;
    }
    entity.remove<JumpTicksComponent, ActorDataJumpDurationComponent>();
    markDataDirty(ActorFlags::JUMP_DURATION_DATA_ID);
}

void MobActor::_tickFlopping(ServerNetworkHandler &owner) {
    const std::optional<MobFlop> flop = getFlop();
    if (!flop.has_value())
        return;

    Level &level = owner.getLevelFor(*this);
    const Vector3f position = getPosition();
    Vector3f motion = getMotion();
    if (!isOnGround() || MobTravelSystem::liquidAround(level, *this).water) {
        const LiquidInfo above = level.getLiquidInfo((int32_t) std::floor(position.x),
                                                     (int32_t) std::floor(position.y + 1.0f),
                                                     (int32_t) std::floor(position.z));
        if (flop->mFallsUncovered && !above.water && !above.bubble && !hasEffect(MobEffectId::Levitation)) {
            motion.y -= UNCOVERED_PULL;
            setMotion(motion);
        }
        return;
    }

    std::uniform_real_distribution<float> spread(-flop->mHorizontal, flop->mHorizontal);
    motion.x += spread(lifecycleRandom());
    motion.y += flop->mVertical * MovementPhysics::jumpFactor(level, position);
    motion.z += spread(lifecycleRandom());
    setMotion(motion);
    Vector3f rotation = getRotation();
    rotation.y = std::uniform_real_distribution<float>(0.0f, 360.0f)(lifecycleRandom());
    setRotation(rotation);
    setOnGround(false);
    playDefinitionSound(owner, FLOP_SOUND);
}

bool MobActor::canWalk() const {
    return _getDefinitionPhysics().mWalks;
}

void MobActor::_tickShaking(ServerNetworkHandler &owner) {
    _setFlag(owner, ActorFlag::Shaking, getComponent(ComponentId::IsShaking) != nullptr);
}

void MobActor::onKilledActor(ServerNetworkHandler &owner, Actor &victim) {
    const json::Value *celebrate = getComponent(CELEBRATE_HUNT_COMPONENT);
    const json::Value *targets = celebrate == nullptr ? nullptr : celebrate->get("celebration_targets");
    const MobActor *victimMob = dynamic_cast<const MobActor *>(&victim);
    if (celebrate == nullptr
        || (targets != nullptr && (victimMob == nullptr || !EntityFilter::test(*targets, owner, *victimMob, this))))
        return;

    _startCelebration(owner, *celebrate);
    const json::Value *broadcast = celebrate->get("broadcast");
    if (broadcast == nullptr || !broadcast->boolean(false))
        return;

    const float radius = numberIn(celebrate, "radius", 0.0f);
    for (auto &entry: owner.getActorMap()) {
        MobActor *ally = dynamic_cast<MobActor *>(entry.second.get());
        if (ally == nullptr || ally == this || !ally->isAlive() || !ally->sharesLevelWith(*this)
            || distanceSquaredTo(*ally) > radius * radius || std::strcmp(ally->getIdentifier(), getIdentifier()) != 0)
            continue;

        const json::Value *allyCelebrate = ally->getComponent(CELEBRATE_HUNT_COMPONENT);
        if (allyCelebrate != nullptr)
            ally->_startCelebration(owner, *allyCelebrate);
    }
}

void MobActor::_startCelebration(ServerNetworkHandler &owner, const json::Value &component) {
    mCelebrationComponent = &component;
    mCelebrationTicks = secondsToTicks(numberIn(&component, "duration", 0.0f));
    mCelebrationSoundTicks = 0;
    _setFlag(owner, ActorFlag::Celebrating, true);
}

void MobActor::_tickCelebration(ServerNetworkHandler &owner) {
    if (mCelebrationTicks <= 0)
        return;

    if (getComponent(CELEBRATE_HUNT_COMPONENT) != mCelebrationComponent || --mCelebrationTicks <= 0) {
        mCelebrationTicks = 0;
        mCelebrationComponent = nullptr;
        _setFlag(owner, ActorFlag::Celebrating, false);
        return;
    }

    const json::Value *sound = mCelebrationComponent->get("celebrate_sound");
    if (sound == nullptr || --mCelebrationSoundTicks > 0)
        return;

    playDefinitionSound(owner, sound->string());
    const json::Value *interval = mCelebrationComponent->get("sound_interval");
    const float minimum = numberIn(interval, "range_min", 0.0f);
    const float maximum = numberIn(interval, "range_max", minimum);
    mCelebrationSoundTicks = secondsToTicks(
            maximum > minimum ? std::uniform_real_distribution<float>(minimum, maximum)(lifecycleRandom()) : minimum);
}

ServerPlayer *MobActor::getOwner(ServerNetworkHandler &owner) const {
    if (!isTamed())
        return nullptr;

    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &player = entry.second;
        if (isOwnedBy(player) && player.isSpawned() && !player.isDead() && player.sharesLevelWith(*this)
            && !player.isSpectator())
            return &player;
    }
    return nullptr;
}

bool MobActor::canSwim() const {
    return _getDefinitionPhysics().mSwims;
}

bool MobActor::canBeAffected(MobEffectId id) const {
    const json::Value *immunity = getComponent(MOB_EFFECT_IMMUNITY_COMPONENT);
    const json::Value *effects = immunity == nullptr ? nullptr : immunity->get("mob_effects");
    if (effects == nullptr || !effects->isArray())
        return true;

    for (const std::unique_ptr<json::Value> &entry: effects->mArray) {
        MobEffectId listed;
        if (entry != nullptr && entry->isString() && parseDefinitionMobEffect(entry->mString, listed) && listed == id)
            return false;
    }
    return true;
}

PhysicsComponent MobActor::getPhysics() const {
    PhysicsComponent physics = ServerActor::getPhysics();
    const DefinitionPhysics &definition = _getDefinitionPhysics();
    physics.mHasCollision = definition.mHasCollision;
    physics.mSwims = definition.mSwims;
    physics.mFloatsInLiquid = mGoalSelector != nullptr && mGoalSelector->keepsAfloat();
    physics.mClimbsLadders = definition.mClimbsLadders;
    physics.mClimbsWalls = definition.mClimbsWalls && getFlags().get(ActorFlag::WallClimbing);
    physics.mBlockClimber = definition.mBlockClimber;
    physics.mGravityAfterMove = true;
    physics.mDefinitionFriction = definition.mDefinitionFriction;
    physics.mBounciness = definition.mBounciness;
    physics.mFrictionModifier = definition.mFrictionModifier;
    physics.mAirDragModifier = definition.mAirDragModifier;
    physics.mUniformAirDrag = definition.mUniformAirDrag;
    if (definition.mHasAutoStep) {
        const auto *step = _entity().try_get<MaxAutoStepComponent>();
        physics.mStepHeight = step == nullptr ? definition.mAutoStep : step->mMaxStep;
    }
    physics.mBuoyancy = definition.mBuoyancy;
    physics.mAirSpeed = definition.mAirSpeed;
    physics.mUnderwaterSpeed = definition.mUnderwaterSpeed;
    physics.mLavaSpeed = definition.mLavaSpeed;
    physics.mWaterDrag = definition.mWaterDrag;
    physics.mFloatNavigation = definition.mFloatNavigation;
    physics.mWalksInLava = getNavigation().getOptions().mCanWalkInLava;
    physics.mCanSink = getNavigation().getOptions().mCanSink;
    return physics;
}

bool MobActor::hasGravity() const {
    return _getDefinitionPhysics().mHasGravity && !getNavigation().suspendsGravity();
}

const MobActor::DefinitionPhysics &MobActor::_getDefinitionPhysics() const {
    if (mDefinitionState->mComponentsDirty)
        _rebuildComponents();
    if (!mDefinitionPhysicsStale)
        return mDefinitionPhysics;

    DefinitionPhysics &definition = mDefinitionPhysics;
    definition = DefinitionPhysics();
    // has_collision false: the vex moves straight through blocks
    const json::Value *physics = getComponent(PHYSICS_COMPONENT);
    const json::Value *collision = physics == nullptr ? nullptr : physics->get("has_collision");
    definition.mHasCollision = collision == nullptr || collision->boolean(true);
    const json::Value *gravity = physics == nullptr ? nullptr : physics->get("has_gravity");
    definition.mHasGravity = gravity == nullptr || gravity->boolean(true);
    definition.mMovement = getBuiltInMovement();
    for (const ComponentId kind: MOVEMENT_COMPONENTS) {
        if (const auto *movement = _fields<EntityDefinitions::MovementControl>(kind)) {
            definition.mMovement = *movement;
            break;
        }
    }
    // the hover control takes the gravity away on every tick
    if (definition.mMovement.has_value()
        && definition.mMovement->mKind == EntityDefinitions::MovementControl::Kind::Hover)
        definition.mHasGravity = false;
    if (const auto *jump = _fields<EntityDefinitions::StaticJump>(ComponentId::StaticJump))
        definition.mJump = *jump;
    else if (getComponent(DYNAMIC_JUMP_COMPONENT) != nullptr)
        definition.mJump.mPower = DYNAMIC_JUMP_POWER;

    bool firstNavigation = true;
    for (const ComponentId kind: NAVIGATION_COMPONENTS) {
        if (const auto *navigation = _fields<EntityDefinitions::NavigationCapabilities>(kind)) {
            if (firstNavigation) {
                definition.mWalks = navigation->mCanWalk;
                firstNavigation = false;
            }
            definition.mSwims |= navigation->mCanSwim;
        }
    }
    definition.mClimbsLadders = getComponent(CAN_CLIMB_COMPONENT) != nullptr;
    definition.mClimbsWalls = _component(ComponentId::NavigationClimb) != nullptr;
    definition.mBlockClimber = getComponent(BLOCK_CLIMBER_COMPONENT) != nullptr;
    definition.mYawFollowsHead = getComponent(YAW_FOLLOWS_HEAD_COMPONENT) != nullptr;

    const json::Value *bounciness = getComponent(BOUNCINESS_COMPONENT);
    const json::Value *friction = getComponent(FRICTION_MODIFIER_COMPONENT);
    const json::Value *airDrag = getComponent(AIR_DRAG_MODIFIER_COMPONENT);
    definition.mDefinitionFriction = bounciness != nullptr || friction != nullptr || airDrag != nullptr;
    definition.mBounciness = numberIn(bounciness, "value", definition.mBounciness);
    definition.mFrictionModifier = numberIn(friction, "value", definition.mFrictionModifier);
    definition.mAirDragModifier = numberIn(airDrag, "value", definition.mAirDragModifier);
    definition.mUniformAirDrag = getComponent(UNIFORM_AIR_DRAG_COMPONENT) != nullptr;

    if (const json::Value *step = getComponent(AUTO_STEP_COMPONENT)) {
        definition.mHasAutoStep = true;
        definition.mAutoStep = numberIn(step, "base_value", definition.mAutoStep);
        definition.mControlledAutoStep = numberIn(step, "controlled_value", definition.mControlledAutoStep);
        definition.mJumpPreventedAutoStep = numberIn(step, "jump_prevented_value", definition.mJumpPreventedAutoStep);
    }

    definition.mAirSpeed = numberIn(getComponent(FLYING_SPEED_COMPONENT), "value", definition.mAirSpeed);
    definition.mUnderwaterSpeed =
            numberIn(getComponent(UNDERWATER_MOVEMENT_COMPONENT), "value", definition.mUnderwaterSpeed);
    definition.mLavaSpeed = numberIn(getComponent(LAVA_MOVEMENT_COMPONENT), "value", definition.mLavaSpeed);
    definition.mWaterDrag = numberIn(getComponent(WATER_MOVEMENT_COMPONENT), "drag_factor", definition.mWaterDrag);
    definition.mFloatNavigation = getComponent(FLOAT_NAVIGATION_COMPONENT) != nullptr;

    definition.mBuoyancy = BuoyancySystem::read(getComponent(BUOYANT_COMPONENT));
    mDefinitionPhysicsStale = false;
    return definition;
}

const PushableByEntityPresets &MobActor::getPushPresets() const {
    static const PushableByEntityPresets noPresets;
    const auto *fields = _fields<std::shared_ptr<const PushableByEntityPresets>>(ComponentId::PushableByEntity);
    return fields == nullptr ? noPresets : **fields;
}

float MobActor::getPushThrough() const {
    const auto *fields = _fields<EntityDefinitions::PushThrough>(ComponentId::PushThrough);
    return fields == nullptr ? 0.0f : fields->mValue;
}

const EntityDefinitions::Breedable *MobActor::getBreedable() const {
    const auto *fields = _fields<std::shared_ptr<const EntityDefinitions::Breedable>>(ComponentId::Breedable);
    return fields == nullptr ? nullptr : fields->get();
}

bool MobActor::_isMountInventory() const {
    const auto *inventory = _fields<EntityDefinitions::Inventory>(ComponentId::Inventory);
    return inventory != nullptr && inventory->mMount;
}

size_t MobActor::getEquippableSlotCount() const {
    const auto *equippable = _fields<EntityDefinitions::Equippable>(ComponentId::Equippable);
    return equippable == nullptr ? 0 : equippable->mSlots.size();
}

int MobActor::_equippableSlotCount() const {
    return (int) std::min(getEquippableSlotCount(), (size_t) MAX_EQUIPPABLE_SLOTS);
}

Container *MobActor::getEntityContainer() {
    if (!_isMountInventory() || !isTamed() || getInventoryCapacity() <= 0)
        return nullptr;
    getEquipment().ensureInventorySize(getInventoryCapacity());
    return &mInventoryView;
}

int MobActor::getInventoryStrength() const {
    const auto *strength = _fields<EntityDefinitions::Strength>(ComponentId::Strength);
    const int maximum = strength == nullptr ? 5 : std::clamp((int) strength->mMaximum, 0, 255);
    if (const auto *loaded = _entity().try_get<StrengthComponent>())
        return std::clamp(loaded->mValue, 0, maximum);
    const int value = strength == nullptr ? 0 : (int) strength->mValue;
    return std::clamp(value, 0, maximum);
}

int MobActor::getInventoryCapacity() const {
    const auto *inventory = _fields<EntityDefinitions::Inventory>(ComponentId::Inventory);
    if (inventory == nullptr)
        return 0;
    const int base = std::clamp((int) inventory->mSize, 0, 256);
    const int perStrength = std::clamp((int) inventory->mSlotsPerStrength, 0, 256);
    // a bred llama has no strength, so its chest holds nothing: the client reads the same 0
    if (inventory->mMount && perStrength > 0)
        return std::min(256, _equippableSlotCount() + getInventoryStrength() * perStrength);
    return base;
}

Container &MobActor::getInventoryContainer() {
    getEquipment().ensureInventorySize(getInventoryCapacity());
    return mInventoryView;
}

std::vector<ItemStack> MobActor::getEquippableItems() const {
    std::vector<ItemStack> items;
    const int count = _equippableSlotCount();
    items.reserve((size_t) count);
    for (int index = 0; index < count; ++index)
        items.push_back(_equippableItem(index));
    return items;
}

void MobActor::onEquippableItemsChanged(ServerNetworkHandler &owner, const std::vector<ItemStack> &before,
                                        Actor *changer) {
    const std::vector<ItemStack> after = getEquippableItems();
    bool changed = false;
    for (size_t index = 0; index < after.size(); ++index) {
        const ItemStack &previous = index < before.size() ? before[index] : PlayerInventory::getEmptyItem();
        const ItemStack &current = after[index];
        const bool same = previous.isAir() ? current.isAir()
                                           : !current.isAir()
                                                     && previous.mDefinition->getIdentifier()
                                                                == current.mDefinition->getIdentifier()
                                                     && previous.mDamage == current.mDamage
                                                     && previous.mTag == current.mTag;
        if (same)
            continue;

        changed = true;
        // An earlier trigger may have changed the active component group.
        const auto *slot = _equippableSlot((int32_t) index);
        if (slot == nullptr || previous.isAir() == current.isAir())
            continue;
        EntityEvents::fireTrigger(owner, *this, current.isAir() ? slot->mOnUnequip : slot->mOnEquip, changer);
    }

    if (changed)
        getEquipment().broadcast(owner, *this);
}

void MobActor::_tickTransformation(ServerNetworkHandler &owner) {
    const json::Value *transformation = getComponent(ComponentId::Transformation);
    auto *state = _entity().try_get<TransformationComponent>();
    if (transformation == nullptr) {
        if (state != nullptr)
            _entity().remove<TransformationComponent>();
        return;
    }

    if (state == nullptr || state->mSource != transformation) {
        state = &_entity().emplace_or_replace<TransformationComponent>(
                TransformationComponent{transformation, transformationTicks(*transformation)});
        const json::Value *sound = transformation->get("begin_transform_sound");
        if (sound != nullptr)
            playDefinitionSounds(owner, *sound);
    } else {
        const json::Value *delay = transformation->get("delay");
        state->mTicks -= 1 + (delay != nullptr && delay->isObject() ? _transformationAssist(owner, *delay) : 0);
    }

    if (state->mTicks <= 0)
        _transform(owner, *transformation);
}

std::shared_ptr<MobEntitySpawner> MobActor::_findEntitySpawner() const {
    const auto *component = _entity().try_get<SpawnActorComponent>();
    return component == nullptr ? nullptr : component->mState;
}

void MobActor::_storeEntitySpawner(const std::shared_ptr<MobEntitySpawner> &state) {
    _entity().emplace_or_replace<SpawnActorComponent>(state);
}

bool MobActor::_tickInstantDespawn(ServerNetworkHandler &owner) {
    auto spawner = _findEntitySpawner();
    if (spawner == nullptr && _component(ComponentId::SpawnEntity) != nullptr) {
        spawner = std::make_shared<MobEntitySpawner>();
        _storeEntitySpawner(spawner);
    }
    if (spawner != nullptr)
        spawner->tick(owner, *this);
    if (getComponent(ComponentId::InstantDespawn) == nullptr)
        return false;

    mDespawned = true;
    return true;
}

int32_t MobActor::_transformationAssist(ServerNetworkHandler &owner, const json::Value &delay) {
    const json::Value *types = delay.get("block_types");
    const float assistChance = numberIn(&delay, "block_assist_chance", 0.0f);
    if (types == nullptr || !types->isArray() || assistChance <= 0.0f
        || std::uniform_real_distribution<float>(0.0f, 1.0f)(lifecycleRandom()) >= assistChance)
        return 0;

    const int32_t radius = (int32_t) numberIn(&delay, "block_radius", 0.0f);
    const int32_t configuredMax = (int32_t) numberIn(&delay, "block_max", 0.0f);
    const int32_t maximum = configuredMax > 0 ? configuredMax : radius;
    const float blockChance = numberIn(&delay, "block_chance", 0.0f);

    Level &level = owner.getLevelFor(*this);
    const Vector3f position = getPosition();
    // the game cuts the position towards zero and leaves the far side out
    const int32_t originX = (int32_t) position.x;
    const int32_t originY = (int32_t) position.y;
    const int32_t originZ = (int32_t) position.z;

    int32_t found = 0;
    int32_t assist = 0;
    for (int32_t x = originX - radius; x < originX + radius && found < maximum; ++x) {
        for (int32_t y = originY - radius; y < originY + radius && found < maximum; ++y) {
            for (int32_t z = originZ - radius; z < originZ + radius && found < maximum; ++z) {
                const BlockState *state = level.peekBlockPtr(x, y, z);
                if (state == nullptr || !isAssistBlock(*types, state->mName))
                    continue;

                ++found;
                if (std::uniform_real_distribution<float>(0.0f, 1.0f)(lifecycleRandom()) < blockChance)
                    ++assist;
            }
        }
    }

    return assist;
}

void MobActor::_transform(ServerNetworkHandler &owner, const json::Value &transformation) {
    const json::Value *into = transformation.get("into");
    std::string identifier = into == nullptr ? std::string() : into->string();
    if (identifier.empty())
        return;

    std::string spawnEvent;
    const size_t eventStart = identifier.find('<');
    if (eventStart != std::string::npos) {
        const size_t eventEnd = identifier.find('>', eventStart);
        spawnEvent = identifier.substr(eventStart + 1,
                                       eventEnd == std::string::npos ? std::string::npos : eventEnd - eventStart - 1);
        identifier.resize(eventStart);
    }

    if (identifier == LEGACY_ZOMBIE_PIGMAN)
        identifier = ZOMBIE_PIGMAN;

    Level &level = owner.getLevelFor(*this);
    const bool preserveEquipment = flagIn(transformation, "preserve_equipment");
    const auto configure = [this, &spawnEvent, preserveEquipment](ServerActor &actor) {
        actor.setRotation(getRotation());
        actor.setNameTag(getNameTag());
        actor.setPersistent(isPersistent());

        MobActor *mob = dynamic_cast<MobActor *>(&actor);
        if (mob == nullptr)
            return;

        mob->setSpawnEvent(spawnEvent);
        mob->mTransformedFrom = this;
        if (preserveEquipment) {
            mob->getEquipment() = getEquipment();
            mob->mEquipmentInherited = true;
        }
    };

    owner.setSpawnCause("Transformed");
    ServerActor *result = owner.spawnActor(level, identifier, getPosition(), configure);
    if (result == nullptr) {
        _entity().emplace_or_replace<TransformationComponent>(
                TransformationComponent{&transformation, transformationTicks(transformation)});
        return;
    }

    if (MobActor *mob = dynamic_cast<MobActor *>(result)) {
        mob->startDefinition(owner);
        _passTradesTo(owner, *mob, flagIn(transformation, "keep_level"));
        if (mLeash.isLeashed() && mob->getLeashableComponent() != nullptr)
            mob->getLeash().attach(owner, *mob, mLeash.getHolderId());
    }

    EventSignal<ActorTransformAfterEvent> &transform = owner.getEventBus().after().mActorTransform;
    if (transform.hasSubscribers()) {
        ActorTransformAfterEvent event(*this, *result);
        transform.emit(event);
    }

    if (flagIn(transformation, "drop_equipment"))
        getEquipment().dropAll(owner, level, getPosition());
    else if (flagIn(transformation, "drop_inventory"))
        getEquipment().dropInventory(owner, level, getPosition());

    const json::Value *sound = transformation.get("transformation_sound");
    if (sound != nullptr)
        playDefinitionSounds(owner, *sound);

    mTransformed = true;
}

void MobActor::_passTradesTo(ServerNetworkHandler &owner, MobActor &into, bool keepLevel) {
    if (keepLevel) {
        into.mEconomy.inheritLevel(mEconomy);
        if (MobEconomy::isTrader(into))
            into.mEconomy.syncTier();
    }
    into.mEconomy.inheritOffers(owner, into, mEconomy, *this);

    if (!curesIntoTrader())
        return;

    // the cure is good news for the whole village: every player it knows gains standing
    const Vector3f &curedAt = getPosition();
    const Vector3i block((int32_t) std::floor(curedAt.x), (int32_t) std::floor(curedAt.y), (int32_t) std::floor(curedAt.z));
    if (const std::shared_ptr<Village> village =
                owner.getLevelFor(*this).getVillageManager().getClosestVillage(block, CURE_VILLAGE_SEARCH))
        village->changeAllStandings(CURE_STANDING);

    if (!MobEconomy::isTrader(into))
        return;

    into.mEconomy.applyCure(into);
    const Vector3f centre = into.getPosition();
    // the box reaches 16 blocks on every axis: the radius covers its corners
    owner.forEachActorNear(centre, CURE_REACH * std::sqrt(3.0f), [&](ServerActor &actor) {
        MobActor *villager = dynamic_cast<MobActor *>(&actor);
        if (villager == nullptr || !villager->isNearbyCureTarget() || !villager->sharesLevelWith(into)
            || !MobEconomy::isTrader(*villager))
            return;
        const Vector3f &position = villager->getPosition();
        if (std::fabs(position.x - centre.x) > CURE_REACH || std::fabs(position.y - centre.y) > CURE_REACH
            || std::fabs(position.z - centre.z) > CURE_REACH)
            return;
        villager->mEconomy.applyNearbyCure(*villager);
    });

    EntityDataMap metadata;
    into.mEconomy.appendMetadata(metadata);
    owner.sendActorMetadata(into, metadata);
}

// one sound or a list of them, each played
void MobActor::playDefinitionSounds(ServerNetworkHandler &owner, const json::Value &sounds) {
    if (!sounds.isArray()) {
        playDefinitionSound(owner, sounds.string());
        return;
    }
    for (const std::unique_ptr<json::Value> &entry: sounds.mArray)
        playDefinitionSound(owner, entry->string());
}

// in the game's order: only the first interaction the mob has for the player happens
bool MobActor::onInteract(ServerNetworkHandler &owner, ServerPlayer &player) {
    const ItemStack held = player.getInventory().getItemInHand();
    if (_tryDye(owner, player, held) || ActorLeash::cutLeads(owner, player, *this) || _tryTieLeads(owner, player)
        || _tryInteract(owner, player)
        || _tryBucket(owner, player, held) || _tryTame(owner, player, held))
        return true;

    bool used = false;
    if (_tryHeal(owner, player, held, used)) {
        const json::Value *healable = getComponent(HEALABLE_COMPONENT);
        if (used)
            _eatFromHand(owner, player, held, healable == nullptr ? nullptr : healable->get("items"));
        return true;
    }

    if (_tryTrust(owner, player, held) || _tryFeedBaby(owner, player, held) || _tryBalloon(owner, player, held)
        || _tryStartLove(owner, player, held) || _tryBribe(owner, player, held) || _tryLeash(owner, player, held)
        || _tryNameTag(owner, player, held) || _trySpawnEggBaby(owner, player, held))
        return true;

    if (_tryFeedMount(owner, held, used)) {
        if (used)
            player.consumeOneHeldItem();
        return true;
    }
    if (_tryMount(owner, player) || _trySit(owner, player) || _tryGive(owner, player, held) || _tryTrade(owner, player))
        return true;

    return ServerActor::onInteract(owner, player);
}

// minecraft:spawn_egg_interaction: an egg of the mob's own kind used on it hatches a baby beside it
bool MobActor::_trySpawnEggBaby(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    if (held.isAir() || getComponent(SPAWN_EGG_INTERACTION_COMPONENT) == nullptr
        || SpawnEggItem::spawnedActorOf(held.mDefinition->getIdentifier()) != getIdentifier())
        return false;

    MobActor *baby = MobOffspring::create(owner, *this, *this, MobOffspring::babyTypeOf(*this, *this));
    if (baby == nullptr)
        return false;
    const std::string name = itemNameOf(held);
    if (!name.empty()) {
        baby->setNameTag(name);
        owner.sendActorNameTag(*baby);
        baby->_setFlag(owner, ActorFlag::CanShowName, true);
    }
    player.consumeOneHeldItem();
    return true;
}

bool MobActor::_tryTrade(ServerNetworkHandler &owner, ServerPlayer &player) {
    const json::Value *component = getComponent(MobEconomy::COMPONENT);
    if (component == nullptr)
        return false;
    const json::Value *showScreen = component->get("show_trade_screen");
    if ((showScreen != nullptr && !showScreen->boolean(true)) || !mEconomy.canTradeWith(owner, *this, player))
        return false;

    UpdateTradePacket packet;
    if (!mEconomy.startTrading(owner, *this, player, packet))
        return false;
    if (!player.getInventoryManager().openTrade(getUniqueId(), packet)) {
        mEconomy.stopTrading(owner, *this);
        return false;
    }
    return true;
}

bool MobActor::_tryNameTag(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const json::Value *nameable = getComponent(NAMEABLE_COMPONENT);
    if (nameable == nullptr || held.mDefinition == nullptr || held.mDefinition->getIdentifier() != NAME_TAG_ITEM)
        return false;

    const json::Value *renaming = nameable->get("allow_name_tag_renaming");
    if (renaming != nullptr && !renaming->boolean(true))
        return false;

    const std::string name = itemNameOf(held);
    if (name.empty())
        return false;

    const std::string previous = getNameTag();
    setNameTag(name);
    owner.sendActorNameTag(*this);
    _setFlag(owner, ActorFlag::CanShowName, true);
    setPersistent(true);

    // a matching name action fires its event; any other name fires default_trigger
    const json::Value *trigger = nameable->get("default_trigger");
    const json::Value *actions = nameable->get("name_actions");
    if (actions != nullptr && actions->isArray()) {
        for (const std::unique_ptr<json::Value> &action: actions->mArray) {
            const json::Value *filter = action->get("name_filter");
            bool matches = filter != nullptr && filter->isString() && filter->mString == name;
            if (filter != nullptr && filter->isArray()) {
                for (const std::unique_ptr<json::Value> &entry: filter->mArray)
                    matches = matches || entry->string() == name;
            }
            if (matches) {
                trigger = action->get("on_named");
                break;
            }
        }
    }
    EntityEvents::fireTrigger(owner, *this, trigger, &player);

    player.consumeOneHeldItem();
    owner.getScriptEngine().onPlayerUseNameTag(player, *this, name, previous);
    return true;
}

const json::Value *MobActor::getLeashableComponent() const {
    return getComponent(LEASHABLE_COMPONENT);
}

const json::Value *MobActor::getLeashableToComponent() const {
    return getComponent("minecraft:leashable_to");
}

bool MobActor::_tryTieLeads(ServerNetworkHandler &owner, ServerPlayer &player) {
    return ActorLeash::tieHeldLeads(owner, player, *this);
}

bool MobActor::_tryLeash(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    if (getComponent(LEASHABLE_COMPONENT) == nullptr)
        return false;

    if (mLeash.isLeashed()) {
        if (mLeash.getHolderId() != player.getUniqueId())
            return false;

        mLeash.detach(owner, *this, !player.isCreative(), true);
        return true;
    }

    if (held.mDefinition == nullptr || held.mDefinition->getIdentifier() != LEAD_ITEM)
        return false;

    mLeash.attach(owner, *this, player.getUniqueId());
    player.consumeOneHeldItem();
    return true;
}

// Education Edition's balloon ties on as a lead does
bool MobActor::_tryBalloon(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    if (held.mDefinition == nullptr || held.mDefinition->getIdentifier() != BalloonActor::ITEM)
        return false;
    if (!BalloonActor::tieTo(owner, *this, held))
        return false;
    player.consumeOneHeldItem();
    return true;
}

bool MobActor::_tryFeedMount(ServerNetworkHandler &owner, const ItemStack &held, bool &used) {
    const json::Value *tamemount = getComponent(TAMEMOUNT_COMPONENT);
    if (tamemount == nullptr || held.isAir())
        return false;

    const json::Value *rejected = tamemount->get("auto_reject_items");
    if (rejected != nullptr && rejected->isArray()) {
        for (const std::unique_ptr<json::Value> &entry: rejected->mArray) {
            const json::Value *item = entry->isObject() ? entry->get("item") : entry.get();
            if (item == nullptr || !BehaviorItems(item).contains(held))
                continue;

            owner.playLevelSound(owner.getLevelFor(*this), MAD_SOUND, getPosition(), getIdentifier());
            return true;
        }
    }

    const json::Value *feedItems = tamemount->get("feed_items");
    if (feedItems == nullptr || !feedItems->isArray())
        return false;

    for (const std::unique_ptr<json::Value> &entry: feedItems->mArray) {
        const json::Value *item = entry->isObject() ? entry->get("item") : entry.get();
        if (item == nullptr || !BehaviorItems(item).contains(held))
            continue;

        const int32_t maximum = (int32_t) numberIn(tamemount, "max_temper", 100.0f);
        int32_t &temper = _temper(*tamemount);
        temper = std::min(maximum, temper + (int32_t) numberIn(entry.get(), "temper_mod", 0.0f));
        used = true;
        owner.playLevelSound(owner.getLevelFor(*this), "eat", getPosition(), getIdentifier());
        return true;
    }
    return false;
}

bool MobActor::acceptsRider(const MobActor &rider, bool checkFamilies) const {
    const json::Value *rideable = getComponent(RIDEABLE_COMPONENT);
    if (rideable == nullptr || !isAlive() || isRiding())
        return false;

    const json::Value *seats = rideable->get("seat_count");
    const size_t seatCount = (size_t) std::max(1, seats == nullptr ? 1 : seats->integer(1));
    if (getPassengers().size() >= seatCount)
        return false;

    const json::Value *families = rideable->get("family_types");
    if (!checkFamilies || families == nullptr || !families->isArray())
        return true;

    for (const std::string &family: rider.getFamilies()) {
        for (const std::unique_ptr<json::Value> &allowed: families->mArray) {
            if (allowed->string() == family)
                return true;
        }
    }
    return false;
}

bool MobActor::_tryMount(ServerNetworkHandler &owner, ServerPlayer &player) {
    const json::Value *rideable = getComponent(RIDEABLE_COMPONENT);
    if (rideable == nullptr || player.isRiding() || !isAlive())
        return false;

    const json::Value *skip = rideable->get("crouching_skip_interact");
    if ((skip == nullptr || skip->boolean(true)) && player.getFlags().get(ActorFlag::Sneaking))
        return false;

    const json::Value *families = rideable->get("family_types");
    bool accepted = families == nullptr;
    if (families != nullptr && families->isArray()) {
        for (const std::unique_ptr<json::Value> &family: families->mArray) {
            if (family->string() == PLAYER_FAMILY)
                accepted = true;
        }
    }
    if (!accepted)
        return false;

    const size_t seats = (size_t) std::max(1, (int32_t) numberIn(rideable, "seat_count", 1.0f));
    if (getPassengers().size() >= seats)
        return false;

    return RideSystem::mount(owner, player, *this, true);
}

const EntityDefinitions::Rideable *MobActor::_rideable() const {
    const auto *fields = _fields<std::shared_ptr<const EntityDefinitions::Rideable>>(ComponentId::Rideable);
    return fields == nullptr ? nullptr : fields->get();
}

const EntityDefinitions::Rideable::Seat *MobActor::getSeat(size_t index, size_t passengerCount) const {
    const auto *rideable = _rideable();
    return rideable == nullptr ? nullptr : rideable->seatFor(index, passengerCount);
}

size_t MobActor::getSeatCount() const {
    const auto *rideable = _rideable();
    return rideable == nullptr ? 0 : rideable->mSeatCount;
}

void MobActor::_dropSeatlessRiders(ServerNetworkHandler &owner) {
    const size_t seats = getSeatCount();
    const bool lost = seats < mSeatCount;
    mSeatCount = seats;
    if (!lost || getPassengers().size() <= seats)
        return;

    const std::vector<int64_t> passengers = getPassengers();
    for (size_t index = seats; index < passengers.size(); ++index) {
        if (Actor *passenger = RideSystem::resolve(owner, passengers[index]))
            RideSystem::dismount(owner, *passenger, false);
    }
}

Vector3f MobActor::getSeatOffset(size_t index, size_t passengerCount) const {
    const auto *seat = getSeat(index, passengerCount);
    if (seat == nullptr || !seat->mPosition)
        return ServerActor::getSeatOffset(index, passengerCount);

    const Vector3f &position = *seat->mPosition;
    const float scale = mBoxData->mScale;
    return Vector3f(position.x * scale, position.y * scale, position.z * scale);
}

Vector3f MobActor::getDismountPosition(size_t index, size_t passengerCount) const {
    const auto *rideable = _rideable();
    if (rideable == nullptr || !rideable->mDismountOnTop)
        return ServerActor::getDismountPosition(index, passengerCount);

    const Vector3f position = getPosition();
    return Vector3f(position.x, position.y + getSize().mHeight, position.z);
}

void MobActor::onPassengerAdded(ServerNetworkHandler &owner, Actor &passenger) {
    RideControlSystem::reset(*this);
    if (passenger.isPlayer())
        static_cast<ServerPlayer &>(passenger).getJumpRidingScale() = JumpRidingScaleComponent();
    getNavigation().stop(*this);

    const auto *rideable = _rideable();
    if (rideable != nullptr && rideable->mOnRiderEnter)
        fireEvent(owner, *rideable->mOnRiderEnter, &passenger);
}

void MobActor::onPassengerRemoved(ServerNetworkHandler &owner, Actor &passenger) {
    RideControlSystem::reset(*this);
    RideControlSystem::stopRearing(*this);

    const auto *rideable = _rideable();
    if (rideable != nullptr && rideable->mOnRiderExit)
        fireEvent(owner, *rideable->mOnRiderExit, &passenger);
}

bool MobActor::isMountTaming() const {
    return getComponent(TAMEMOUNT_COMPONENT) != nullptr && !isTamed();
}

int32_t &MobActor::_temper(const json::Value &tamemount) {
    int32_t &temper = mMountTamingComponent->mTemper;
    if (temper < 0)
        temper = randomRange((int32_t) numberIn(&tamemount, "min_temper", 0.0f),
                             (int32_t) numberIn(&tamemount, "max_temper", 100.0f) - 1);
    return temper;
}

// every three seconds under a player it either lets itself be tamed or throws its riders off, a little calmer
void MobActor::_tickMountTaming(ServerNetworkHandler &owner) {
    int32_t &ticks = mMountTamingComponent->mTicks;
    if (!hasPassengers()) {
        ticks = 0;
        return;
    }
    if (!isMountTaming())
        return;

    Actor *rider = RideSystem::resolve(owner, getPassengers().front());
    if (rider == nullptr || !rider->isPlayer() || ++ticks < TAMING_TICKS)
        return;

    ticks = 0;
    const json::Value *tamemount = getComponent(TAMEMOUNT_COMPONENT);
    int32_t &temper = _temper(*tamemount);
    if (randomRange((int32_t) numberIn(tamemount, "min_temper", 0.0f),
                    (int32_t) numberIn(tamemount, "max_temper", 100.0f) - 1) < temper) {
        tameTo(owner, *rider, TAMEMOUNT_COMPONENT, true);
        return;
    }

    temper += (int32_t) numberIn(tamemount, "attempt_temper_mod", (float) DEFAULT_TEMPER_ATTEMPT_MOD);
    RideSystem::ejectAll(owner, *this);
    // a llama is as angry, but stays on its feet
    if (_component(ComponentId::JumpStrength) != nullptr)
        RideControlSystem::rear(*this);
    owner.broadcastActorEvent(*this, EntityEventType::TamingFailed);
    owner.playLevelSound(owner.getLevelFor(*this), MAD_SOUND, getPosition(), getIdentifier());
}

bool MobActor::_tryInteract(ServerNetworkHandler &owner, ServerPlayer &player) {
    const json::Value *interact = getComponent("minecraft:interact");
    if (interact == nullptr)
        return false;

    const json::Value *list = interact->get("interactions");
    std::vector<const json::Value *> interactions;
    if (list != nullptr && list->isArray()) {
        for (const std::unique_ptr<json::Value> &entry: list->mArray)
            interactions.push_back(entry.get());
    } else {
        interactions.push_back(list != nullptr ? list : interact);
    }

    const ItemStack clicked = player.getInventory().getItemInHand();
    for (const json::Value *interaction: interactions) {
        const int32_t cooldown = (int32_t) (numberIn(interaction, "cooldown", 0.0f) * TICKS_PER_SECOND);
        if (cooldown > 0 && mInteract->mCooldownCounter > 0)
            continue;

        const json::Value *onInteract = interaction->get("on_interact");
        const json::Value *filters = onInteract == nullptr ? nullptr : onInteract->get("filters");
        if (filters != nullptr && !EntityFilter::test(*filters, owner, *this, &player))
            continue;

        const int64_t hurtCooldown = (int64_t) (numberIn(interaction, "cooldown_after_being_attacked", 0.0f)
                                                * TICKS_PER_SECOND);
        if (hurtCooldown > 0 && owner.getCurrentTick() - mLastHurtTick < hurtCooldown)
            continue;

        const json::Value *admire = interaction->get("admire");
        const bool admires = admire != nullptr && admire->boolean(false);
        if (admires && !mAdmiration.canAdmire(owner, *this))
            continue;

        const bool takesItem = flagIn(*interaction, "take_item");
        const bool givesItem = flagIn(*interaction, "give_item");
        if (takesItem || givesItem) {
            ItemStack held = player.getInventory().getItemInHand();
            ItemStack carried = getEquipment().getSlot(MobEquipment::MAINHAND);
            if (takesItem && carried.isAir() && !held.isAir()) {
                held.mCount = 1;
                getEquipment().setSlot(MobEquipment::MAINHAND, std::move(held));
                mOwnerId = player.getUniqueId();
                mLegacyOwnerName.clear();
                setPersistent(true);
                player.consumeOneHeldItem();
            } else if (givesItem && !carried.isAir() && held.isAir()) {
                getEquipment().setSlot(MobEquipment::MAINHAND, ItemStack::air());
                mOwnerId = NO_OWNER;
                mLegacyOwnerName.clear();
                _givePlayerItem(owner, player, std::move(carried));
                getEquipment().dropInventory(owner, owner.getLevelFor(*this), getPosition());
            } else {
                continue;
            }
            getEquipment().broadcast(owner, *this);
            _syncOwner(owner);
        }

        const json::Value *equipSlot = interaction->get("equip_item_slot");
        const json::Value *dropSlot = interaction->get("drop_item_slot");
        // dropping into the slot being filled is a swap: the old item leaves first
        const bool swaps = equipSlot != nullptr && dropSlot != nullptr && dropSlot->string() == equipSlot->string()
                           && MobEquipment::slotIndexOf(equipSlot->string()) >= 0
                           && !player.getInventory().getItemInHand().isAir();
        if (swaps)
            _dropEquipmentSlot(owner, dropSlot->string(), numberIn(interaction, "drop_item_y_offset", 0.0f));
        if (equipSlot != nullptr && !_equipFromHand(owner, player, equipSlot->string()))
            continue;

        if (admires) {
            const json::Value *barter = interaction->get("barter");
            mAdmiration.start(owner, *this, player.getInventory().getItemInHand(),
                              barter != nullptr && barter->boolean(false));
        }

        Level &level = owner.getLevelFor(*this);
        const json::Value *spawnItems = interaction->get("spawn_items");
        const json::Value *table = spawnItems == nullptr ? nullptr : spawnItems->get("table");
        if (table != nullptr)
            _spawnLoot(owner, level, table->string(), numberIn(spawnItems, "y_offset", 0.0f));

        if (dropSlot != nullptr && !swaps)
            _dropEquipmentSlot(owner, dropSlot->string(), numberIn(interaction, "drop_item_y_offset", 0.0f));

        const int32_t hurtItem = (int32_t) numberIn(interaction, "hurt_item", 0.0f);
        if (hurtItem > 0)
            owner.damagePlayerHeldItem(player, hurtItem);

        const json::Value *repair = interaction->get("repair_entity_item");
        const json::Value *repairSlot = repair == nullptr ? nullptr : repair->get("slot");
        if (repairSlot != nullptr
            && getEquipment().repairSlot(MobEquipment::slotIndexOf(repairSlot->string()),
                                     (int32_t) numberIn(repair, "amount", 0.0f)))
            getEquipment().broadcast(owner, *this);

        const json::Value *useItem = interaction->get("use_item");
        if (!takesItem && !givesItem && equipSlot == nullptr && useItem != nullptr && useItem->boolean(false))
            player.consumeOneHeldItem();

        const float healthAmount = numberIn(interaction, "health_amount", 0.0f);
        if (healthAmount > 0.0f) {
            heal(healthAmount);
            owner.syncActorAttributes(*this);
        }

        const json::Value *transform = interaction->get("transform_to_item");
        if (transform != nullptr && transform->isString()) {
            LootDrop drop;
            LegacyItemMapper::splitData(transform->mString, drop.mIdentifier, drop.mData);
            const ItemStack converted = LootItems::toItemStack(owner, drop);
            // the last bucket becomes the milk even in creative, where it was not used up
            if (!converted.isAir() && clicked.mCount <= 1) {
                PlayerInventory &inventory = player.getInventory();
                inventory.setItemInHand(converted);
                player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory,
                                                      inventory.getSelectedSlot());
            } else if (!converted.isAir()) {
                _givePlayerItem(owner, player, converted);
            }
        }

        const json::Value *addItems = interaction->get("add_items");
        const json::Value *addTable = addItems == nullptr ? nullptr : addItems->get("table");
        if (addTable != nullptr) {
            for (ItemStack &stack: rollLoot(owner, addTable->string()))
                _givePlayerItem(owner, player, std::move(stack));
        }

        const json::Value *spawned = interaction->get("spawn_entities");
        if (spawned != nullptr && spawned->isArray()) {
            for (const std::unique_ptr<json::Value> &entity: spawned->mArray)
                owner.spawnActor(level, entity->string(), getPosition());
        } else if (spawned != nullptr && spawned->isString()) {
            owner.spawnActor(level, spawned->mString, getPosition());
        }

        const json::Value *particle = interaction->get("particle_on_start");
        if (particle != nullptr)
            _emitInteractParticle(owner, player, *particle, clicked);

        if (flagIn(*interaction, "swing"))
            _swingArm(owner, player);

        const json::Value *sound = interaction->get("play_sounds");
        if (sound != nullptr && sound->isString())
            owner.playLevelSound(level, sound->mString, getPosition(), getIdentifier());
        else if (sound != nullptr && sound->isArray()) {
            for (const std::unique_ptr<json::Value> &entry: sound->mArray)
                owner.playLevelSound(level, entry->string(), getPosition(), getIdentifier());
        }

        const json::Value *vibration = interaction->get("vibration");
        const GameEvent *gameEvent = vibration != nullptr && vibration->isString()
                                             ? GameEvents::fromName(vibration->mString)
                                             : nullptr;
        if (gameEvent != nullptr)
            level.postGameEvent(*gameEvent, getPosition(), &player);

        if (cooldown > 0)
            mInteract->mCooldownCounter = (int16_t) std::min(cooldown, (int32_t) INT16_MAX);

        EntityEvents::fireTrigger(owner, *this, onInteract, &player);
        return true;
    }
    return false;
}

const EntityDefinitions::Equippable::Slot *MobActor::_equippableSlot(int32_t index) const {
    const auto *equippable = _fields<EntityDefinitions::Equippable>(ComponentId::Equippable);
    if (equippable == nullptr || index < 0 || (size_t) index >= equippable->mSlots.size())
        return nullptr;
    return &equippable->mSlots[(size_t) index];
}

bool MobActor::_isBodySlot(int32_t index) const {
    const auto *slot = _equippableSlot(index);
    return slot != nullptr && slot->mBody;
}

bool MobActor::_equipFromHand(ServerNetworkHandler &owner, ServerPlayer &player, const std::string &slotName) {
    ItemStack held = player.getInventory().getItemInHand();
    if (held.isAir() || held.mCount <= 0)
        return false;

    held.mCount = 1;
    const int32_t equipmentSlot = MobEquipment::slotIndexOf(slotName);
    if (equipmentSlot >= 0) {
        if (!getEquipment().getSlot(equipmentSlot).isAir())
            return false;

        getEquipment().setSlot(equipmentSlot, std::move(held));
        player.consumeOneHeldItem();
        getEquipment().broadcast(owner, *this);
        return true;
    }

    const int32_t inventorySlot = (int32_t) std::strtol(slotName.c_str(), nullptr, 10);
    const auto *slot = _equippableSlot(inventorySlot);
    if (slot == nullptr || !_equippableItem(inventorySlot).isAir())
        return false;

    if (slot->mAccepted && !slot->mAccepted->contains(held))
        return false;

    _setEquippableItem(inventorySlot, std::move(held));
    player.consumeOneHeldItem();
    getEquipment().broadcast(owner, *this);
    EntityEvents::fireTrigger(owner, *this, slot->mOnEquip, &player);
    return true;
}

const ItemStack &MobActor::_equippableItem(int32_t index) const {
    if (_isBodySlot(index))
        return getEquipment().getSlot(MobEquipment::BODY);
    return getEquipment().getInventoryItem(index);
}

void MobActor::_setEquippableItem(int32_t index, ItemStack item) {
    if (_isBodySlot(index))
        getEquipment().setSlot(MobEquipment::BODY, std::move(item));
    else
        getEquipment().setInventoryItem(index, std::move(item));
}

bool MobActor::_acceptsInEquippableSlot(int32_t index, const ItemStack &item) const {
    const auto *slot = _equippableSlot(index);
    return slot == nullptr || !slot->mAccepted || slot->mAccepted->contains(item);
}

void MobActor::_dropEquipmentSlot(ServerNetworkHandler &owner, const std::string &slotName, float yOffset) {
    Level &level = owner.getLevelFor(*this);
    const Vector3f position = getPosition();
    const Vector3f dropPosition(position.x, position.y + yOffset, position.z);

    const int32_t equipmentSlot = MobEquipment::slotIndexOf(slotName);
    if (equipmentSlot >= 0) {
        if (getEquipment().dropSlot(owner, level, dropPosition, slotName))
            getEquipment().broadcast(owner, *this);
        return;
    }

    const int32_t inventorySlot = (int32_t) std::strtol(slotName.c_str(), nullptr, 10);
    ItemStack item = _equippableItem(inventorySlot);
    if (item.isAir())
        return;

    _setEquippableItem(inventorySlot, ItemStack::air());
    getEquipment().broadcast(owner, *this);
    owner.dropItem(level, dropPosition, item, ItemActorHandler::randomDropMotion(),
                   ItemActorHandler::DROP_PICKUP_DELAY);

    if (const auto *slot = _equippableSlot(inventorySlot))
        EntityEvents::fireTrigger(owner, *this, slot->mOnUnequip);
}

std::vector<ItemStack> MobActor::rollLoot(ServerNetworkHandler &owner, const std::string &path, const Actor *killed) {
    std::vector<ItemStack> stacks;
    const std::string prefix = LOOT_TABLE_PREFIX;
    const std::string key = path.rfind(prefix, 0) == 0 ? path.substr(prefix.size()) : path;
    const LootTable *table = LootTableRegistry::getInstance().get(key);
    if (table == nullptr)
        return stacks;

    LootContext context(lootRandom());
    context.mDifficulty = (int32_t) owner.getProperties().getDifficulty();
    context.mColorIndex = getColor();
    const auto *mark = getDefinitionVariant(ComponentId::MarkVariant);
    context.mMarkVariant = mark == nullptr ? 0 : mark->mDataValue;
    context.mEntity = this;
    if (killed != nullptr)
        context.mKilledIdentifier = killed->getIdentifier();

    for (const LootDrop &drop: table->roll(context)) {
        ItemStack stack = LootItems::toItemStack(owner, drop);
        if (!stack.isAir())
            stacks.push_back(std::move(stack));
    }
    return stacks;
}

void MobActor::_spawnLoot(ServerNetworkHandler &owner, Level &level, const std::string &path, float yOffset) {
    Vector3f position = getPosition();
    position.y += yOffset;
    std::uniform_real_distribution<float> roll(0.0f, 1.0f);
    for (const ItemStack &stack: rollLoot(owner, path)) {
        // shorn wool jumps a bit further than other drops
        Vector3f motion = ItemActorHandler::randomDropMotion();
        motion.x += (roll(lootRandom()) - roll(lootRandom())) * 0.1f;
        motion.y += roll(lootRandom()) * 0.05f;
        motion.z += (roll(lootRandom()) - roll(lootRandom())) * 0.1f;
        owner.dropItem(level, position, stack, motion, ItemActorHandler::DROP_PICKUP_DELAY);
    }
}

void MobActor::_emitInteractParticle(ServerNetworkHandler &owner, const ServerPlayer &player,
                                     const json::Value &particle, const ItemStack &held) {
    const json::Value *type = particle.get("particle_type");
    if (type != nullptr && type->string() == FOOD_PARTICLE) {
        owner.broadcastActorEvent(*this, EntityEventType::EatingItem, itemEventData(held));
        return;
    }

    int32_t shown = 0;
    for (const InteractParticle &entry: INTERACT_PARTICLES) {
        if (type != nullptr && type->string() == entry.mType)
            shown = entry.mParticle;
    }
    const json::Value *copper = particle.get("copper_event");
    int32_t copperEvent = 0;
    for (const CopperInteractEvent &entry: COPPER_INTERACT_EVENTS) {
        if (copper != nullptr && copper->string() == entry.mName)
            copperEvent = entry.mLevelEvent;
    }
    if (shown == 0 && copperEvent == 0)
        return;

    Vector3f position = getPosition();
    position.y += getSize().mHeight * 0.5f + numberIn(&particle, "particle_y_offset", 0.0f);

    // one block towards the player's eyes
    const json::Value *towards = particle.get("particle_offset_towards_interactor");
    if (towards != nullptr && towards->boolean(false)) {
        const Vector3f eyes = player.getEyePosition();
        const float dx = eyes.x - position.x;
        const float dy = eyes.y - position.y;
        const float dz = eyes.z - position.z;
        const float length = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (length >= 0.0001f) {
            position.x += dx / length;
            position.y += dy / length;
            position.z += dz / length;
        }
    }

    Level &level = owner.getLevelFor(*this);
    // the copper event goes out before the particle, as the game sends them
    if (copperEvent != 0)
        owner.broadcastLevelEvent(level, copperEvent, position, 0);
    if (shown != 0)
        owner.broadcastLevelEvent(level, PARTICLE_EVENT, position, shown);
}

void MobActor::_givePlayerItem(ServerNetworkHandler &owner, ServerPlayer &player, ItemStack item) {
    PlayerInventory &inventory = player.getInventory();
    if (inventory.getItemInHand().isAir()) {
        inventory.setItemInHand(std::move(item));
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, inventory.getSelectedSlot());
        return;
    }

    std::vector<int> touched;
    if (inventory.addItem(item, touched)) {
        for (int slot: touched)
            player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
        return;
    }

    owner.dropItem(owner.getLevelFor(player), player.getPosition(), item, ItemActorHandler::randomDropMotion(),
                   ItemActorHandler::DROP_PICKUP_DELAY);
}

void MobActor::_swingArm(ServerNetworkHandler &owner, const ServerPlayer &player) {
    AnimatePacket swing;
    swing.mAction = AnimatePacket::Action::SwingArm;
    swing.mRuntimeActorId = player.getRuntimeId();
    swing.mData = 0.0f;
    owner.sendToActorViewers(player, swing, true);
}

// an empty bucket catches a fish as well as one full of water
bool MobActor::_tryBucket(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const BucketItem::Content content = BucketItem::getContent(held);
    if ((content != BucketItem::Content::Empty && content != BucketItem::Content::Water) || MobBucket::holdsMob(held)
        || !isAlive())
        return false;

    const ItemStack bucket = MobBucket::fill(owner, *this);
    if (bucket.isAir())
        return false;

    PlayerInventory &inventory = player.getInventory();
    if (held.mCount <= 1) {
        inventory.setItemInHand(bucket);
    } else {
        ItemStack rest = held;
        --rest.mCount;
        inventory.setItemInHand(std::move(rest));
        _givePlayerItem(owner, player, bucket);
    }
    player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, inventory.getSelectedSlot());
    owner.playLevelSound(owner.getLevelFor(*this), MobBucket::FILL_SOUND, getPosition(), getIdentifier());
    _swingArm(owner, player);
    despawn();
    return true;
}

void MobActor::_eatFromHand(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held,
                            const json::Value *items) {
    const json::Value *result = nullptr;
    if (items != nullptr && items->isArray()) {
        for (const std::unique_ptr<json::Value> &entry: items->mArray) {
            if (result == nullptr && entry->isObject() && BehaviorItems(entry.get()).contains(held))
                result = entry->get("result_item");
        }
    }

    player.consumeOneHeldItem();
    if (result != nullptr && result->isString() && !player.isCreative()) {
        LootDrop drop;
        LegacyItemMapper::splitData(result->mString, drop.mIdentifier, drop.mData);
        const ItemStack left = LootItems::toItemStack(owner, drop);
        if (!left.isAir())
            _givePlayerItem(owner, player, left);
    }
    owner.broadcastActorEvent(*this, EntityEventType::EatingItem, itemEventData(held));
    owner.getLevelFor(*this).postGameEvent(GameEvents::ENTITY_INTERACT, getPosition(), &player);
}

bool MobActor::_tryTame(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const json::Value *tameable = getComponent("minecraft:tameable");
    if (tameable == nullptr || isTamed() || !BehaviorItems(tameable->get("tame_items")).contains(held))
        return false;

    _eatFromHand(owner, player, held, tameable->get("tame_items"));
    const float probability = numberIn(tameable, "probability", 1.0f);
    if (std::uniform_real_distribution<float>(0.0f, 1.0f)(lifecycleRandom()) >= probability) {
        owner.broadcastActorEvent(*this, EntityEventType::TamingFailed);
        return true;
    }

    tameTo(owner, player, "minecraft:tameable", true);
    return true;
}

bool MobActor::tameTo(ServerNetworkHandler &owner, Actor &tamer, const char *component, bool showEffects) {
    const json::Value *settings = getComponent(component);
    if (settings == nullptr || isTamed() || owner.getScriptEngine().beforeEntityTamed(*this, tamer))
        return false;
    EventSignal<ActorTameBeforeEvent> &tame = owner.getEventBus().before().mActorTame;
    if (tame.hasSubscribers()) {
        ActorTameBeforeEvent event(*this, tamer);
        tame.emit(event);
        if (event.isCancelled())
            return false;
    }

    mOwnerId = tamer.getUniqueId();
    mLegacyOwnerName.clear();
    setPersistent(true);
    _setFlag(owner, ActorFlag::Tamed, true);
    _syncOwner(owner);
    if (showEffects)
        owner.broadcastActorEvent(*this, EntityEventType::TamingSucceeded);

    EntityEvents::fireTrigger(owner, *this, settings->get("tame_event"), &tamer);
    owner.getScriptEngine().onEntityTamed(*this, tamer);
    return true;
}

bool MobActor::tameWithoutOwner(ServerNetworkHandler &owner, const char *component, bool showEffects) {
    const json::Value *settings = getComponent(component);
    if (settings == nullptr || isTamed())
        return false;

    mOwnerless = true;
    setPersistent(true);
    _setFlag(owner, ActorFlag::Tamed, true);
    if (showEffects)
        owner.broadcastActorEvent(*this, EntityEventType::TamingSucceeded);
    EntityEvents::fireTrigger(owner, *this, settings->get("tame_event"), nullptr);
    return true;
}

bool MobActor::_tryFeedBaby(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const auto *component = _component(ComponentId::Ageable);
    const auto *fields = _fields<EntityDefinitions::Ageable>(ComponentId::Ageable);
    // an angry mob takes nothing
    if (held.isAir() || fields == nullptr || fields->mDurationTicks < 0.0f || mAgeableComponent->mGrown
        || getFlags().get(ActorFlag::Angry))
        return false;

    const json::Value &ageable = *component->mJson;
    const json::Value *filters = ageable.get("interact_filters");
    if (filters != nullptr && !EntityFilter::test(*filters, owner, *this, &player))
        return false;

    const bool paused = mAgeableComponent->mPaused;
    if (BehaviorItems(ageable.get(paused ? "reset_growth_items" : "pause_growth_items")).contains(held)) {
        _eatFromHand(owner, player, held, nullptr);
        _setGrowthPaused(owner, !paused, ageable);
        return true;
    }

    if (fields->mFeedItems == nullptr || !fields->mFeedItems->contains(held))
        return false;

    float growth = DEFAULT_FEED_GROWTH;
    const json::Value *items = ageable.get("feed_items");
    if (items != nullptr && items->isArray()) {
        for (const std::unique_ptr<json::Value> &entry: items->mArray) {
            if (entry->isObject() && BehaviorItems(entry.get()).contains(held)) {
                growth = numberIn(entry.get(), "growth", DEFAULT_FEED_GROWTH);
                break;
            }
        }
    }
    const int32_t duration = (int32_t) fields->mDurationTicks;
    int32_t &age = mAgeableComponent->mAgeTicks;
    age = std::min(duration, age + (int32_t) ((float) duration * growth));
    _eatFromHand(owner, player, held, items);
    if (!mAgeableComponent->mPaused)
        owner.broadcastActorEvent(*this, EntityEventType::BabyAge);
    return true;
}

// either way the growth starts over
void MobActor::_setGrowthPaused(ServerNetworkHandler &owner, bool paused, const json::Value &ageable) {
    mAgeableComponent->mPaused = paused;
    mAgeableComponent->mAgeTicks = 0;

    Level &level = owner.getLevelFor(*this);
    Vector3f center = getPosition();
    center.y += getSize().mHeight * 0.5f;
    owner.broadcastLevelEvent(level, PARTICLE_EVENT, center, paused ? PAUSE_GROWTH_PARTICLE : RESET_GROWTH_PARTICLE);
    owner.playLevelSound(level, paused ? "pause_growth" : "reset_growth", getPosition(), getIdentifier());
    EntityEvents::fireTrigger(owner, *this, ageable.get(paused ? "on_pause_growth" : "on_reset_growth"));
}

bool MobActor::_tryStartLove(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const auto *breedable = getBreedable();
    if (breedable == nullptr || _component(ComponentId::IsBaby) != nullptr || isInLove()
        || getFlags().get(ActorFlag::Pregnant) || getComponent("minecraft:is_pregnant") != nullptr
        || mBreedableComponent->mBreedCooldown > 0
        || !breedable->mBreedItems.contains(held))
        return false;

    if ((breedable->mRequireTame && !isTamed()) || (breedable->mRequireFullHealth && getHealth() < getMaxHealth())
        || (breedable->mLoveFilter != nullptr && !EntityFilter::test(*breedable->mLoveFilter, owner, *this, &player)))
        return false;

    _eatFromHand(owner, player, held, _component(ComponentId::Breedable)->mJson->get("breed_items"));
    mBreedableComponent->mLoveTicks = LOVE_TICKS;
    mBreedableComponent->mLoveCause = player.getUniqueId();
    _setFlag(owner, ActorFlag::InLove, true);
    owner.broadcastActorEvent(*this, EntityEventType::InLoveHearts);
    return true;
}

bool MobActor::_tryBribe(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const json::Value *bribeable = getComponent("minecraft:bribeable");
    if (bribeable == nullptr || _entity().all_of<BribeableComponent>()
        || !BehaviorItems(bribeable->get("bribe_items")).contains(held))
        return false;

    _eatFromHand(owner, player, held, nullptr);
    if (!getFlags().get(ActorFlag::Bribed)) {
        _entity().emplace<BribeableComponent>().mBribeTicks = BRIBE_TICKS;
        _setFlag(owner, ActorFlag::Bribed, true);
    }
    return true;
}

bool MobActor::_tryTrust(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const json::Value *trusting = getComponent("minecraft:trusting");
    if (trusting == nullptr || getFlags().get(ActorFlag::Trusting)
        || !BehaviorItems(trusting->get("trust_items")).contains(held))
        return false;

    _eatFromHand(owner, player, held, nullptr);
    if (std::uniform_real_distribution<float>(0.0f, 1.0f)(lifecycleRandom())
        >= numberIn(trusting, "probability", 1.0f)) {
        owner.broadcastActorEvent(*this, EntityEventType::TamingFailed);
        return true;
    }

    setPersistent(true);
    _setFlag(owner, ActorFlag::Trusting, true);
    owner.broadcastActorEvent(*this, EntityEventType::TamingSucceeded);
    EntityEvents::fireTrigger(owner, *this, trusting->get("trust_event"), &player);
    return true;
}

// minecraft:giveable: the panda takes bamboo it has no use for as food, and snacks on it
bool MobActor::_tryGive(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    const json::Value *giveable = getComponent("minecraft:giveable");
    const json::Value *triggers = giveable == nullptr ? nullptr : giveable->get("triggers");
    if (triggers == nullptr || held.isAir() || !getEquipment().getSlot(MobEquipment::MAINHAND).isAir())
        return false;

    const int64_t now = owner.getCurrentTick();
    auto &nextGives = _entity().get_or_emplace<GiveableComponent>().mNextGives;
    const size_t count = triggers->isArray() ? triggers->mArray.size() : 1;
    nextGives.resize(count, 0);
    for (size_t index = 0; index < count; ++index) {
        const json::Value &trigger = triggers->isArray() ? *triggers->mArray[index] : *triggers;
        if (now < nextGives[index] || !BehaviorItems(trigger.get("items")).contains(held))
            continue;

        nextGives[index] = now + (int64_t) (numberIn(&trigger, "cooldown", 0.0f) * (float) TICKS_PER_SECOND);
        ItemStack given = held;
        given.mCount = 1;
        getEquipment().setSlot(MobEquipment::MAINHAND, std::move(given));
        getEquipment().broadcast(owner, *this);
        player.consumeOneHeldItem();
        EntityEvents::fireTrigger(owner, *this, trigger.get("on_give"), &player);
        return true;
    }
    return false;
}

bool MobActor::_trySit(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (getComponent("minecraft:sittable") == nullptr || !isOwnedBy(player))
        return false;

    const bool sits = !isSitting();
    setSitting(owner, sits);
    EntityEvents::fireTrigger(owner, *this,
                              getComponent("minecraft:sittable")->get(sits ? "sit_event" : "stand_event"), &player);
    owner.getLevelFor(*this).postGameEvent(GameEvents::ENTITY_INTERACT, getPosition(), &player);
    return true;
}

void MobActor::setSitting(ServerNetworkHandler &owner, bool sitting) {
    mSitComponent->mSitting = sitting;
    _setFlag(owner, ActorFlag::Sitting, sitting);
}

bool MobActor::_tryDye(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held) {
    if (held.isAir() || getComponent(IS_DYEABLE_COMPONENT) == nullptr)
        return false;

    const uint8_t color = DyeColor::fromIdentifier(std::string(held.mDefinition->getIdentifier()), DYE_SUFFIX);
    if (color == DyeColor::INVALID || (hasColor() && getColor() == (int32_t) color))
        return false;

    setColor(owner, (int32_t) color);
    player.consumeOneHeldItem();
    Level &level = owner.getLevelFor(*this);
    level.postGameEvent(GameEvents::ENTITY_INTERACT, getPosition(), &player);
    owner.broadcastLevelEvent(level, DYE_EVENT, getPosition(), 0);
    return true;
}

bool MobActor::_tryHeal(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held, bool &used) {
    const json::Value *healable = getComponent(HEALABLE_COMPONENT);
    if (healable == nullptr || held.isAir())
        return false;

    const json::Value *forceUse = healable->get("force_use");
    if (getHealth() >= getMaxHealth() && (forceUse == nullptr || !forceUse->boolean(false)))
        return false;

    const json::Value *filters = healable->get("filters");
    if (filters != nullptr && !EntityFilter::test(*filters, owner, *this, &player))
        return false;

    const json::Value *items = healable->get("items");
    if (items == nullptr || !items->isArray())
        return false;

    for (const std::unique_ptr<json::Value> &item: items->mArray) {
        if (!BehaviorItems(item.get()).contains(held))
            continue;

        heal(numberIn(item.get(), "heal_amount", 0.0f));
        const json::Value *effects = item->get("effects");
        if (effects != nullptr && effects->isArray()) {
            for (const std::unique_ptr<json::Value> &entry: effects->mArray) {
                const json::Value *name = entry->get("name");
                MobEffectId id;
                if (name == nullptr || !parseMobEffect(name->string(), id))
                    continue;
                const float chance = numberIn(entry.get(), "chance", 1.0f);
                if (chance < 1.0f && std::uniform_real_distribution<float>(0.0f, 1.0f)(lifecycleRandom()) >= chance)
                    continue;
                // healable effect durations are in seconds
                owner.addEffect(*this, id, (int32_t) numberIn(entry.get(), "amplifier", 0.0f),
                                secondsToTicks(numberIn(entry.get(), "duration", 0.0f)));
            }
        }

        // the nautilus' buckets and the like give an emptied one back
        const json::Value *result = item->get("result_item");
        if (result != nullptr && BucketItem::applyResult(owner, player, held, result->string().c_str())) {
            owner.syncActorAttributes(*this);
            return true;
        }

        used = true;
        owner.syncActorAttributes(*this);
        return true;
    }
    return false;
}

bool MobActor::hasColor() const {
    return getComponent(COLOR_COMPONENT) != nullptr || getComponent(IS_DYEABLE_COMPONENT) != nullptr;
}

int32_t MobActor::getColor() const {
    return mColor.has_value() ? *mColor : (int32_t) numberIn(getComponent(COLOR_COMPONENT), "value", 0.0f);
}

void MobActor::setColor(ServerNetworkHandler &owner, int32_t color) {
    mColor = color;

    EntityDataMap metadata;
    EntityDataEntry entry;
    entry.mId = ActorFlags::COLOR_DATA_ID;
    entry.mFormat = EntityDataFormat::Byte;
    entry.mByteValue = (int8_t) color;
    metadata.mEntries.push_back(entry);
    owner.sendActorMetadata(*this, metadata);
}

void MobActor::inheritColor(ServerNetworkHandler &owner, const MobActor &firstParent, const MobActor &secondParent) {
    const json::Value *offspring = getComponent("minecraft:offspring");
    const json::Value *combine = offspring == nullptr ? nullptr : offspring->get("combine_parent_colors");
    if (combine == nullptr || !combine->boolean(false) || !firstParent.hasColor() || !secondParent.hasColor())
        return;

    const int32_t first = firstParent.getColor();
    const int32_t second = secondParent.getColor();
    setColor(owner, _mixColors(first, second));
}

int32_t MobActor::_mixColors(int32_t first, int32_t second) {
    const int32_t picked = std::uniform_int_distribution<int32_t>(0, 1)(lifecycleRandom()) == 0 ? first : second;
    if (first == second || first < 0 || first >= DyeColor::COUNT || second < 0 || second >= DyeColor::COUNT)
        return picked;

    // the two dyes' crafting recipe gives the mixed color, as on a crafting table
    const std::string firstDye = DyeColor::identifier((uint8_t) first, DYE_SUFFIX);
    const std::string secondDye = DyeColor::identifier((uint8_t) second, DYE_SUFFIX);
    const CraftingRecipeData *recipes = CraftingRecipeTable::getRecipes();
    const CraftingIngredientData *ingredients = CraftingRecipeTable::getIngredients();
    const CraftingOutputData *outputs = CraftingRecipeTable::getOutputs();
    for (size_t index = 0; index < CraftingRecipeTable::getRecipeCount(); ++index) {
        const CraftingRecipeData &recipe = recipes[index];
        if (recipe.mIngredientCount != 2 || recipe.mOutputCount != 1)
            continue;

        const char *a = ingredients[recipe.mIngredientOffset].mItemId;
        const char *b = ingredients[recipe.mIngredientOffset + 1].mItemId;
        if (a == nullptr || b == nullptr
            || !((firstDye == a && secondDye == b) || (firstDye == b && secondDye == a)))
            continue;

        const uint8_t mixed = DyeColor::fromIdentifier(outputs[recipe.mOutputOffset].mItemId, DYE_SUFFIX);
        if (mixed != DyeColor::INVALID)
            return (int32_t) mixed;
    }
    return picked;
}

void MobActor::inheritOwner(ServerNetworkHandler &owner, const MobActor &firstParent, const MobActor &secondParent) {
    const json::Value *offspring = getComponent("minecraft:offspring");
    const json::Value *inherit = offspring == nullptr ? nullptr : offspring->get("inherit_tamed");
    if (inherit != nullptr && !inherit->boolean(true))
        return;

    const MobActor &parent = firstParent.getOwnerId() != NO_OWNER ? firstParent : secondParent;
    if (parent.getOwnerId() == NO_OWNER || isTamed())
        return;

    mOwnerId = parent.getOwnerId();
    setPersistent(true);
    _setFlag(owner, ActorFlag::Tamed, true);
    _syncOwner(owner);
}

int32_t MobActor::getVariant() const {
    const auto *variant = getDefinitionVariant(ComponentId::Variant);
    return mInheritedVariant.value_or(variant == nullptr ? 0 : variant->mDataValue);
}

const EntityDefinitions::VariantValue *MobActor::getDefinitionVariant(ComponentId kind) const {
    return _fields<EntityDefinitions::VariantValue>(kind);
}

void MobActor::inheritTrust(const MobActor &firstParent, const MobActor *secondParent) {
    std::vector<int64_t> &trusted = _entity().get_or_emplace<TrustComponent>().mTrustedPlayers;
    trusted.clear();
    for (const MobActor *parent: {&firstParent, secondParent}) {
        const int64_t player = parent == nullptr ? NO_OWNER : parent->mBreedableComponent->mLoveCause;
        if (player != NO_OWNER && std::find(trusted.begin(), trusted.end(), player) == trusted.end())
            trusted.push_back(player);
    }
    if (!trusted.empty())
        setPersistent(true);
}

bool MobActor::trusts(const Actor &actor) const {
    const auto *trust = _entity().try_get<TrustComponent>();
    return trust != nullptr && actor.isPlayer()
           && std::find(trust->mTrustedPlayers.begin(), trust->mTrustedPlayers.end(), actor.getUniqueId())
                      != trust->mTrustedPlayers.end();
}

void MobActor::finishBreeding(ServerNetworkHandler &owner) {
    const auto *breedable = getBreedable();
    mBreedableComponent->mLoveTicks = 0;
    mBreedableComponent->mBreedCooldown = breedable == nullptr ? 0 : breedable->mCooldownTicks;
    _setFlag(owner, ActorFlag::InLove, false);
}

void MobActor::_syncBody(ServerNetworkHandler &owner) {
    mBodyDirty = false;
    const auto &groups = mDefinitionState->mComponentGroups;
    const bool sameGroups = mBodyGroups.size() == groups.size()
                            && std::is_permutation(mBodyGroups.begin(), mBodyGroups.end(), groups.begin())
                            && mBodyOwnComponents == mDefinitionState->mOwnComponents;
    if (getDefinition() == nullptr || (mBodySynced && sameGroups))
        return;

    mBodyGroups = groups;
    mBodyOwnComponents = mDefinitionState->mOwnComponents;
    mBodySynced = true;

    _syncGrowsCrop();
    _setFlag(owner, ActorFlag::Baby, getComponent("minecraft:is_baby") != nullptr);
    _setFlag(owner, ActorFlag::Sheared, getComponent("minecraft:is_sheared") != nullptr);
    _setFlag(owner, ActorFlag::BodyRotationBlocked, getComponent(BODY_ROTATION_BLOCKED_COMPONENT) != nullptr);
    _setFlag(owner, ActorFlag::IsIllagerCaptain, getComponent(IS_ILLAGER_CAPTAIN_COMPONENT) != nullptr);
    _setFlag(owner, ActorFlag::Stunned, getComponent(IS_STUNNED_COMPONENT) != nullptr);
    RideControlSystem::syncFlags(owner, *this);
    getAttributes().setClamped(KNOCKBACK_RESISTANCE_ATTRIBUTE,
                               numberIn(getComponent(KNOCKBACK_RESISTANCE_COMPONENT), "value", 0.0f));
    const bool healthChanged = followsDefinitionHealth() && _syncHealthComponent();
    if (_syncMovementAttributes() || healthChanged)
        owner.syncActorAttributes(*this);

    EntityDataMap metadata;
    _appendDefinitionData(metadata);
    if (!metadata.mEntries.empty())
        owner.sendActorMetadata(*this, metadata);
}

bool MobActor::_syncHealthComponent() {
    const json::Value *health = getComponent(HEALTH_COMPONENT);
    const json::Value *maximum = health == nullptr ? nullptr : health->get("max");
    const json::Value *value = health == nullptr ? nullptr : health->get("value");
    // a rolled health keeps what spawning rolled: only a fixed health follows the group
    if (maximum == nullptr || value == nullptr || !value->isNumber() || (float) maximum->number(0.0) == getMaxHealth())
        return false;

    setMaxHealth((float) maximum->number(0.0));
    if (getHealth() > getMaxHealth())
        setHealth(getMaxHealth());
    return true;
}

ActorSize MobActor::definitionSize(const ActorSize &fallback) const {
    mDefinitionSizeFallback = fallback;
    if (const ActorSize *size = storedNominalSize())
        return *size;
    return _resolveDefinitionSize(fallback);
}

ActorSize MobActor::_resolveDefinitionSize(const ActorSize &fallback) const {
    // resolve just the box: rebuilding all components here changes when their tick caches become stale
    const auto *definition = EntityDefinitions::findCompiled(getDefinition());
    const auto findActive = [&](ComponentId id) -> const EntityDefinitions::Component * {
        const auto findIn = [id](const EntityDefinitions::ComponentGroup &group) -> const EntityDefinitions::Component * {
            const auto found = std::find_if(group.rbegin(), group.rend(), [id](const auto &component) {
                return component.mId == (uint32_t) id;
            });
            return found == group.rend() ? nullptr : &*found;
        };

        const auto &given = mDefinitionState->mOwnComponents;
        for (auto own = given.rbegin(); own != given.rend(); ++own) {
            if (const auto *found = findIn((*own)->mCompiled))
                return found->mJson == nullptr ? nullptr : found;
        }
        if (definition == nullptr)
            return nullptr;
        const auto &groups = mDefinitionState->mComponentGroups;
        for (auto name = groups.rbegin(); name != groups.rend(); ++name) {
            const auto group = definition->mGroups.find(*name);
            const auto *found = group != definition->mGroups.end() ? findIn(group->second) : nullptr;
            if (found != nullptr)
                return found;
        }
        return findIn(definition->mBase);
    };

    const auto *box = findActive(ComponentId::CollisionBox);
    const auto *size = box == nullptr ? nullptr : std::get_if<EntityDefinitions::CollisionBox>(&box->mFields);
    const auto *scale = findActive(ComponentId::Scale);
    const auto *value = scale == nullptr ? nullptr : std::get_if<EntityDefinitions::NumericValue>(&scale->mFields);
    mBoxData->mWidth = size == nullptr ? fallback.mWidth : size->mWidth.value_or(fallback.mWidth);
    mBoxData->mHeight = size == nullptr ? fallback.mHeight : size->mHeight.value_or(fallback.mHeight);
    mBoxData->mScale = value == nullptr ? 1.0f : value->mValue.value_or(1.0f);
    // worked out again when the groups change, not as the mob grows: the game does the same
    const auto *byAge = findActive(ComponentId::ScaleByAge);
    const auto *ageable = findActive(ComponentId::Ageable);
    const auto *scales = byAge == nullptr ? nullptr : std::get_if<EntityDefinitions::NumericValue>(&byAge->mFields);
    const auto *growth = ageable == nullptr ? nullptr : std::get_if<EntityDefinitions::Ageable>(&ageable->mFields);
    if (scales != nullptr && growth != nullptr) {
        const float start = scales->mMinimum.value_or(1.0f);
        const float end = scales->mMaximum.value_or(1.0f);
        const float age = (float) mAgeableComponent->mAgeTicks;
        const float grown = growth->mDurationTicks <= 0.0f ? 0.0f : std::clamp(age / growth->mDurationTicks, 0.0f, 1.0f);
        mBoxData->mScale = start + (end - start) * grown;
    }
    return ActorSize{std::max(MINIMUM_BOX_SIDE, mBoxData->mWidth * mBoxData->mScale),
                     std::max(MINIMUM_BOX_SIDE, mBoxData->mHeight * mBoxData->mScale)};
}

bool MobActor::_syncMovementAttributes() {
    // the three attributes behind MovementAttributesComponent, client synced
    bool changed = false;
    for (const MovementAttribute &attribute: MOVEMENT_ATTRIBUTES) {
        const json::Value *component = getComponent(attribute.mComponent);
        ActorAttributes &attributes = getAttributes();
        if (component == nullptr && attributes.getMaximum(attribute.mAttribute) == 0.0f)
            continue;

        changed = attributes.ensure(attribute.mAttribute, attribute.mMinimum, attribute.mMaximum, attribute.mDefault)
                  || changed;
        const float value = numberIn(component, "value", attribute.mDefault);
        if (attributes.get(attribute.mAttribute) == value)
            continue;

        attributes.setClamped(attribute.mAttribute, value);
        changed = true;
    }
    return changed;
}

void MobActor::_appendDefinitionData(EntityDataMap &metadata) const {
    const auto pushInt = [&metadata](int32_t id, int32_t value) {
        EntityDataEntry entry;
        entry.mId = id;
        entry.mFormat = EntityDataFormat::Int;
        entry.mIntValue = value;
        metadata.mEntries.push_back(entry);
    };

    if (mInheritedVariant)
        pushInt(ActorFlags::VARIANT_DATA_ID, *mInheritedVariant);
    else if (const auto *variant = getDefinitionVariant(ComponentId::Variant))
        pushInt(ActorFlags::VARIANT_DATA_ID, variant->mDataValue);
    if (const auto *mark = getDefinitionVariant(ComponentId::MarkVariant))
        pushInt(ActorFlags::MARK_VARIANT_DATA_ID, mark->mDataValue);
    if (mHasCarriedBlock) {
        EntityDataEntry carried;
        carried.mId = ActorFlags::CARRIED_BLOCK_DATA_ID;
        carried.mFormat = EntityDataFormat::Int;
        carried.mIntValue = mCarriedBlock.getHash();
        carried.mIsBlock = true;
        metadata.mEntries.push_back(carried);
    }

    if (hasColor()) {
        EntityDataEntry entry;
        entry.mId = ActorFlags::COLOR_DATA_ID;
        entry.mFormat = EntityDataFormat::Byte;
        entry.mByteValue = (int8_t) getColor();
        metadata.mEntries.push_back(entry);
    }

    const auto *inventory = _fields<EntityDefinitions::Inventory>(ComponentId::Inventory);
    const auto *strength = _fields<EntityDefinitions::Strength>(ComponentId::Strength);
    const bool mountInventory = inventory != nullptr && inventory->mMount;
    if (mountInventory) {
        pushInt(ActorFlags::CONTAINER_SIZE_DATA_ID, (int32_t) inventory->mSize);
        pushInt(ActorFlags::CONTAINER_STRENGTH_DATA_ID, (int32_t) inventory->mSlotsPerStrength);
    }
    if (strength != nullptr || (mountInventory && inventory->mSlotsPerStrength > 0))
        pushInt(ActorFlags::STRENGTH_DATA_ID, getInventoryStrength());
    if (strength != nullptr)
        pushInt(ActorFlags::MAX_STRENGTH_DATA_ID, (int32_t) strength->mMaximum);

    if (MobEconomy::isTrader(*this))
        mEconomy.appendMetadata(metadata);

    if (mOwnerId != NO_OWNER) {
        EntityDataEntry entry;
        entry.mId = ActorFlags::OWNER_DATA_ID;
        entry.mFormat = EntityDataFormat::Long;
        entry.mLongValue = mOwnerId;
        metadata.mEntries.push_back(entry);
    }

    const json::Value *nameable = getComponent(NAMEABLE_COMPONENT);
    if (const json::Value *shown = nameable == nullptr ? nullptr : nameable->get("always_show")) {
        EntityDataEntry entry;
        entry.mId = ActorFlags::ALWAYS_SHOW_NAME_TAG_DATA_ID;
        entry.mFormat = EntityDataFormat::Byte;
        entry.mByteValue = shown->boolean(false) ? 1 : 0;
        metadata.mEntries.push_back(entry);
    }
}

void MobActor::_appendBoxData(EntityDataMap &metadata, int32_t id) const {
    // a size the class sets itself, as a slime does, has no scale
    const ActorSize size = getSize();
    EntityDataEntry entry;
    entry.mId = id;
    entry.mFormat = EntityDataFormat::Float;
    if (id == ActorFlags::SCALE_DATA_ID)
        entry.mFloatValue = mBoxData->mScale;
    else if (id == ActorFlags::WIDTH_DATA_ID)
        entry.mFloatValue = mDefinitionSizeFallback ? mBoxData->mWidth : size.mWidth;
    else
        entry.mFloatValue = mDefinitionSizeFallback ? mBoxData->mHeight : size.mHeight;
    metadata.mEntries.push_back(entry);
}

void MobActor::_appendDirtyData(EntityDataMap &metadata) const {
    ServerActor::_appendDirtyData(metadata);
    for (const int32_t id: BOX_DATA_IDS) {
        if (_isDataDirty(id))
            _appendBoxData(metadata, id);
    }
    if (!_isDataDirty(ActorFlags::JUMP_DURATION_DATA_ID))
        return;

    const auto *duration = _entity().try_get<ActorDataJumpDurationComponent>();
    EntityDataEntry entry;
    entry.mId = ActorFlags::JUMP_DURATION_DATA_ID;
    entry.mFormat = EntityDataFormat::Byte;
    entry.mByteValue = duration == nullptr ? (int8_t) 0 : duration->mTicks;
    metadata.mEntries.push_back(entry);
}

void MobActor::fillSpawnMetadata(EntityDataMap &metadata) const {
    const int32_t flagIds[] = {ActorFlags::FLAGS_DATA_ID, ActorFlags::FLAGS_2_DATA_ID, ActorFlags::FLAGS_3_DATA_ID};
    const int64_t flagValues[] = {getFlags().getLowBits(), getFlags().getHighBits(),
                                   getFlags().getExtendedBits()};
    for (int index = 0; index < 3; index++) {
        EntityDataEntry entry;
        entry.mId = flagIds[index];
        entry.mFormat = EntityDataFormat::Long;
        entry.mLongValue = flagValues[index];
        metadata.mEntries.push_back(entry);
    }

    EntityDataEntry nameplateDistance;
    nameplateDistance.mId = ActorFlags::NAMEPLATE_RENDER_DISTANCE_DATA_ID;
    nameplateDistance.mFormat = EntityDataFormat::Float;
    nameplateDistance.mFloatValue = getNameplateRenderDistance();
    metadata.mEntries.push_back(nameplateDistance);

    for (const int32_t id: BOX_DATA_IDS)
        _appendBoxData(metadata, id);

    mLeash.appendSpawnMetadata(metadata);
    _appendDefinitionData(metadata);
    MobAmbientSounds::fillSpawnMetadata(*this, metadata);
}

void MobActor::_syncOwner(ServerNetworkHandler &owner) {
    if (mOwnerId == NO_OWNER && !mLegacyOwnerName.empty()) {
        for (auto &entry: owner.getPlayers()) {
            if (entry.second.isSpawned() && entry.second.getName() == mLegacyOwnerName) {
                mOwnerId = entry.second.getUniqueId();
                mLegacyOwnerName.clear();
                break;
            }
        }
    }

    if (mOwnerId == mSyncedOwnerId)
        return;

    mSyncedOwnerId = mOwnerId;
    EntityDataMap metadata;
    EntityDataEntry entry;
    entry.mId = ActorFlags::OWNER_DATA_ID;
    entry.mFormat = EntityDataFormat::Long;
    entry.mLongValue = mOwnerId;
    metadata.mEntries.push_back(entry);
    owner.sendActorMetadata(*this, metadata);
}

const json::Value *MobActor::getDefinition() const {
    return mDefinitionState->resolve(getTypeId());
}

void MobActor::_rebuildComponents() const {
    auto &state = *mDefinitionState;
    state.mComponents.clear();
    mDefinitionPhysicsStale = true;
    state.rebuild(getTypeId(), [&state](const EntityDefinitions::Component &component) {
        const std::string &name = EntityDefinitions::getComponentName(component.mId);
        if (component.mJson == nullptr)
            state.mComponents.erase(name);
        else
            state.mComponents[name] = component.mJson;
    });
}

const std::unordered_map<std::string, const json::Value *> &MobActor::getComponents() const {
    auto &state = *mDefinitionState;
    if (state.mComponentsDirty)
        _rebuildComponents();
    return state.mComponents;
}

const json::Value *MobActor::getComponent(const std::string &name) const {
    return _findComponent(name);
}

const json::Value *MobActor::getComponent(const char *name) const {
    return _findComponent(name);
}

const json::Value *MobActor::_findComponent(std::string_view name) const {
    return getComponent((ComponentId) EntityDefinitions::findComponentId(name));
}

const json::Value *MobActor::getComponent(ComponentId id) const {
    const auto *component = _component(id);
    return component == nullptr ? nullptr : component->mJson;
}

bool MobActor::ignoresMovementSlowdown(const std::string &blockName) const {
    const json::Value *immunity = getComponent(SLOWDOWN_IMMUNITY_COMPONENT);
    if (immunity != mSlowdownImmunityComponent) {
        mSlowdownImmunityComponent = immunity;
        mSlowdownImmuneBlocks.clear();
        const json::Value *blocks = immunity == nullptr ? nullptr : immunity->get("blocks");
        if (blocks != nullptr && blocks->isArray()) {
            for (const std::unique_ptr<json::Value> &block: blocks->mArray)
                mSlowdownImmuneBlocks.push_back(BlockStateUpgrades::currentName(block->string()));
        }
    }

    return std::find(mSlowdownImmuneBlocks.begin(), mSlowdownImmuneBlocks.end(), blockName)
           != mSlowdownImmuneBlocks.end();
}

bool MobActor::burnsInDaylight() const {
    return getComponent(ComponentId::BurnsInDaylight) != nullptr;
}

// anything in protection_slot (the head by default) blocks the fire and is not worn
bool MobActor::shieldFromSunlight() const {
    const json::Value *component = getComponent(ComponentId::BurnsInDaylight);
    const json::Value *slotName = component == nullptr ? nullptr : component->get("protection_slot");
    const int slot = slotName == nullptr ? MobEquipment::HEAD : MobEquipment::slotIndexOf(slotName->string());
    return !getEquipment().getSlot(slot < 0 ? MobEquipment::HEAD : slot).isAir();
}

const std::vector<std::string> &MobActor::getTypeFamilies() const {
    static const std::vector<std::string> empty;
    const auto *families = _fields<std::vector<std::string>>(ComponentId::TypeFamily);
    return families == nullptr ? empty : *families;
}

std::vector<std::string> MobActor::getFamilies() const {
    return getTypeFamilies();
}

float MobActor::getMovementSpeed() const {
    return _rolledValue(_fields<EntityDefinitions::NumericValue>(ComponentId::Movement), mRolledMovementSpeed,
                        DEFAULT_MOVEMENT_SPEED);
}

float MobActor::getMovementModifierScale() const {
    const float speed = getMovementSpeed();
    const float added = mMovementModifier + mSoulSpeedBonus;
    if (added == 0.0f || speed <= 0.0f)
        return 1.0f;
    return std::max(0.0f, speed + added) / speed;
}

float MobActor::getFollowRange() const {
    const auto *range = _fields<EntityDefinitions::NumericValue>(ComponentId::FollowRange);
    return range == nullptr ? DEFAULT_FOLLOW_RANGE : range->mValue.value_or(DEFAULT_FOLLOW_RANGE);
}

float MobActor::getJumpStrength() const {
    return _rolledValue(_fields<EntityDefinitions::NumericValue>(ComponentId::JumpStrength), mRolledJumpStrength,
                        DEFAULT_JUMP_STRENGTH);
}

float MobActor::_rolledValue(const EntityDefinitions::NumericValue *component, float &rolled, float fallback) const {
    if (component == nullptr)
        return fallback;

    if (!component->mRange)
        return component->mValue.value_or(fallback);

    if (rolled >= 0.0f)
        return rolled;

    const float minimum = component->mMinimum.value_or(fallback);
    const float maximum = component->mMaximum.value_or(minimum);
    rolled = maximum > minimum ? std::uniform_real_distribution<float>(minimum, maximum)(lifecycleRandom()) : minimum;
    return rolled;
}

bool MobActor::hasComponentGroup(const std::string &group) const {
    return mDefinitionState->hasGroup(group);
}

void MobActor::addComponentGroup(const std::string &group) {
    if (!mDefinitionState->addGroup(group))
        return;

    _markComponentsChanged();

    if (const json::Value *added = getDefinition() == nullptr ? nullptr : mDefinitionState->findGroup(group))
        _onComponentsAdded(*added);
}

void MobActor::_onComponentsAdded(const json::Value &added) {
    if (added.get("minecraft:strength") != nullptr)
        _entity().remove<StrengthComponent>();
    if (added.get("minecraft:variant") != nullptr)
        mInheritedVariant.reset();
    if (added.get("minecraft:ageable") != nullptr)
        *mAgeableComponent = AgeableComponent();
    // only an added group sets the color: one loaded back keeps the saved, maybe dyed, color
    if (const json::Value *color = added.get(COLOR_COMPONENT))
        mColor = (int32_t) numberIn(color, "value", 0.0f);
    mAddRider.queue(added.get(ADD_RIDER_COMPONENT));
    // the game restocks once per added minecraft:trade_resupply; the schedule removes the group again
    if (added.get(TRADE_RESUPPLY_COMPONENT) != nullptr)
        mEconomy.resupply();
}

bool MobActor::giveComponent(const std::string &name, const std::string &text) {
    const auto *component = EntityDefinitions::internOwn(name, text);
    if (component == nullptr)
        return false;
    if (!mDefinitionState->give(*component))
        return true;

    _markComponentsChanged();
    _onComponentsAdded(*component->mGroup);
    return true;
}

bool MobActor::takeComponentBack(const std::string &name) {
    const auto *component = mDefinitionState->takeBack(name);
    if (component == nullptr)
        return false;

    _markComponentsChanged();
    if (component->mGroup->get(TIMER_COMPONENT) != nullptr)
        DefinitionTimer::restart(_entity());
    return true;
}

void MobActor::removeComponentGroup(const std::string &group) {
    if (!mDefinitionState->removeGroup(group))
        return;

    _markComponentsChanged();

    const json::Value *removed = getDefinition() == nullptr ? nullptr : mDefinitionState->findGroup(group);
    if (removed != nullptr && removed->get(TIMER_COMPONENT) != nullptr)
        DefinitionTimer::restart(_entity());
}

void MobActor::_markComponentsChanged() {
    mDefinitionState->mComponentsDirty = true;
    mGoalsDirty = true;
    mTickSystemsDirty = true;
    mBodyDirty = true;
    if (!mDefinitionSizeFallback)
        return;

    const ActorDataBoundingBoxComponent previous = *mBoxData;
    setNominalSize(_resolveDefinitionSize(*mDefinitionSizeFallback));
    sizeChanged();
    if (mBoxData->mScale != previous.mScale)
        markDataDirty(ActorFlags::SCALE_DATA_ID);
    if (mBoxData->mWidth != previous.mWidth)
        markDataDirty(ActorFlags::WIDTH_DATA_ID);
    if (mBoxData->mHeight != previous.mHeight)
        markDataDirty(ActorFlags::HEIGHT_DATA_ID);
}

bool MobActor::isPanicking() const {
    return _entity().all_of<IsPanickingFlagComponent>();
}

void MobActor::setPanicking(bool panicking) {
    if (panicking)
        _entity().emplace_or_replace<IsPanickingFlagComponent>();
    else
        _entity().remove<IsPanickingFlagComponent>();
}

bool MobActor::canSeeInvisible() const {
    return _entity().all_of<CanSeeInvisibleFlagComponent>();
}

bool MobActor::isChasingDuringPlay() const {
    return _entity().all_of<IsChasingDuringPlayFlagComponent>();
}

void MobActor::setChasingDuringPlay(bool chasing) {
    if (chasing)
        _entity().emplace_or_replace<IsChasingDuringPlayFlagComponent>();
    else
        _entity().remove<IsChasingDuringPlayFlagComponent>();
}

MobAngerLevel &MobActor::getAngerLevel() {
    return _entity().get_or_emplace<AngerLevelComponent>().mAngerLevel;
}

const MobAngerLevel &MobActor::getAngerLevel() const {
    static const MobAngerLevel CALM{};
    const auto *component = _entity().try_get<AngerLevelComponent>();
    return component == nullptr ? CALM : component->mAngerLevel;
}

std::optional<Vector3i> MobActor::getSuspectPosition() const {
    const auto *suspect = _entity().try_get<SuspectTrackingComponent>();
    return suspect == nullptr ? std::nullopt : std::optional<Vector3i>(suspect->mPosition);
}

int64_t MobActor::getSuspectTick() const {
    const auto *suspect = _entity().try_get<SuspectTrackingComponent>();
    return suspect == nullptr ? 0 : suspect->mTick;
}

void MobActor::setSuspectPosition(const Vector3i &position, int64_t tick) {
    _entity().emplace_or_replace<SuspectTrackingComponent>(SuspectTrackingComponent{position, tick});
}

void MobActor::clearSuspectPosition() {
    _entity().remove<SuspectTrackingComponent>();
}

void MobActor::setHomePosition(const Vector3f &position) {
    _entity().emplace_or_replace<HomeComponent>(HomeComponent{position, getDimension()});
}

void MobActor::settleHome() {
    if (!_entity().all_of<HomeComponent>())
        setHomePosition(getPosition());
}

bool MobActor::hasHome() const {
    const auto *home = _entity().try_get<HomeComponent>();
    return home != nullptr && home->mPosition.has_value() && home->mDimension.value_or(getDimension()) == getDimension();
}

const Vector3f &MobActor::getHomePosition() const {
    return *_entity().get<HomeComponent>().mPosition;
}

void MobActor::_tickHome(ServerNetworkHandler &owner) {
    const auto *home = _fields<EntityDefinitions::Home>(ComponentId::Home);
    if (home == nullptr || home->mBlocks.empty() || !hasHome())
        return;
    auto &state = _entity().get<HomeComponent>();
    if (++state.mCheckTicks <= HOME_CHECK_TICKS)
        return;

    state.mCheckTicks = 0;
    const Vector3f &position = *state.mPosition;
    // a block not loaded is unknown: the home stays
    const BlockState *block = owner.getLevelFor(*this).peekBlockPtr(
            (int32_t) std::floor(position.x), (int32_t) std::floor(position.y), (int32_t) std::floor(position.z));
    if (block != nullptr && std::find(home->mBlocks.begin(), home->mBlocks.end(), block->mName) == home->mBlocks.end())
        state.mPosition.reset();
}

void MobActor::_tickDryingOut(ServerNetworkHandler &owner) {
    const auto *source = _component(ComponentId::DryingOutTimer);
    auto *state = _entity().try_get<DryingOutTimerComponent>();
    if (source == nullptr) {
        if (state != nullptr)
            _entity().remove<DryingOutTimerComponent>();
        return;
    }

    using State = DryingOutTimerComponent::State;
    const auto &timer = std::get<EntityDefinitions::DryingOutTimer>(source->mFields);
    if (state == nullptr || state->mSource != source->mJson)
        state = &_entity().emplace_or_replace<DryingOutTimerComponent>(
                DryingOutTimerComponent{source->mJson, timer.mTotalTicks});
    if (state->mState == State::Stopped || !isAlive())
        return;

    Level &level = owner.getLevelFor(*this);
    const Vector3f &position = getPosition();
    const Vector3i block((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                         (int32_t) std::floor(position.z));
    if (LiquidBlocksFetch::at(level, position).water || PrecipitationSystem::isRainingOn(level, block)) {
        state->mState = State::Stopped;
        EntityEvents::fireTrigger(owner, *this, timer.mStoppedEvent);
        return;
    }

    if (state->mTicks > 0 && --state->mTicks > 0)
        return;
    if (state->mState == State::Drying) {
        state->mState = State::Dried;
        EntityEvents::fireTrigger(owner, *this, timer.mDriedOutEvent);
    }
}

void MobActor::onWaterSplashed(ServerNetworkHandler &owner) {
    const auto *timer = _fields<EntityDefinitions::DryingOutTimer>(ComponentId::DryingOutTimer);
    auto *state = _entity().try_get<DryingOutTimerComponent>();
    if (timer == nullptr || state == nullptr || timer->mRefillTicks == 0
        || state->mState == DryingOutTimerComponent::State::Stopped)
        return;

    state->mTicks = std::min(timer->mTotalTicks, state->mTicks + timer->mRefillTicks);
    if (state->mState == DryingOutTimerComponent::State::Dried) {
        state->mState = DryingOutTimerComponent::State::Drying;
        EntityEvents::fireTrigger(owner, *this, timer->mRecoverEvent);
    }
}

void MobActor::_tickInsideBlockNotifier(ServerNetworkHandler &owner) {
    const auto *source = _component(ComponentId::InsideBlockNotifier);
    auto *state = _entity().try_get<InsideBlockNotifierComponent>();
    if (source == nullptr) {
        if (state != nullptr)
            _entity().remove<InsideBlockNotifierComponent>();
        return;
    }

    const auto &entries = std::get<EntityDefinitions::InsideBlockNotifier>(source->mFields).mEntries;
    if (state == nullptr || state->mSource != source->mJson)
        state = &_entity().emplace_or_replace<InsideBlockNotifierComponent>(
                InsideBlockNotifierComponent{source->mJson, std::vector<bool>(entries.size(), false)});

    Level &level = owner.getLevelFor(*this);
    const AxisAlignedBB box = ActorPushSystem::boundingBoxOf(*this);
    std::vector<bool> inside(entries.size(), false);
    for (int32_t x = (int32_t) std::floor(box.mMinX); (float) x < box.mMaxX; ++x) {
        for (int32_t y = (int32_t) std::floor(box.mMinY); (float) y < box.mMaxY; ++y) {
            for (int32_t z = (int32_t) std::floor(box.mMinZ); (float) z < box.mMaxZ; ++z) {
                const BlockState *block = level.peekBlockPtr(x, y, z);
                for (size_t index = 0; block != nullptr && index < entries.size(); ++index)
                    inside[index] = inside[index] || BlockPlacementFilter::matches(entries[index].mBlock, *block);
            }
        }
    }

    // kept before the events: one can move the mob, and this state with it, to another registry
    const std::vector<bool> before = std::exchange(state->mInside, inside);
    for (size_t index = 0; index < entries.size(); ++index) {
        if (inside[index] != before[index])
            EntityEvents::fireTrigger(owner, *this,
                                      inside[index] ? entries[index].mEnteredEvent : entries[index].mExitedEvent);
    }
}

void MobActor::markBorn() {
    mBorn = true;
}

void MobActor::_refreshTickSystemsMask() {
    mTickSystemsDirty = false;
    uint32_t mask = 0;
    if (getComponent(ComponentId::Transformation) != nullptr || _entity().all_of<TransformationComponent>())
        mask |= TICK_TRANSFORMATION;
    if (getComponent(ComponentId::IsShaking) != nullptr || getFlags().get(ActorFlag::Shaking))
        mask |= TICK_SHAKING;
    mTickSystemsMask = mask;
}

bool MobActor::fireBlockEvent(ServerNetworkHandler &owner, const Vector3i &position, const std::string &event) {
    Level &level = owner.getLevelFor(*this);
    const BlockState *state = level.peekBlockPtr(position.x, position.y, position.z);
    if (state == nullptr)
        return false;

    const BlockState copy = *state;
    const Block *block = VanillaBlocks::fromIdentifier(copy.mName);
    return block != nullptr && block->onActorEvent(owner, level, position, copy, event, *this);
}

void MobActor::setCarriedBlock(ServerNetworkHandler &owner, const BlockState &state) {
    mCarriedBlock = state;
    mHasCarriedBlock = true;

    EntityDataMap metadata;
    _appendDefinitionData(metadata);
    owner.sendActorMetadata(*this, metadata);
}

void MobActor::fireEvent(ServerNetworkHandler &owner, const std::string &event, Actor *other) {
    EntityEvents::fire(owner, *this, event, 0, other);
}

void MobActor::onAttackBlocked(ServerNetworkHandler &owner, Actor &blocker) {
    const json::Value *blocked = getComponent(RAVAGER_BLOCKED_COMPONENT);
    if (blocked == nullptr)
        return;

    // one reaction per blocked bite: a choice with a value fires it (the ravager's stun) and halves the push
    const json::Value *choices = blocked->get("reaction_choices");
    const json::Value *reaction = choices != nullptr && choices->isArray() && !choices->mArray.empty()
                                          ? weightedPick(*choices).get("value")
                                          : nullptr;
    float strength = numberIn(blocked, "knockback_strength", DEFAULT_BLOCKED_KNOCKBACK) * BLOCKED_KNOCKBACK_SCALE;
    if (reaction != nullptr) {
        EntityEvents::fireTrigger(owner, *this, reaction, &blocker);
        strength *= 0.5f;
    }

    const Vector3f self = getPosition();
    const Vector3f other = blocker.getPosition();
    owner.knockBack(blocker, other.x - self.x, other.z - self.z, strength);
}

float MobActor::getAttackDamage() const {
    const json::Value *attack = getComponent("minecraft:attack");
    const json::Value *damage = attack == nullptr ? nullptr : attack->get("damage");
    if (damage == nullptr) {
        // the cat and the ocelot set their attack damage attribute with this component instead
        return numberIn(getComponent("minecraft:attack_damage"), "value", 0.0f);
    }

    if (damage->isArray() && damage->mArray.size() == 2) {
        // the game swaps a reversed array, never a reversed object
        const int minimum = damage->mArray[0]->integer(0);
        const int maximum = damage->mArray[1]->integer(0);
        return (float) randomRange(std::min(minimum, maximum), std::max(minimum, maximum));
    }

    if (damage->isObject())
        return (float) randomRange((int) numberIn(damage, "range_min", 0.0f),
                                   (int) numberIn(damage, "range_max", 0.0f));

    return (float) damage->number(0.0);
}

Tag MobActor::saveNbt() const {
    Tag data = ServerActor::saveNbt();

    mDefinitionState->saveGroups(data, getTypeId());
    mDefinitionState->saveOwn(data);
    getAngerLevel().save(data);
    data.putInt(TAG_AGE, mAgeableComponent->mAgeTicks);
    // written only when set
    if (mActorVersion != 0)
        data.putInt(TAG_ACTOR_VERSION, mActorVersion);
    if (mAgeableComponent->mPaused)
        data.putByte(TAG_GROWTH_PAUSED, 1);
    data.putInt(TAG_BREED_COOLDOWN, mBreedableComponent->mBreedCooldown);
    if (mBreedableComponent->mLoveCause != NO_OWNER)
        data.putLong(TAG_LOVE_CAUSE, mBreedableComponent->mLoveCause);
    if (getFlags().get(ActorFlag::Trusting))
        data.putByte(TAG_TRUSTING, 1);
    if (getFlags().get(ActorFlag::Pregnant))
        data.putByte(TAG_PREGNANT, 1);
    if (const auto *bribe = _entity().try_get<BribeableComponent>())
        data.putInt(TAG_BRIBE_TIME, bribe->mBribeTicks);
    if (const auto *trust = _entity().try_get<TrustComponent>()) {
        data.putInt(TAG_TRUSTED_COUNT, (int32_t) trust->mTrustedPlayers.size());
        for (size_t index = 0; index < trust->mTrustedPlayers.size(); ++index)
            data.putLong(TAG_TRUSTED_PLAYER + std::to_string(index), trust->mTrustedPlayers[index]);
    }
    if (const auto *genetics = _entity().try_get<GeneticsComponent>()) {
        std::vector<Tag> genes;
        for (const GeneticsComponent::Gene &gene: genetics->mGenes) {
            Tag entry = Tag::ofCompound();
            entry.putInt(TAG_MAIN_ALLELE, gene.mMainAllele);
            entry.putInt(TAG_HIDDEN_ALLELE, gene.mHiddenAllele);
            genes.push_back(std::move(entry));
        }
        data.put(TAG_GENES, Tag::ofList(Tag::Type::Compound, std::move(genes)));
    }
    data.putLong(TAG_OWNER, mOwnerId);
    if (!mLegacyOwnerName.empty())
        data.putString(TAG_TAMED_BY, mLegacyOwnerName);
    const json::Value *idleSit = getComponent("minecraft:behavior.random_look_around_and_sit");
    const bool preservePose = idleSit != nullptr && flagIn(*idleSit, "continue_sitting_on_reload")
                              && getComponent("minecraft:sittable") == nullptr;
    const bool sitting = mSitComponent->mSitting || (preservePose && getFlags().get(ActorFlag::Sitting));
    data.putByte(TAG_SITTING, sitting ? 1 : 0);
    data.putInt("Variant", getVariant());
    const auto *mark = getDefinitionVariant(ComponentId::MarkVariant);
    const auto *skin = getDefinitionVariant(ComponentId::SkinId);
    data.putInt("MarkVariant", mark == nullptr ? 0 : mark->mDataValue);
    data.putInt("SkinID", skin == nullptr ? 0 : skin->mDataValue);
    data.putByte(TAG_COLOR, (int8_t) getColor());
    data.putByte("Color2", (int8_t) numberIn(getComponent("minecraft:color2"), "value", 0.0f));
    data.putByte("IsBaby", getComponent("minecraft:is_baby") != nullptr ? 1 : 0);
    data.putByte("IsTamed", getComponent("minecraft:is_tamed") != nullptr || mOwnerless ? 1 : 0);
    data.putByte("Saddled", getComponent("minecraft:is_saddled") != nullptr ? 1 : 0);
    if (getComponent("minecraft:strength") != nullptr || _entity().all_of<StrengthComponent>())
        data.putInt("Strength", getInventoryStrength());
    data.putByte("Chested", getComponent("minecraft:is_chested") != nullptr ? 1 : 0);
    data.putByte("Sheared", getComponent("minecraft:is_sheared") != nullptr ? 1 : 0);
    data.putInt("InLove", mBreedableComponent->mLoveTicks);
    if (mMountTamingComponent->mTemper >= 0)
        data.putInt(TAG_TEMPER, mMountTamingComponent->mTemper);
    DefinitionTimer::save(_entity(), data);
    if (mTargetCaptainId != 0)
        data.putLong(TAG_TARGET_CAPTAIN, mTargetCaptainId);
    if (mBreathing->mAirSupply != BreathableComponent::UNSET_AIR_SUPPLY)
        data.putShort(TAG_AIR, (int16_t) std::clamp(mBreathing->mAirSupply, -32768, 32767));
    if (mRolledMovementSpeed >= 0.0f)
        data.putFloat(TAG_MOVEMENT_SPEED, mRolledMovementSpeed);
    if (mRolledJumpStrength >= 0.0f)
        data.putFloat(TAG_JUMP_STRENGTH, mRolledJumpStrength);
    if (const auto *state = _entity().try_get<HomeComponent>(); state != nullptr && state->mPosition.has_value()) {
        Tag home = Tag::ofList(Tag::Type::Float);
        home.addToList(Tag::ofFloat(state->mPosition->x));
        home.addToList(Tag::ofFloat(state->mPosition->y));
        home.addToList(Tag::ofFloat(state->mPosition->z));
        data.put(TAG_HOME, home);
        data.putInt(TAG_HOME_DIMENSION, (int32_t) state->mDimension.value_or(getDimension()));
    }
    if (mHasCarriedBlock)
        data.put(TAG_CARRIED_BLOCK, mCarriedBlock.toNbt());
    const bool trader = MobEconomy::isTrader(*this);
    if (trader)
        mEconomy.saveNbt(data);
    mEconomy.savePersistingNbt(data, trader);
    getEquipment().saveNbt(data);
    if (const auto spawner = _findEntitySpawner())
        spawner->saveNbt(data);
    mLeash.saveNbt(data);
    mDweller.saveNbt(*this, data);

    return data;
}

void MobActor::loadNbt(const Tag &data) {
    ServerActor::loadNbt(data);
    MobAngerLevel anger;
    anger.load(data);
    if (!anger.getNuisances().empty())
        getAngerLevel() = std::move(anger);

    auto &spawnEvent = _definitionIdentifier().mInitEvent;
    spawnEvent = data.getString(TAG_SPAWN_EVENT, spawnEvent);
    const auto entity = _entity();
    DefinitionTimer::load(entity, data);

    mAgeableComponent->mAgeTicks = data.getInt(TAG_AGE, 0);
    mActorVersion = data.getInt(TAG_ACTOR_VERSION, 0);
    mAgeableComponent->mPaused = data.getByte(TAG_GROWTH_PAUSED, 0) != 0;
    mBreedableComponent->mBreedCooldown = data.getInt(TAG_BREED_COOLDOWN, 0);
    mBreedableComponent->mLoveCause = data.getLong(TAG_LOVE_CAUSE, data.getLong(TAG_LEGACY_LOVE_CAUSE, NO_OWNER));
    getFlags().set(ActorFlag::Trusting, data.getByte(TAG_TRUSTING, 0) != 0);
    getFlags().set(ActorFlag::Pregnant, data.getByte(TAG_PREGNANT, 0) != 0);
    const int32_t bribeTicks = data.getInt(TAG_BRIBE_TIME, 0);
    if (bribeTicks > 0) {
        entity.emplace_or_replace<BribeableComponent>().mBribeTicks = bribeTicks;
        getFlags().set(ActorFlag::Bribed, true);
    }
    const int32_t trustedCount = std::clamp(data.getInt(TAG_TRUSTED_COUNT, 0), 0, MAX_TRUSTED_PLAYERS);
    if (trustedCount > 0) {
        auto &trusted = entity.emplace_or_replace<TrustComponent>().mTrustedPlayers;
        for (int32_t index = 0; index < trustedCount; ++index)
            trusted.push_back(data.getLong(TAG_TRUSTED_PLAYER + std::to_string(index), NO_OWNER));
    }
    const Tag *genes = data.get(TAG_GENES);
    if (genes != nullptr && genes->isList()) {
        auto &carried = entity.emplace_or_replace<GeneticsComponent>().mGenes;
        for (const Tag &gene: genes->getList())
            carried.push_back({gene.getInt(TAG_MAIN_ALLELE, 0), gene.getInt(TAG_HIDDEN_ALLELE, 0)});
    }
    mOwnerId = data.getLong(TAG_OWNER, NO_OWNER);
    mLegacyOwnerName = mOwnerId == NO_OWNER ? data.getString(TAG_TAMED_BY, std::string()) : std::string();
    // the game keeps an ownerless tame only as IsTamed
    mOwnerless = mOwnerId == NO_OWNER && mLegacyOwnerName.empty() && data.getByte("IsTamed", 0) != 0;
    mSitComponent->mSitting = data.getByte(TAG_SITTING, 0) != 0;
    if (data.contains(TAG_COLOR))
        mColor = (int32_t) data.getByte(TAG_COLOR, 0);
    mBreedableComponent->mLoveTicks = std::max(0, data.getInt("InLove", 0));
    mMountTamingComponent->mTemper = data.getInt(TAG_TEMPER, -1);
    if (const int32_t strength = data.getInt("Strength", -1); strength >= 0)
        _entity().emplace_or_replace<StrengthComponent>(strength);
    else
        _entity().remove<StrengthComponent>();
    mTargetCaptainId = data.getLong(TAG_TARGET_CAPTAIN, 0);
    mEconomy.loadNbt(data);
    mDweller.loadNbt(data);
    mAdmiration.resumeAfterLoad();
    if (data.contains(TAG_AIR))
        setAirSupply(data.getShort(TAG_AIR, 0));
    mRolledMovementSpeed = data.getFloat(TAG_MOVEMENT_SPEED, attributeIn(data, "minecraft:movement", -1.0f));
    mRolledJumpStrength = data.getFloat(TAG_JUMP_STRENGTH, attributeIn(data, JUMP_STRENGTH_COMPONENT, -1.0f));
    const Tag *home = data.get(TAG_HOME);
    if (home != nullptr && home->isList() && home->getList().size() == 3) {
        const std::vector<Tag> &values = home->getList();
        auto &state = entity.emplace_or_replace<HomeComponent>();
        state.mPosition = Vector3f(values[0].asFloat(), values[1].asFloat(), values[2].asFloat());
        if (data.contains(TAG_HOME_DIMENSION))
            state.mDimension = (DimensionType) data.getInt(TAG_HOME_DIMENSION, 0);
    }
    const Tag *carried = data.get(TAG_CARRIED_BLOCK);
    if (carried != nullptr && carried->isCompound()) {
        const std::string name = carried->getString("name", mCarriedBlock.mName);
        const Tag *states = carried->get("states");
        mCarriedBlock = states != nullptr && states->isCompound() ? BlockState(name, *states) : BlockState(name);
        mHasCarriedBlock = true;
    }
    getFlags().set(ActorFlag::Tamed, isTamed());
    getFlags().set(ActorFlag::Sitting, mSitComponent->mSitting);
    if (const auto spawner = _findEntitySpawner()) {
        spawner->loadNbt(data);
    } else {
        MobEntitySpawner pending;
        pending.loadNbt(data);
        if (pending.hasSavedTicks())
            _storeEntitySpawner(std::make_shared<MobEntitySpawner>(std::move(pending)));
    }
    mLeash.loadNbt(data);
    getFlags().set(ActorFlag::Leashed, mLeash.isLeashed());

    const bool groupsLoaded = mDefinitionState->loadGroups(data, getTypeId());
    mDefinitionState->loadOwn(data);
    const Tag *legacyGroups = data.get(TAG_COMPONENT_GROUPS);
    if (!groupsLoaded && legacyGroups != nullptr && legacyGroups->getType() == Tag::Type::List) {
        auto &groups = mDefinitionState->mComponentGroups;
        groups.clear();
        for (const Tag &group: legacyGroups->getList())
            groups.push_back(group.asString());
    } else if (!groupsLoaded
               && (!data.contains(FalconDataVersion::TAG, Tag::Type::Long)
                   || !data.contains("UniqueID", Tag::Type::Long))) {
        // chunk generation also loads actor tags here, before their first spawn
        return;
    }

    mDefinitionStarted = true;
    _markComponentsChanged();
    // a loaded mob got its spell effects before it was saved
    mDefinitionState->mSpellEffects = getComponent(ComponentId::SpellEffects);
    const int32_t variant = data.getInt("Variant", 0);
    if (variant != 0 && getDefinitionVariant(ComponentId::Variant) == nullptr)
        mInheritedVariant = variant;
    const json::Value *idleSit = getComponent("minecraft:behavior.random_look_around_and_sit");
    if (idleSit != nullptr && flagIn(*idleSit, "continue_sitting_on_reload")
        && getComponent("minecraft:sittable") == nullptr)
        mSitComponent->mSitting = false;
}

void MobActor::onDamaged(ServerNetworkHandler &owner, Actor *attacker) {
    mLastHurtTick = owner.getCurrentTick();
    mNoActionTime->mTicks = 0;
    mLastHurtBy = attacker != nullptr && attacker != this ? attacker->getRuntimeId() : 0;
    mHurtCount++;
    mAdmiration.abort(owner, *this);
    mDweller.onHurt(owner, *this, attacker != this ? attacker : nullptr);

    Actor *other = attacker != this ? attacker : nullptr;
    EntityEvents::fireTrigger(owner, *this, getComponent(ON_HURT_COMPONENT), other);
    if (other != nullptr && other->isPlayer())
        EntityEvents::fireTrigger(owner, *this, getComponent(ON_HURT_BY_PLAYER_COMPONENT), other);
}

bool MobActor::setTarget(ServerNetworkHandler &owner, uint64_t runtimeId) {
    if (runtimeId != 0 && runtimeId != mTargetRuntimeId) {
        EventSignal<ActorTargetBeforeEvent> &targeting = owner.getEventBus().before().mActorTarget;
        if (targeting.hasSubscribers()) {
            ActorTargetBeforeEvent event(*this, findActor(owner, runtimeId));
            targeting.emit(event);
            if (event.isCancelled())
                return false;
        }
    }

    if (mTargetRuntimeId == 0 && runtimeId != 0)
        mTargetAcquired = true;
    mTargetRuntimeId = runtimeId;
    return true;
}

void MobActor::_syncTarget(ServerNetworkHandler &owner) {
    if (mTargetRuntimeId == mSyncedTargetRuntimeId || !syncsTargetData())
        return;

    mSyncedTargetRuntimeId = mTargetRuntimeId;
    const Actor *target = mTargetRuntimeId == 0 ? nullptr : findActor(owner, mTargetRuntimeId);
    EntityDataEntry entry;
    entry.mId = ActorFlags::TARGET_DATA_ID;
    entry.mFormat = EntityDataFormat::Long;
    entry.mLongValue = target == nullptr ? 0 : target->getUniqueId();
    EntityDataMap metadata;
    metadata.mEntries.push_back(entry);
    owner.sendActorMetadata(*this, metadata);
}

void MobActor::clearTarget() {
    if (mTargetRuntimeId != 0)
        mTargetEscaped = true;
    mTargetRuntimeId = 0;
}

Actor *MobActor::getTarget(ServerNetworkHandler &owner) const {
    if (mTargetRuntimeId == 0)
        return nullptr;

    Actor *target = findActor(owner, mTargetRuntimeId);
    if (owner.getProperties().getDifficulty() == Difficulty::Peaceful
        && dynamic_cast<const ServerPlayer *>(target) != nullptr)
        return nullptr;

    return target != nullptr && canTarget(*target) ? target : nullptr;
}

bool MobActor::canTarget(const Actor &actor) const {
    if (&actor == this || !actor.sharesLevelWith(*this) || !actor.isAlive() || actor.isDead()
        || actor.getFlags().get(ActorFlag::PlayingDead))
        return false;

    const ServerPlayer *player = dynamic_cast<const ServerPlayer *>(&actor);
    if (player == nullptr)
        return true;

    const int32_t gameType = player->getGameType();
    return player->isSpawned() && gameType != (int32_t) GameType::Creative && gameType != (int32_t) GameType::Spectator;
}

Actor *MobActor::findActor(ServerNetworkHandler &owner, uint64_t runtimeId) {
    if (ServerPlayer *player = findPlayer(owner, runtimeId))
        return player;
    return owner.getActorByRuntimeId(runtimeId);
}

float MobActor::boxDistanceTo(const Actor &other) const {
    return ActorPushSystem::boundingBoxOf(*this).distanceTo(ActorPushSystem::boundingBoxOf(other));
}

void MobActor::detonate(ServerNetworkHandler &owner, Explosion &explosion, bool breaksBlocks) {
    (void) owner;
    if (breaksBlocks)
        explosion.explode();
    else
        explosion.explodeWithoutBlocks();
}

float MobActor::distanceSquaredTo(const Actor &other) const {
    const Vector3f position = getPosition();
    const Vector3f otherPosition = other.getPosition();
    const float dx = position.x - otherPosition.x;
    const float dy = position.y - otherPosition.y;
    const float dz = position.z - otherPosition.z;
    return dx * dx + dy * dy + dz * dz;
}

ServerPlayer *MobActor::findPlayer(ServerNetworkHandler &owner, uint64_t runtimeId) {
    return owner.getPlayerByRuntimeId(runtimeId);
}

void MobActor::_tickGoalSelector(ServerNetworkHandler &owner) {
    if (mGoalSelector != nullptr)
        mGoalSelector->tick(owner, *this);
}

void MobActor::tickControls(ServerNetworkHandler &owner) {
    getMoveControl().tick(owner, *this, getJumpControl());
    getJumpControl().tick(owner, *this);
    getLookControl().tick(*this);
    _tickBodyControl();
}

void MobActor::_tickBodyControl() {
    if (_getDefinitionPhysics().mYawFollowsHead) {
        const Vector3f look = getRotation();
        const float body = getBodyRotation();
        setRotation(Vector3f(look.x, look.z, look.z));
        setBodyRotation(body);
    }
    if (hasBodyControl())
        mBodyControl->mBodyControl.tick(*this);

    // the game brings every mob's angles back to [-180, 180) here
    const Vector3f rotation = getRotation();
    const float body = VectorMath::wrapDegrees(getBodyRotation());
    float yaw = VectorMath::wrapDegrees(rotation.y);
    // kept on the nearest axis; the game does it at the start of its next tick
    if (getFlags().get(ActorFlag::RotationAxisAligned))
        yaw = std::copysign(std::floor((std::fabs(yaw) + 45.0f) / 90.0f) * 90.0f, yaw);
    setRotation(Vector3f(VectorMath::wrapDegrees(rotation.x), yaw, VectorMath::wrapDegrees(rotation.z)));
    setBodyRotation(body);
}

float MobActor::resolveMaxHealth(Difficulty difficulty) const {
    (void) difficulty;
    return getDefaultMaxHealth();
}

void MobActor::applyDefaults(Difficulty difficulty) {
    const float health = resolveMaxHealth(difficulty);
    setMaxHealth(health);
    setHealth(health);
}

const LootTable *MobActor::getLootTable() const {
    return LootTableRegistry::getInstance().getForEntity(getTypeId());
}

int MobActor::randomRange(int minimum, int maximum) {
    if (minimum >= maximum)
        return minimum;

    std::uniform_int_distribution<int> distribution(minimum, maximum);
    return distribution(experienceRandom());
}

void MobActor::kill(ServerNetworkHandler &owner, ServerPlayer *source, int32_t lootingLevel) {
    if (isDead())
        return;

    // its body walks and jumps no more
    clearLocalMoveVelocity();
    setJumping(false);

    // only the transformation the fatal hit's damage sensor added (villager_v2 become_zombie) carries on:
    // the game keeps ticking transformations of a dying actor until it is flagged removed;
    // one from another source dies with it
    const std::string transformation = transformationTarget(getComponent(ComponentId::Transformation));
    mConvertsOnDeath = !transformation.empty() && transformation == mHitTransformation;
    mHitTransformation.clear();

    mDweller.onDeath(*this, source);

    MobActor *killer = mLastHurtBy == 0 ? nullptr : dynamic_cast<MobActor *>(findActor(owner, mLastHurtBy));
    if (killer != nullptr)
        killer->onKilledActor(owner, *this);

    const ActorDamageSource *fatal = getFatalSource();
    if (fatal != nullptr && WitherActor::isWitherDamage(owner, *fatal))
        WitherActor::leaveWitherRose(owner, *this);

    // heard before anything drops: a sculk catalyst near takes the experience
    owner.getLevelFor(*this).postGameEvent(GameEvents::ENTITY_DIE, getPosition(), this);

    if (dropsRewardsOnDeath()) {
        // listeners of the death see the loot first: it is gathered here and drops after their event
        if (owner.getEventBus().before().mActorDeath.hasSubscribers()) {
            ServerNetworkHandler::DropCapture capture;
            ServerNetworkHandler::DropCapture *previous = owner.setDropCapture(&capture);
            dropDeathRewards(owner, source, lootingLevel);
            owner.setDropCapture(previous);
            holdDeathDrops(std::move(capture.mItems), capture.mExperience);
        } else {
            dropDeathRewards(owner, source, lootingLevel);
        }
    }

    ServerActor::kill(owner, source, lootingLevel);
}

int32_t MobActor::takeDeathExperience(ServerNetworkHandler &owner) {
    if (mDeathExperienceTaken || !dropsRewardsOnDeath()
        || !owner.getWorldFor(*this).getOverworld().getGameRules().getBool("domobloot"))
        return 0;
    mDeathExperienceTaken = true;
    const int reward = _experienceReward("on_death", nullptr, true);
    return reward >= 0 ? reward : getExperienceDrop();
}

void MobActor::dropDeathRewards(ServerNetworkHandler &owner, ServerPlayer *killer, int32_t lootingLevel) {
    if (!owner.getWorldFor(*this).getOverworld().getGameRules().getBool("domobloot"))
        return;

    Level &level = owner.getLevelFor(*this);
    const int experience = _deathExperience(killer);
    dropLoot(owner, level, killer, lootingLevel);
    getEquipment().dropOnDeath(owner, level, *this, killer != nullptr, lootingLevel);
    mLeash.detach(owner, *this, true);

    if (experience > 0 && !mDeathExperienceTaken)
        owner.spawnExperienceOrbs(level, getPosition(), experience);
}

int MobActor::_experienceReward(const char *key, const ServerPlayer *player, bool lastHitByPlayer) const {
    const json::Value *reward = getComponent(EXPERIENCE_REWARD_COMPONENT);
    const json::Value *formula = reward == nullptr ? nullptr : reward->get(key);
    if (formula == nullptr)
        return -1;

    if (!formula->isString())
        return std::max(0, (int) std::lround(formula->number(0.0)));

    MolangContext context;
    context.mLastHitByPlayer = player != nullptr || lastHitByPlayer;
    context.mPlayerLevel = player == nullptr ? 0 : player->getExperience().getXpLevel();
    return std::max(0, (int) std::lround(Molang::evaluate(formula->mString, *this, context).mNumber));
}

int MobActor::_deathExperience(const ServerPlayer *killer) const {
    const int reward = _experienceReward("on_death", killer);
    if (reward >= 0)
        return reward;
    return killer == nullptr ? 0 : getExperienceDrop();
}

int MobActor::getBreedingExperience() const {
    return _experienceReward("on_bred", nullptr);
}

void MobActor::dropLoot(ServerNetworkHandler &owner, Level &level, const ServerPlayer *killer,
                        int32_t lootingLevel) const {
    const LootTable *table = getLootTable();
    if (table == nullptr)
        return;

    LootContext context(lootRandom());
    context.mLootingLevel = lootingLevel;
    context.mDifficulty = (int32_t) owner.getProperties().getDifficulty();
    context.mRegionalDifficulty = level.getRegionalDifficulty(context.mDifficulty);
    context.mKilledByPlayer = killer != nullptr;
    context.mOnFire = isOnFire();
    context.mIsBaby = getComponent("minecraft:is_baby") != nullptr;
    context.mEntity = this;
    if (isRiding()) {
        if (const Actor *vehicle = RideSystem::resolve(owner, getVehicleId())) {
            const std::string type = vehicle->getIdentifier();
            context.mVehicleType = type.find(':') == std::string::npos ? "minecraft:" + type : type;
        }
    }
    if (killer != nullptr)
        context.mKillerIdentifier = killer->getIdentifier();

    // the game reads both off the fatal source: its owning entity, then the one that struck (itself for a blow)
    if (const ActorDamageSource *fatal = getFatalSource()) {
        if (fatal->mAttacker != nullptr)
            context.mKillerIdentifier = fatal->mAttacker->getIdentifier();
        const Actor *damaging = fatal->mDamager != nullptr ? fatal->mDamager : fatal->mAttacker;
        if (damaging != nullptr)
            context.mDamagingIdentifier = damaging->getIdentifier();
    }

    const Vector3f position = getPosition();
    for (const LootDrop &drop: table->roll(context)) {
        const ItemStack stack = LootItems::toItemStack(owner, drop);
        if (!stack.isAir())
            owner.dropItem(level, position, stack, ItemActorHandler::randomDropMotion(),
                           ItemActorHandler::DROP_PICKUP_DELAY);
    }
}

bool MobActor::isPersistent() const {
    return ServerActor::isPersistent() || _component(ComponentId::Persistent) != nullptr;
}
