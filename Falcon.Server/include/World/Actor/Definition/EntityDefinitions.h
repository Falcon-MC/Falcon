#pragma once

#include "World/Actor/ActorPropertySchema.h"
#include "World/Actor/AI/Goal/BehaviorItems.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Movement/BandwidthOptimization.h"
#include "World/Level/Block/BlockPlacementFilter.h"
#include "Core/Json/Json.h"
#include "Core/Math/Vector3f.h"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

struct BehaviorPack;
enum class MobEffectId : int32_t;
struct PushableByEntityPresets;

class EntityDefinitions {
public:
    enum class ComponentId : uint32_t {
        TypeFamily, Inventory, Strength, Movement, JumpStrength, FollowRange, IsChested, CollisionBox,
        Transformation, InstantDespawn, SpellEffects, Timer, BreakBlocks, DamageOverTime, Scheduler, AttackCooldown,
        Breathable, IsShaking, BurnsInDaylight, CanStandOnPowderSnow, Equippable, PushableByEntity, PushThrough,
        EntitySensor, EnvironmentSensor, HurtOnCondition, TargetNearbySensor,
        MovementBasic, MovementAmphibious, MovementFly, MovementGeneric, MovementHover, MovementJump, MovementSkip,
        MovementSway, MovementGlide, MovementDolphin, StaticJump,
        NavigationGeneric, NavigationWalk, NavigationSwim, NavigationClimb,
        Ageable, Breedable, IsBaby, LookedAt, Variant, MarkVariant, SkinId, SpawnEntity,
        Rideable, EffectAura, Teleport, Heartbeat, AmbientSoundInterval, BandwidthOptimization,
        ItemControllable, InputGroundControlled, FreeCameraControlled, UnderwaterMovement,
        FlyingSpeed, ControlledByPlayer, CanPowerJump, DashAction, OnEquipmentChanged, Trail, Scale, ScaleByAge,
        Despawn, Angry, Home, Persistent, AngerLevel, DryingOutTimer, InsideBlockNotifier, Count
    };

    struct NumericValue {
        std::optional<float> mValue;
        std::optional<float> mMinimum;
        std::optional<float> mMaximum;
        bool mRange = false;
    };

    struct Inventory {
        float mSize = 5.0f;
        float mSlotsPerStrength = 0.0f;
        bool mMount = false;
    };

    struct Equippable {
        struct Slot {
            bool mBody;
            std::optional<BehaviorItems> mAccepted;
            const json::Value *mOnEquip;
            const json::Value *mOnUnequip;
        };

        std::vector<Slot> mSlots;
    };

    struct Ageable {
        float mDurationTicks;
        const json::Value *mGrowUp;
        std::shared_ptr<const BehaviorItems> mFeedItems;
    };

    struct Breedable {
        struct Mate {
            std::optional<std::string> mBabyType;
            const json::Value *mTrigger;
        };

        // so many of these blocks within the radius, or the pair refuses to breed
        struct Environment {
            std::vector<BlockPlacementFilter::Match> mBlocks;
            int32_t mCount = 0;
            float mRadius = 0.0f;
        };

        const Mate *findMate(std::string_view identifier) const {
            const auto found = mMates.find(identifier);
            return found == mMates.end() ? nullptr : &found->second;
        }

        BehaviorItems mBreedItems{nullptr};
        std::map<std::string, Mate, std::less<>> mMates;
        bool mHasMateRules = false;
        bool mRequireTame = false;
        bool mRequireFullHealth = false;
        bool mAllowSitting = false;
        bool mCausesPregnancy = false;
        int32_t mCooldownTicks = 1200;
        float mExtraBabyChance = 0.0f;
        std::vector<Environment> mEnvironments;
        std::shared_ptr<const EntityFilter::Group> mLoveFilter;
    };

    struct EquipmentChangedSlot {
        int32_t mSlot;
        const json::Value *mOnEquip;
        const json::Value *mOnUnequip;
    };

    using OnEquipmentChanged = std::vector<EquipmentChangedSlot>;

    struct Strength {
        float mValue = 0.0f;
        float mMaximum = 5.0f;
    };

    struct CollisionBox {
        std::optional<float> mWidth;
        std::optional<float> mHeight;
    };

    struct DamageOverTime {
        float mSecondsBetweenHurt = 0.0f;
        float mDamagePerHurt = 1.0f;
    };

    struct Breathable {
        int32_t mTotalSupplyTicks = 300;
        bool mBreathesAir = true;
        bool mBreathesWater = false;
        bool mBreathesLava = true;
    };

    struct Timer {
        struct Choice {
            int64_t mEndWeight;
            float mSeconds;
        };

        std::vector<Choice> mChoices;
        float mMinimumSeconds = 0.0f;
        float mMaximumSeconds = 0.0f;
        const json::Value *mTrigger = nullptr;
        bool mLooping = true;
    };

    struct AttackCooldown {
        float mMinimumSeconds = 0.0f;
        float mMaximumSeconds = 0.0f;
        const json::Value *mTrigger = nullptr;
    };

    struct ScheduledEvent {
        const json::Value *mTrigger;
        std::shared_ptr<const EntityFilter::Group> mFilter;
    };

    using Scheduler = std::vector<ScheduledEvent>;

    struct EntitySensor {
        struct Subsensor {
            float mHorizontalRange;
            float mVerticalRange;
            float mYOffset;
            int32_t mMinimumCount;
            int32_t mMaximumCount;
            float mCooldown;
            std::optional<std::string> mEvent;
            std::shared_ptr<const EntityFilter::Group> mFilter;
            // one actor in range that fails the filter stops the subsensor
            bool mRequireAll;
        };

        std::vector<Subsensor> mSubsensors;
        bool mPlayersOnly = false;
        bool mRelativeRange = true;
        // the format without subsensors never fires for nobody
        bool mFiresForNobody = true;
    };

    struct EnvironmentSensor {
        std::vector<ScheduledEvent> mTriggers;
    };

    struct DamageCondition {
        float mDamage;
        const char *mDeathMessageKey;
        std::shared_ptr<const EntityFilter::Group> mFilter;
    };

    using HurtOnCondition = std::vector<DamageCondition>;

    struct TargetNearbySensor {
        const json::Value *mOnInsideRange;
        const json::Value *mOnOutsideRange;
        const json::Value *mOnVisionLostInsideRange;
        float mInsideRangeSquared;
        float mOutsideRangeSquared;
        bool mMustSee;
    };

    struct PushThrough {
        float mValue = 0.0f;
    };

    struct VariantValue {
        std::optional<int32_t> mFilterValue;
        int32_t mDataValue = 0;
    };

    struct MovementControl {
        // a definition with several keeps the first in this order
        enum class Kind : uint8_t { Basic, Generic, Sway, Skip, Jump, Glide, Fly, Hover, Amphibious, Dolphin };

        Kind mKind = Kind::Basic;
        // degrees per tick
        float mMaxTurn = 30.0f;
        // jump: seconds between two hops
        float mMinimumJumpDelay = 0.0f;
        float mMaximumJumpDelay = 0.0f;
        // glide
        float mStartSpeed = 0.1f;
        float mTurningSpeed = 0.2f;
        // sway
        float mSwayAmplitude = 0.05f;
        float mSwayFrequency = 0.5f;

        bool operator==(const MovementControl &) const = default;
    };

    struct StaticJump {
        float mPower = 0.42f;
    };

    struct NavigationCapabilities {
        bool mCanWalk = true;
        bool mCanSwim = false;
    };

    struct LookedAt {
        struct Point {
            float mHeightRatio;
            float mOffset;
        };

        // the last one stops looking for as long as the mob has a target
        enum class SetTarget { Never, IfNone, OnceAndStop };

        std::vector<Point> mLocations;
        std::shared_ptr<const EntityFilter::Group> mFilter;
        const json::Value *mLookedAtEvent = nullptr;
        const json::Value *mNotLookedAtEvent = nullptr;
        float mRadius = 0.0f;
        float mRadiusSquared = 0.0f;
        float mTolerance = 0.0f;
        float mMinimumCooldown = 0.0f;
        float mMaximumCooldown = 0.0f;
        int32_t mMinimumTicks = 0;
        bool mScaleByDistance = true;
        bool mPlayersOnly = false;
        SetTarget mSetTarget = SetTarget::OnceAndStop;
    };

    struct SpawnEntity {
        struct Entry {
            std::string mEntity;
            std::string mItem;
            std::string mSpawnEvent;
            std::string mSound;
            const json::Value *mItemEvent = nullptr;
            std::shared_ptr<const EntityFilter::Group> mFilter;
            int32_t mMinimumWait = 0;
            int32_t mMaximumWait = 0;
            int32_t mCount = 1;
            bool mSingleUse = false;
            // spawn_method born: the mob gets on what it spawned when it can ride it
            bool mBorn = true;
            bool mLeashed = false;
        };

        std::vector<Entry> mEntries;
    };

    struct Rideable {
        struct Seat {
            std::optional<Vector3f> mPosition;
            int32_t mMinimumRiders = 0;
            std::optional<int32_t> mMaximumRiders;
            // how far its rider turns away from the seat, in degrees; without it, as far as it likes
            std::optional<float> mRotationLimit;
            // where the seat faces from the front of the vehicle: a number, or a molang expression on the rider
            std::optional<float> mRotation;
            std::string mRotationExpression;
            std::optional<float> mCameraRadius;
            std::optional<float> mCameraSmoothing;
        };

        // the one at this place among those for that many riders, null without any
        const Seat *seatFor(size_t index, size_t riderCount) const;

        std::vector<Seat> mSeats;
        size_t mSeatCount = 1;
        std::optional<std::string> mOnRiderEnter;
        std::optional<std::string> mOnRiderExit;
        bool mSingleSeat = false;
        bool mDismountOnTop = false;
    };

    struct EffectAura {
        std::optional<MobEffectId> mEffect;
        std::shared_ptr<const EntityFilter::Group> mFilter;
        float mRange = 0.2f;
        int64_t mCooldown = 0;
        int32_t mDuration = 200;
        bool mAmbient = false;
    };

    struct Teleport {
        Vector3f mRandomCube{32.0f, 16.0f, 32.0f};
        std::shared_ptr<const EntityFilter::Group> mProjectileFilter;
        float mTargetDistanceSquared = 256.0f;
        float mTargetChance = 1.0f;
        float mLightChance = 0.01f;
        float mDarkChance = 0.01f;
        int32_t mMinimumTicks = 0;
        int32_t mMaximumTicks = 400;
        // toward a target: a random distance back along the line, then a random offset each way on each axis
        float mTargetMinimumDistance = 16.0f;
        float mTargetMaximumDistance = 16.0f;
        Vector3f mTargetOffset{4.0f, 8.0f, 4.0f};
        // a LevelSoundEvent played at both ends, 118 the teleport one; UNDEFINED for none
        int32_t mSound = 118;
        bool mRandomTeleports = true;
        bool mDodgeProjectiles = false;
        bool mIntoLiquid = false;
    };

    // minecraft:trail; a definition before format 1.26.70 names the filter spawn_filter and the offset spawn_offset
    struct Trail {
        enum class Shape : uint8_t { Corners, Square, Circle };
        enum class Checks : uint8_t { None, Block, Standard };

        struct Condition {
            int32_t mYOffset = 0;
            // any of them matches
            std::vector<BlockPlacementFilter::Match> mBlocks;
        };

        std::string mBlock = "minecraft:air";
        std::shared_ptr<const EntityFilter::Group> mFilter;
        // x to the right, y up, z forward of the way the entity faces
        Vector3f mOffset;
        // every one holds
        std::vector<Condition> mConditions;
        int32_t mExtent = 0;
        Shape mShape = Shape::Corners;
        Checks mChecks = Checks::Block;
        bool mOnlyOnBlockChange = false;
    };

    struct Heartbeat {
        std::string mIntervalExpression;
    };

    struct AmbientSoundInterval {
        struct Event {
            std::string mCondition;
            std::string mName;
        };

        std::vector<Event> mEvents;
        std::string mName = "ambient";
        float mSeconds = 8.0f;
        float mRange = 16.0f;
        int32_t mIntervalTicks = 160;
    };

    struct Despawn {
        // decides alone when there is one
        std::shared_ptr<const EntityFilter::Group> mFilter;
        int32_t mInactivityTicks = 600;
        int32_t mRandomChance = 800;
        float mMinimumDistance = 32.0f;
        float mMaximumDistance = 128.0f;
        bool mFromInactivity = true;
        bool mFromChance = true;
        bool mFromSimulationEdge = true;
        bool mFromDistance = false;
        // the actors it holds on a lead leave with it
        bool mRemovesChildren = false;
    };

    struct Angry {
        // both in seconds, a negative duration has no end
        int32_t mDuration = 25;
        int32_t mDurationDelta = 0;
        int32_t mBroadcastRange = 20;
        bool mBroadcasts = false;
        bool mBroadcastsOnAttack = false;
        bool mBroadcastsWhenAttacked = false;
        bool mBroadcastsWhenDying = true;
        // families; empty for the mob's own type
        std::vector<std::string> mBroadcastTargets;
        // asked of the target
        std::shared_ptr<const EntityFilter::Group> mFilter;
        // asked of each mob called, the angry one as its other
        std::shared_ptr<const EntityFilter::Group> mBroadcastFilter;
        const json::Value *mCalmEvent = nullptr;
        std::string mSound;
        float mMinimumSoundSeconds = 0.0f;
        float mMaximumSoundSeconds = 0.0f;
    };

    struct Home {
        // home_block_list: without one of them there the home is lost
        std::vector<std::string> mBlocks;
    };

    struct DryingOutTimer {
        int32_t mTotalTicks = 0;
        // what a splash of water gives back
        int32_t mRefillTicks = 0;
        const json::Value *mDriedOutEvent = nullptr;
        const json::Value *mRecoverEvent = nullptr;
        const json::Value *mStoppedEvent = nullptr;
    };

    struct InsideBlockNotifier {
        struct Entry {
            BlockPlacementFilter::Match mBlock;
            const json::Value *mEnteredEvent;
            const json::Value *mExitedEvent;
        };

        std::vector<Entry> mEntries;
    };

    struct BandwidthSettings {
        struct Rule {
            BandwidthOptimization::Values mValues;
            std::shared_ptr<const EntityFilter::Group> mFilter;
        };

        BandwidthOptimization::Values mDefaults;
        std::vector<Rule> mRules;
    };

    struct ItemControllable {
        BehaviorItems mControlItems;
    };

    struct FreeCameraControl {
        float mStrafeModifier = 0.4f;
        float mBackwardsModifier = 0.5f;
    };

    struct ControlledByPlayer {
        float mMountSpeedMultiplier = 1.0f;
        // of the way to the rider's yaw, turned in one tick, and the most of it in degrees
        float mFractionalRotation = 0.5f;
        float mFractionalRotationLimit = 5.0f;
    };

    struct DashAction {
        enum class Direction { Entity, Passenger, PassengerYawOnly };

        float mHorizontalMomentum = 1.0f;
        float mVerticalMomentum = 0.1f;
        float mCooldownSeconds = 1.0f;
        Direction mDirection = Direction::Entity;
        bool mCanDashUnderwater = false;
    };

    struct Component {
        uint32_t mId;
        const json::Value *mJson;
        std::variant<std::monostate, std::vector<std::string>, NumericValue, Inventory, Strength, CollisionBox,
                     Equippable, DamageOverTime, Breathable, std::shared_ptr<const Timer>, Scheduler, AttackCooldown,
                     EntitySensor, EnvironmentSensor, HurtOnCondition, TargetNearbySensor, PushThrough,
                     MovementControl, StaticJump, NavigationCapabilities, Ageable,
                     std::shared_ptr<const Breedable>, std::shared_ptr<const LookedAt>,
                     std::shared_ptr<const PushableByEntityPresets>, VariantValue, SpawnEntity,
                     std::shared_ptr<const Rideable>, EffectAura, Teleport, Heartbeat, AmbientSoundInterval,
                     BandwidthSettings, ItemControllable, FreeCameraControl, ControlledByPlayer, DashAction,
                     OnEquipmentChanged, std::shared_ptr<const Trail>, Despawn, std::shared_ptr<const Angry>,
                     Home, DryingOutTimer, InsideBlockNotifier> mFields;
    };

    using ComponentGroup = std::vector<Component>;

    struct CompiledDefinition {
        ComponentGroup mBase;
        std::map<std::string, ComponentGroup, std::less<>> mGroups;
        size_t mComponentSlots = 0;
        std::optional<size_t> mBaseBandwidthIndex;
    };

    static const CompiledDefinition *findCompiled(const json::Value *definition);

    // a component given to one actor alone, over its definition; "null" as its text hides the definition's own
    struct OwnComponent {
        std::string mName;
        std::string mText;
        // as a component group holds it: {name: value}, empty for one that hides
        std::unique_ptr<json::Value> mGroup;
        // the json of a component that hides is null
        ComponentGroup mCompiled;
    };

    static constexpr size_t MAX_OWN_COMPONENT_TEXT = 32 * 1024;

    // one per name and text, kept until the server stops as the definitions are: goals and components hold pointers
    // into its json. nullptr for a name without a namespace, a text too long or neither a json object nor null, or
    // once all of them together take too much memory; one read from a save is never refused for that
    static const OwnComponent *internOwn(const std::string &name, const std::string &text, bool saved = false);

    static std::shared_ptr<const Rideable> compileRideable(const json::Value &data);

    static void initialize();

    static void loadPacks(const std::vector<BehaviorPack> &packs);

    // the components of an entity a plugin registers, as the entity file of a pack would give them: kept through
    // loadPacks, whose definition of the same identifier comes first
    static void addPluginDefinition(const std::string &identifier, std::unique_ptr<json::Value> components);

    // to be followed by loadPacks, which drops what was compiled from them
    static void clearPluginDefinitions();

    static const json::Value *find(const std::string &identifier);

    // major, minor and patch of an entity file's format_version
    using FormatVersion = std::array<int32_t, 3>;

    // a missing or unreadable format_version reads 0.0.0, older than any
    static FormatVersion parseFormatVersion(const json::Value *formatVersion);

    // written for a format older than version: a behavior pack definition by its file; the embedded ones are current
    static bool predatesFormat(const json::Value *definition, const FormatVersion &version);

    static constexpr uint32_t NO_COMPONENT = UINT32_MAX;

    // a number per component name of the definitions, given when they load and kept for the process; NO_COMPONENT
    // for a name no definition has
    static uint32_t findComponentId(std::string_view name);

    static const std::string &getComponentName(uint32_t id);

    static const std::vector<ActorPropertyDescription> *findProperties(const std::string &identifier);

    static const std::map<std::string, std::vector<ActorPropertyDescription>> &getAllProperties();

private:
    static std::unique_ptr<json::Value> &_root();

    static std::map<std::string, std::vector<ActorPropertyDescription>> &_properties();
};
