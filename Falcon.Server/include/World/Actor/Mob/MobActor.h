#pragma once

#include "World/Actor/Component/AABBRelativeSizeUpdateComponent.h"
#include "World/Actor/Component/ActorDataBoundingBoxComponent.h"
#include "World/Actor/Component/ActorEquipmentComponent.h"
#include "World/Actor/Component/AttackCooldownComponent.h"
#include "World/Actor/Component/BodyControlComponent.h"
#include "World/Actor/Component/BreathableComponent.h"
#include "World/Actor/Component/DamageOverTimeComponent.h"
#include "World/Actor/Component/JumpControlComponent.h"
#include "World/Actor/Component/LocalMoveVelocityComponent.h"
#include "World/Actor/Component/LookControlComponent.h"
#include "World/Actor/Component/MobJumpComponent.h"
#include "World/Actor/Component/MoveControlComponent.h"
#include "World/Actor/Component/MovementSpeedComponent.h"
#include "World/Actor/Component/NavigationComponent.h"
#include "World/Actor/Component/NoActionTimeComponent.h"
#include "World/Actor/Component/OffsetsComponent.h"
#include "World/Actor/Component/SchedulerComponent.h"
#include "World/Actor/Component/TeleportComponent.h"
#include "World/Actor/Component/TimerComponent.h"
#include "World/Actor/Definition/EntityDefinitions.h"

#include "World/Actor/ActorDamageSource.h"

#include "World/Actor/AI/Goal/GoalSelector.h"
#include "World/Actor/ActorCategory.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/ActorSize.h"
#include "World/Actor/Mob/Component/MobAddRider.h"
#include "World/Actor/Mob/Component/MobAdmiration.h"
#include "World/Actor/Mob/Component/MobDefinitionComponent.h"
#include "World/Actor/Component/EntitySensorComponent.h"
#include "World/Actor/Component/LookedAtComponent.h"
#include "World/Actor/Component/AgeableComponent.h"
#include "World/Actor/Component/BreedableComponent.h"
#include "World/Actor/Component/GrowsCropComponent.h"
#include "World/Actor/Component/HomeComponent.h"
#include "World/Actor/Component/InteractComponent.h"
#include "World/Actor/Component/MountTamingComponent.h"
#include "World/Actor/Component/SitComponent.h"
#include "World/Actor/Mob/Component/MobEquipmentChanged.h"
#include "World/Actor/Mob/Component/MobExplode.h"
#include "World/Actor/ActorLeash.h"
#include "World/Actor/Mob/Component/MobAnger.h"
#include "World/Actor/Mob/Component/MobAngerLevel.h"
#include "World/Actor/Mob/Component/MobEffectAura.h"
#include "World/Actor/Mob/Component/MobTeleport.h"
#include "World/Actor/Mob/Component/MobTrail.h"
#include "World/Actor/Mob/Component/MobDweller.h"
#include "World/Actor/Mob/Component/MobEconomy.h"
#include "World/Actor/Mob/MobEquipment.h"
#include "World/Actor/Movement/PushableByEntity.h"
#include "World/Actor/Movement/RideControlState.h"
#include "World/Actor/Movement/RideControlSystem.h"
#include "World/Actor/ServerActor.h"
#include "World/Inventory/Container.h"
#include "World/Level/Block/BlockState.h"
#include "Core/Json/Json.h"
#include "Core/Math/Vector3i.h"
#include "Server/PropertiesSettings.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class Explosion;
class Level;
class LootTable;
class MobEntitySpawner;
class ServerNetworkHandler;
class ServerPlayer;
struct LiquidInfo;

// how a water animal throws itself about on land
struct MobFlop {
    float mVertical = 0.5f;
    float mHorizontal = 0.2f;
    // declared without gravity, the fish still fall wherever no water covers them
    bool mFallsUncovered = true;
};

class MobActor : public ServerActor {
public:
    // the share of the ageable duration one feed item takes off when its growth is left out: a feed_items entry
    // starts at 0.1
    static constexpr float DEFAULT_FEED_GROWTH = 0.1f;

    bool canFreeze() const override {
        return true;
    }

    // generated mobs only: the event their first tick fires, like villager_v2's minecraft:spawn_from_village
    static constexpr const char *TAG_SPAWN_EVENT = "SpawnEvent";

    MobActor(uint64_t runtimeId, const std::string &identifier);

    bool canStandOnPowderSnow() const override;

    float getArmorKnockbackResistance() const override;

    int getArmorFireProtection() const override;

    virtual ActorCategory getCategory() const = 0;

    virtual bool preventsSleep() const {
        return false;
    }

    // a monster in a bright place counts as left alone three times faster
    virtual bool idlesFasterInLight() const {
        return getCategory() == ActorCategory::Hostile;
    }

    // a zombie villager: its cure lowers the prices of the villager it becomes and of the villagers around
    virtual bool curesIntoTrader() const {
        return false;
    }

    // a villager reached by a nearby cure
    virtual bool isNearbyCureTarget() const {
        return false;
    }

    ActorSize getSize() const override = 0;

    // where the head and the breathing point of its class are in its box
    virtual AABBRelativeSizeUpdateComponent getPointShares() const {
        return {};
    }

    const OffsetsComponent &getOffsets() const {
        return *mOffsets;
    }

    // degrees per tick: how fast the head tilts when a goal gives no rate
    virtual float getMaxHeadPitch() const {
        return 40.0f;
    }

    // held still while it rears, once on the ground: neither its controls nor a push move it
    bool isImmobile() const;

    // false for a mob whose body never turns by itself
    virtual bool hasBodyControl() const {
        return true;
    }

    // minecraft:collision_box of the active groups, times their minecraft:scale
    ActorSize definitionSize(const ActorSize &fallback) const;

    // a size given to this mob alone: its definition no longer has a say in it, and clients are told
    void overrideDefinitionSize(const ActorSize &size);

    PhysicsComponent getPhysics() const override;

    // the points of the mob follow the size just stored
    void sizeChanged();

    // minecraft:physics has_gravity
    bool hasGravity() const override;

    virtual std::optional<MobFlop> getFlop() const {
        return std::nullopt;
    }

    // minecraft:mob_effect_immunity refuses the effects it lists
    bool canBeAffected(MobEffectId id) const override;

    bool canSwim() const;

    bool canWalk() const;

    virtual float getDefaultMaxHealth() const = 0;

    virtual int getExperienceDrop() const {
        return 0;
    }

    // a class with its own contact attack or rolled health keeps it over the definition component
    virtual bool hasOwnAreaAttack() const {
        return false;
    }

    // the blast of minecraft:explode once its fuse burned; the charged creeper looks at the mobs it kills
    virtual void detonate(ServerNetworkHandler &owner, Explosion &explosion, bool breaksBlocks);

    // minecraft:health of the active groups sets the health it spawns with and the maximum: off by default, the
    // classes roll their health
    virtual bool followsDefinitionHealth() const {
        return false;
    }

    virtual bool shouldRemoveInPeaceful() const {
        return getComponent("minecraft:remove_in_peaceful") != nullptr;
    }

    int getBreedingExperience() const;

    bool isExpired() const override {
        return mTransformed || mDespawned;
    }

    void despawn() {
        mDespawned = true;
    }

    virtual const LootTable *getLootTable() const;

    virtual float resolveMaxHealth(Difficulty difficulty) const;

    // what it has of its full health when it appears
    virtual float getSpawnHealth(float health) const {
        return health;
    }

    virtual void finalizeSpawn() {}

    void kill(ServerNetworkHandler &owner, ServerPlayer *source = nullptr, int32_t lootingLevel = 0) override;

    // a catalyst takes what the death would drop, worked out as if a player had made the kill
    int32_t takeDeathExperience(ServerNetworkHandler &owner) override;

    // now instead of on the first tick; at most once
    void startDefinition(ServerNetworkHandler &owner);

    void applyDefaults(Difficulty difficulty);

    // only a loaded actor runs its pending upgrades; any other cause takes the current version
    void upgradeDefinition(ServerNetworkHandler &owner, bool loaded);

    static int randomRange(int minimum, int maximum);

    static constexpr float HUMANOID_RIDING_HEIGHT = -0.5f;

    void dropLoot(ServerNetworkHandler &owner, Level &level, const ServerPlayer *killer, int32_t lootingLevel);

    void tick(ServerNetworkHandler &owner) override;

    void tickDeath(ServerNetworkHandler &owner) override;

    MoveControl &getMoveControl();

    // the game sets the movement control of a few mobs in code: their definition declares none
    virtual std::optional<EntityDefinitions::MovementControl> getBuiltInMovement() const {
        return std::nullopt;
    }

    LookControl &getLookControl();

    JumpControl &getJumpControl();

    // the travel turns it by the mob's yaw; an axis left out keeps its value
    const Vector3f &getLocalMoveVelocity() const {
        return mLocalMoveVelocity->mValue;
    }

    void setLocalMoveVelocity(std::optional<float> side, std::optional<float> up, std::optional<float> forward);

    void clearLocalMoveVelocity() {
        mLocalMoveVelocity->mValue = Vector3f(0.0f, 0.0f, 0.0f);
    }

    float getTravelSpeed() const {
        return mTravelSpeed->mSpeed;
    }

    // the game also asks the travel to go forward at that speed
    void setTravelSpeed(float speed);

    // asked by the jump control for the next travel
    bool isJumping() const;

    // the ticks its viewers draw the hop it starts over
    void startHopAnimation(int8_t ticks);

    void setJumping(bool jumping);

    MobJumpComponent &getJump() {
        return *mJump;
    }

    // spawnWithoutBehaviors stops every goal for good
    void removeBehaviors(ServerNetworkHandler &owner);

    bool hasBehaviorsRemoved() const {
        return mBehaviorsRemoved;
    }

    // the running goals stop; they may start again on the next tick
    void stopGoals(ServerNetworkHandler &owner) {
        if (mGoalSelector != nullptr)
            mGoalSelector->stopAll(owner, *this);
    }

    MobExplode &getExplode();

    PathNavigation &getNavigation();

    const PathNavigation &getNavigation() const;

    void onDamaged(ServerNetworkHandler &owner, Actor *attacker) override;

    bool dodgeProjectile(ServerNetworkHandler &owner, const ServerActor &projectile) override {
        return MobTeleport{}.dodge(owner, *this, projectile);
    }

    // one try at a spot of minecraft:teleport's random_teleport_cube; false without the component
    bool randomTeleport(ServerNetworkHandler &owner) {
        return MobTeleport{}.randomTeleport(owner, *this);
    }

    // what minecraft:damage_sensor answers a hit: hurt, not at all, no damage but the hit counts for whoever dealt
    // it, or no damage but the mob is struck and pushed
    enum class DealsDamage { Yes, No, SideEffects, EntityEffects };

    bool senseDamage(ServerNetworkHandler &owner, float &amount, const ActorDamageSource &source) override;

    bool onDamageRefused(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) override;

    float adjustDamage(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) override;

    void onDamageLanding(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) override;

    void causeFallDamage(ServerNetworkHandler &owner, float distance) override;

    void onPushedBy(ServerNetworkHandler &owner, int64_t pusherId) override;

    float absorbDamage(float amount, const ActorDamageSource &source) const override {
        return getEquipment().absorbDamage(amount, source);
    }

    void hurtArmor(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) override {
        MobEquipment::hurtArmor(owner, *this, amount, source);
    }

    bool absorbWithArmorSlot(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) override {
        return MobEquipment::absorbHit(owner, *this, amount, source);
    }

    bool ignoresMovementSlowdown(const std::string &blockName) const override;

    bool burnsInDaylight() const override;

    bool shieldFromSunlight() const override;

    // the same on every difficulty: a player takes the difficulty's share when it is hurt
    virtual float getAttackDamage() const;

    const json::Value *getDefinition() const;

    const json::Value *getComponent(const std::string &name) const;

    // found by definition component id: no std::string is built for the literal
    const json::Value *getComponent(const char *name) const;

    // minecraft:persistent in the active groups keeps the mob too
    bool isPersistent() const override;

    const std::unordered_map<std::string, const json::Value *> &getComponents() const;

    // minecraft:pushable_by_entity presets, parsed once per component change
    const PushableByEntityPresets &getPushPresets() const;

    float getPushThrough() const;

    const EntityDefinitions::Breedable *getBreedable() const;

    std::vector<std::string> getFamilies() const;

    const std::vector<std::string> &getTypeFamilies() const;

    // the game overrides the movement attribute of a few mobs
    virtual float getMovementSpeed() const;

    ActorAttributes createDefaultAttributes() const override {
        return ActorAttributes::createMobDefaults();
    }

    // added to the movement attribute while a goal holds it, as drinking a potion does: the ratio its moves keep
    float getMovementModifierScale() const;

    void setMovementModifier(float modifier) {
        mMovementModifier = modifier;
    }

    // the same, of the soul speed of its boots
    void setSoulSpeedBonus(float bonus) {
        mSoulSpeedBonus = bonus;
    }

    // how far its targets are kept: minecraft:follow_range, 16 without it; the game sets a few mobs' in code
    virtual float getFollowRange() const;

    bool hasComponentGroup(const std::string &group) const;

    void addComponentGroup(const std::string &group);

    void removeComponentGroup(const std::string &group);

    // a component for this mob alone, over its definition and saved with it, as a pack writes it; in place of the one
    // given before under that name. "null" hides the definition's own. False for what EntityDefinitions::internOwn
    // refuses
    bool giveComponent(const std::string &name, const std::string &text);

    // the definition's own component, if it has one, counts again; false when none was given
    bool takeComponentBack(const std::string &name);

    const std::vector<const EntityDefinitions::OwnComponent *> &getOwnComponents() const {
        return mDefinitionState->mOwnComponents;
    }

    void spawnPendingRiders(ServerNetworkHandler &owner) {
        mAddRider.spawnPending(owner, *this);
    }

    void fireEvent(ServerNetworkHandler &owner, const std::string &event, Actor *other = nullptr);

    // a shield stopped this mob's melee hit: minecraft:ravager_blocked either reacts (the stun) or pushes the blocker off
    void onAttackBlocked(ServerNetworkHandler &owner, Actor &blocker);

    void playDefinitionSounds(ServerNetworkHandler &owner, const json::Value &sounds);

    void setParent(uint64_t runtimeId) {
        mParentRuntimeId = runtimeId;
    }

    uint64_t getParentRuntimeId() const {
        return mParentRuntimeId;
    }

    virtual void setSpawnEvent(const std::string &event) {
        _definitionIdentifier().mInitEvent = event;
    }

    // the event a mob that already drew what it is starts with, instead of the one that draws it; empty for the others
    virtual std::string getFirstEvent() const {
        return {};
    }

    const std::string &getSpawnEvent() const {
        return _definitionIdentifier().mInitEvent;
    }

    // in the dimension the mob is in
    void setHomePosition(const Vector3f &position);

    // where it stands, for a mob that never had a home
    void settleHome();

    // false in another dimension than its home's
    bool hasHome() const;

    // only with a home
    const Vector3f &getHomePosition() const;

    void setEventBlock(const Vector3i &position) {
        mEventBlock = position;
        mHasEventBlock = true;
    }

    void clearEventBlock() {
        mHasEventBlock = false;
    }

    bool hasEventBlock() const {
        return mHasEventBlock;
    }

    const Vector3i &getEventBlock() const {
        return mEventBlock;
    }

    bool fireBlockEvent(ServerNetworkHandler &owner, const Vector3i &position, const std::string &event);

    bool hasCarriedBlock() const {
        return mHasCarriedBlock;
    }

    void setCarriedBlock(ServerNetworkHandler &owner, const BlockState &state);

    void markBorn();

    void fillSpawnMetadata(EntityDataMap &metadata) const override;

    bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player) override;

    // a mob's sleeping state lives only in its flags
    void setSleepingFlag(ServerNetworkHandler &owner, bool sleeping) {
        _setFlag(owner, ActorFlag::Sleeping, sleeping);
    }

    // the pose alone: isSitting stays the owner's order to sit
    void setSittingFlag(ServerNetworkHandler &owner, bool sitting) {
        _setFlag(owner, ActorFlag::Sitting, sitting);
    }

    // up on its hind legs
    void setRearingFlag(ServerNetworkHandler &owner, bool rearing) {
        _setFlag(owner, ActorFlag::Rearing, rearing);
    }

    void setRestingFlag(ServerNetworkHandler &owner, bool resting) {
        _setFlag(owner, ActorFlag::Resting, resting);
    }

    // a pregnant mob does not fall in love again before it laid its eggs
    void setPregnant(ServerNetworkHandler &owner, bool pregnant) {
        _setFlag(owner, ActorFlag::Pregnant, pregnant);
    }

    void setSneakingFlag(ServerNetworkHandler &owner, bool sneaking) {
        _setFlag(owner, ActorFlag::Sneaking, sneaking);
    }

    void setSprintingFlag(ServerNetworkHandler &owner, bool sprinting) {
        _setFlag(owner, ActorFlag::Sprinting, sprinting);
    }

    void setWantsToWake(ServerNetworkHandler &owner, bool wants) {
        _setFlag(owner, ActorFlag::WantsToWake, wants);
    }

    bool isInLove() const {
        return mBreedableComponent->mLoveTicks > 0;
    }

    // the unique id of the player who last fed it for love, -1 for none
    int64_t getLoveCause() const {
        return mBreedableComponent->mLoveCause;
    }

    void finishBreeding(ServerNetworkHandler &owner);

    virtual int32_t getVariant() const;

    const EntityDefinitions::VariantValue *getDefinitionVariant(EntityDefinitions::ComponentId kind) const;

    // air in ticks; a mob that never breathed yet holds its full supply
    int32_t getAirSupply() const;

    void setAirSupply(int32_t ticks);

    int32_t getMaxAirSupply() const;

    // the drowning damage hits once the air falls to this
    static constexpr int32_t MIN_AIR_SUPPLY = -20;

    // minecraft:color or minecraft:is_dyeable say whether the mob has a color: the value is the one its last color
    // group or dye gave
    bool hasColor() const;

    int32_t getColor() const;

    void setColor(ServerNetworkHandler &owner, int32_t color);

    // minecraft:offspring combine_parent_colors, once the baby's born event gave it a color of its own
    void inheritColor(ServerNetworkHandler &owner, const MobActor &firstParent, const MobActor &secondParent);

    // minecraft:breedable inherit_tamed, before the baby's definition starts: its born event tests is_tamed
    void inheritOwner(ServerNetworkHandler &owner, const MobActor &firstParent, const MobActor &secondParent);

    // by a thrown water bottle
    void onWaterSplashed(ServerNetworkHandler &owner);

    // the players whose food made the parents breed
    void inheritTrust(const MobActor &firstParent, const MobActor *secondParent);

    // minecraft:trust: the players a fox was bred by
    bool trusts(const Actor &actor) const;

    bool isTamed() const {
        return mOwnerId != NO_OWNER || !mLegacyOwnerName.empty() || mOwnerless;
    }

    int64_t getOwnerId() const {
        return mOwnerId;
    }

    bool isOwnedBy(const Actor &actor) const {
        return mOwnerId != NO_OWNER && actor.getUniqueId() == mOwnerId;
    }

    static constexpr int64_t NO_OWNER = -1;

    bool isSitting() const {
        return mSitComponent->mSitting;
    }

    // the owner's order, and the pose with it
    void setSitting(ServerNetworkHandler &owner, bool sitting);

    // its eyes under the surface, or in a bubble column
    bool isHeadInWater(Level &level) const;

    // a bell rang close by: it hides until its hide goal is done with it
    bool heardBell() const {
        return mHeardBell;
    }

    void setHeardBell(bool heard) {
        mHeardBell = heard;
    }

    bool isPanicking() const;

    void setPanicking(bool panicking);

    // the guardians: an invisible target is no harder to find
    bool canSeeInvisible() const;

    // a child running after the friend it picked: no other child picks it
    bool isChasingDuringPlay() const;

    void setChasingDuringPlay(bool chasing);

    bool isAvoidingMobs() const {
        return mAvoidingMobs;
    }

    void setAvoidingMobs(bool avoiding) {
        mAvoidingMobs = avoiding;
    }

    int32_t getInactivityTicks() const {
        return mNoActionTime->mTicks;
    }

    ServerPlayer *getOwner(ServerNetworkHandler &owner) const;

    Tag saveNbt() const override;

    void loadNbt(const Tag &data) override;

    int64_t getLastHurtTick() const {
        return mLastHurtTick;
    }

    // the death message key and cause of the last hurt, no actors kept
    const ActorDamageSource &getLastHurtSource() const {
        return mLastHurtSource;
    }

    void setLastHurtSource(const ActorDamageSource &source) {
        mLastHurtSource = ActorDamageSource();
        mLastHurtSource.mDeathMessageKey = source.mDeathMessageKey;
        mLastHurtSource.mCause = source.mCause;
    }

    uint64_t getLastHurtBy() const {
        return mLastHurtBy;
    }

    // the runtime id of the last actor this mob damaged
    uint64_t getLastHurtMob() const {
        return mLastHurtMob;
    }

    int64_t getLastHurtMobTick() const {
        return mLastHurtMobTick;
    }

    void setLastHurtMob(uint64_t runtimeId, int64_t tick) {
        mLastHurtMob = runtimeId;
        mLastHurtMobTick = tick;
    }

    // unique id of the leader minecraft:behavior.follow_target_leader follows, 0 for none
    int64_t getTargetCaptainId() const {
        return mTargetCaptainId;
    }

    void setTargetCaptainId(int64_t uniqueId) {
        mTargetCaptainId = uniqueId;
    }

    uint32_t getHurtCount() const {
        return mHurtCount;
    }

    bool setTarget(ServerNetworkHandler &owner, uint64_t runtimeId);

    void clearTarget();

    // viewers pose the mob from its target data (the skeleton's drawn bow); off where the data means something else
    virtual bool syncsTargetData() const {
        return true;
    }

    bool hasTarget() const {
        return mTargetRuntimeId != 0;
    }

    Actor *getTarget(ServerNetworkHandler &owner) const;

    bool canTarget(const Actor &actor) const;

    // minecraft:rideable with a free seat and, when checked, an accepted family
    bool acceptsRider(const MobActor &rider, bool checkFamilies = true) const;

    float distanceSquaredTo(const Actor &other) const;

    // the gap between the two collision boxes, 0 when they touch: the game's range for target sensors and swelling
    float boxDistanceTo(const Actor &other) const;

    // degrees per tick, from the active minecraft:movement.* component
    float getMaxTurn() const;

    // from minecraft:jump.static; negative without it
    virtual float getJumpPower() const;

    // no block on the eye-to-eye ray
    bool canSee(ServerNetworkHandler &owner, const Actor &other) const;

    static ServerPlayer *findPlayer(ServerNetworkHandler &owner, uint64_t runtimeId);

    static Actor *findActor(ServerNetworkHandler &owner, uint64_t runtimeId);

    void useSpawnEquipment(ServerNetworkHandler &owner, const std::string &table, float dropChance);

    MobEquipment &getEquipment() {
        return mEquipment->mEquipment;
    }

    const MobEquipment &getEquipment() const {
        return mEquipment->mEquipment;
    }

    ActorLeash &getLeash() {
        return mLeash;
    }

    const ActorLeash &getLeash() const {
        return mLeash;
    }

    ActorLeash *getActorLeash() override {
        return &mLeash;
    }

    const json::Value *getLeashableComponent() const override;

    const json::Value *getLeashableToComponent() const override;

    MobAdmiration &getAdmiration();

    const MobAdmiration &getAdmiration() const;

    MobDweller &getDweller();

    const MobDweller &getDweller() const;

    MobEconomy &getEconomy() {
        return mEconomy;
    }

    const MobEconomy &getEconomy() const {
        return mEconomy;
    }

    MobAngerLevel &getAngerLevel();

    const MobAngerLevel &getAngerLevel() const;

    // minecraft:suspect_tracking: the block something last disturbed the mob from, and the tick it did
    std::optional<Vector3i> getSuspectPosition() const;

    // 0 without a suspect
    int64_t getSuspectTick() const;

    void setSuspectPosition(const Vector3i &position, int64_t tick);

    void clearSuspectPosition();

    // 0 without minecraft:inventory
    int getInventoryCapacity() const;
    int getInventoryStrength() const;

    // a tamed mount with a horse container_type: its saddle, armor and chest slots
    Container *getEntityContainer() override;

    // the minecraft:inventory slots, the equippable body slot read from the worn body armor
    Container &getInventoryContainer();

    // All entries in the active definition, including slots outside the mount window's limit.
    size_t getEquippableSlotCount() const;

    // the items of the equippable slots, by slot number, to compare after a window change
    std::vector<ItemStack> getEquippableItems() const;

    // runs on_equip and on_unequip of the slots that were filled or emptied since before
    void onEquippableItemsChanged(ServerNetworkHandler &owner, const std::vector<ItemStack> &before, Actor *changer);

    std::vector<ItemStack> rollLoot(ServerNetworkHandler &owner, const std::string &path,
                                    const Actor *killed = nullptr);

    void onKilledActor(ServerNetworkHandler &owner, Actor &victim);

    bool isCelebrating() const;

    size_t getSeatCount() const override;

    Vector3f getSeatOffset(size_t index, size_t passengerCount) const override;

    const EntityDefinitions::Rideable::Seat *getSeat(size_t index, size_t passengerCount) const override;

    // how far over its seat it rides once grown up; a humanoid sits half a block lower, its legs down the sides
    virtual float getAdultRidingHeight() const {
        return 0.0f;
    }

    Vector3f getDismountPosition(size_t index, size_t passengerCount) const override;

    void onPassengerAdded(ServerNetworkHandler &owner, Actor &passenger) override;

    void onPassengerRemoved(ServerNetworkHandler &owner, Actor &passenger) override;

    bool isMountTaming() const;

    // the success of minecraft:tameable or minecraft:tamemount; false when untameable, tamed or cancelled
    bool tameTo(ServerNetworkHandler &owner, Actor &tamer, const char *component, bool showEffects);

    // tamed with no owner, as a script's EntityTameMountComponent.tame does
    bool tameWithoutOwner(ServerNetworkHandler &owner, const char *component, bool showEffects);

    float getJumpStrength() const;

    // camels run when their rider sprints
    virtual bool sprintsUnderRider() const {
        return false;
    }

    virtual bool canSpawnNaturally(Level &level, const Vector3i &position, int32_t biomeId, int32_t light,
                                   std::mt19937 &random) const {
        (void) level;
        (void) position;
        (void) biomeId;
        (void) light;
        (void) random;
        return true;
    }

    // a natural spawn the spawner settled on, before the mob is made: a few mobs move it, or call it off
    virtual bool placeNaturalSpawn(ServerNetworkHandler &owner, Level &level, Vector3f &position,
                                   std::mt19937 &random) const {
        (void) owner;
        (void) level;
        (void) position;
        (void) random;
        return true;
    }

    RideControlState &getRideControl() {
        return mRideControl;
    }

    const RideControlState &getRideControl() const {
        return mRideControl;
    }

protected:
    // the speeds its definition gives, into the attributes scripts and clients read: true when the clients must hear of it
    bool _syncMovementAttributes();
    void _copyComponentsTo(entt::handle destination) const override;
    void _bindComponents() noexcept override;
    void _appendDirtyData(EntityDataMap &metadata) const override;

    virtual void registerGoals(GoalSelector &goalSelector) {
        (void) goalSelector;
    }

    // false skips the goals and the navigation of the tick
    virtual bool runsGoals() const {
        return true;
    }

    // false leaves the loot and the experience to dropDeathRewards, called later by the mob
    virtual bool dropsRewardsOnDeath() const {
        return true;
    }

    // loot, equipment and experience, under domobloot; killer may be null
    void dropDeathRewards(ServerNetworkHandler &owner, ServerPlayer *killer, int32_t lootingLevel);

    void tickControls(ServerNetworkHandler &owner);

private:
    friend class BandwidthOptimization;
    friend class DoorAnnotations;
    friend class MobAmbientSounds;
    friend class MobAnger;
    friend class MobAreaAttack;
    friend class MobOffspring;
    friend class ServerNetworkHandler;
    friend class MobEffectAura;
    friend class MobTeleport;
    friend class MobTrail;
    friend class LookedAtSensor;
    friend class MobEntitySpawner;

    OffsetsComponent _offsetsIn(const ActorSize &size) const;
    void _tickGoalSelector(ServerNetworkHandler &owner);
    void _tickBodyControl();

    // the minecraft:inventory slots of the mob's equipment, as a container the UI can show
    class InventoryView : public Container {
    public:
        explicit InventoryView(MobActor &mob) : mMob(mob) {}

        int getContainerSize() const override {
            if (mMob._isMountInventory() && mMob._component(EntityDefinitions::ComponentId::IsChested) == nullptr)
                return getEquipmentSlotCount();
            return mMob.getInventoryCapacity();
        }

        int getEquipmentSlotCount() const override {
            return mMob._isMountInventory() ? mMob._equippableSlotCount() : 0;
        }

        const ItemStack &getContainerItem(int slot) const override {
            return mMob._equippableItem(slot);
        }

        void _setContainerItem(int slot, ItemStack item) override {
            mMob._setEquippableItem(slot, std::move(item));
        }

        bool canHoldInSlot(int slot, const ItemStack &item) const override {
            return slot >= 0 && slot < getContainerSize()
                   && (slot >= getEquipmentSlotCount() || item.isAir() || item.mCount == 1)
                   && mMob._acceptsInEquippableSlot(slot, item);
        }

    private:
        MobActor &mMob;
    };

    friend class MobEquipmentChanged;
    friend class RideControlSystem;
    friend class RideControlProbe;

    // read by getPhysics() every tick: resolved once per component change
    struct DefinitionPhysics {
        bool mHasGravity = true;
        bool mHasCollision = true;
        bool mSwims = false;
        bool mWalks = true;
        std::optional<EntityDefinitions::MovementControl> mMovement;
        EntityDefinitions::StaticJump mJump;
        bool mClimbsLadders = false;
        bool mClimbsWalls = false;
        bool mBlockClimber = false;
        bool mYawFollowsHead = false;
        bool mDefinitionFriction = false;
        float mBounciness = 0.0f;
        float mFrictionModifier = 1.0f;
        float mAirDragModifier = 1.0f;
        bool mUniformAirDrag = false;
        bool mHasAutoStep = false;
        float mAutoStep = PhysicsComponent::LIVING_STEP_HEIGHT;
        float mControlledAutoStep = PhysicsComponent::LIVING_STEP_HEIGHT;
        float mJumpPreventedAutoStep = PhysicsComponent::LIVING_STEP_HEIGHT;
        float mAirSpeed = PhysicsComponent::DEFAULT_MEDIUM_SPEED;
        float mUnderwaterSpeed = PhysicsComponent::DEFAULT_MEDIUM_SPEED;
        float mLavaSpeed = PhysicsComponent::DEFAULT_MEDIUM_SPEED;
        float mWaterDrag = PhysicsComponent::DEFAULT_WATER_DRAG;
        bool mFloatNavigation = false;
        BuoyancySettings mBuoyancy;
    };

    const DefinitionPhysics &_getDefinitionPhysics() const;

    void _rebuildComponents() const;

    const json::Value *_findComponent(std::string_view name) const;

    const json::Value *getComponent(EntityDefinitions::ComponentId id) const;

    const EntityDefinitions::Component *_component(EntityDefinitions::ComponentId id) const {
        const auto &state = *mDefinitionState;
        if (state.mComponentsDirty) [[unlikely]]
            _rebuildComponents();
        return state.find((uint32_t) id);
    }

    template<class Fields>
    const Fields *_fields(EntityDefinitions::ComponentId id) const {
        const auto *component = _component(id);
        return component == nullptr ? nullptr : std::get_if<Fields>(&component->mFields);
    }

    EntitySensorComponent &_entitySensor();

    void _registerGoals(ServerNetworkHandler &owner);

    void _syncBody(ServerNetworkHandler &owner);

    void _syncTarget(ServerNetworkHandler &owner);

    void _markComponentsChanged();

    // what a component does once, when an event or a plugin adds it
    void _onComponentsAdded(const json::Value &added);

    void _refreshTickSystemsMask();
    ActorSize _resolveDefinitionSize(const ActorSize &fallback) const;
    void _appendBoxData(EntityDataMap &metadata, int32_t id) const;

    void _tickLifecycle(ServerNetworkHandler &owner);

    void _tickLove(ServerNetworkHandler &owner);

    void _tickGrowth(ServerNetworkHandler &owner);

    void _syncGrowsCrop();

    void _tickGrowsCrop(ServerNetworkHandler &owner);

    void _tickSensors(ServerNetworkHandler &owner);

    void _tickEntitySensor(ServerNetworkHandler &owner);

    void _tickTargetNearbySensor(ServerNetworkHandler &owner);

    void _tickHurtOnCondition(ServerNetworkHandler &owner);

    void _tickNoActionTime(ServerNetworkHandler &owner);

    // true when minecraft:despawn took the mob away
    bool _tickDespawn(ServerNetworkHandler &owner);

    bool _shouldDespawn(ServerNetworkHandler &owner, const EntityDefinitions::Despawn &despawn);

    // empty when require_all is not met
    std::optional<int32_t> _countSensedEntities(ServerNetworkHandler &owner,
                                                const EntityDefinitions::EntitySensor &sensor,
                                                const EntityDefinitions::EntitySensor::Subsensor &subsensor);

    void _tickBreakBlocks(ServerNetworkHandler &owner);
    void _tickDamageOverTime(ServerNetworkHandler &owner);

    void _tickScheduler(ServerNetworkHandler &owner);

    void _tickAttackCooldown(ServerNetworkHandler &owner);

    int _experienceReward(const char *key, const ServerPlayer *player, bool lastHitByPlayer = false) const;

    int _deathExperience(const ServerPlayer *killer) const;

    // of the class, for a mob whose definition rewards no death; a baby gives none
    int _classExperience() const;

    // false once the mob exploded
    bool _tickExplode(ServerNetworkHandler &owner);

    void _tickAdmiration(ServerNetworkHandler &owner);

    void _tickCelebration(ServerNetworkHandler &owner);

    void _startCelebration(ServerNetworkHandler &owner, const json::Value &component);

    void _tickShaking(ServerNetworkHandler &owner);

    LiquidInfo _liquidAtHead(Level &level) const;

    void _tickBreathing(ServerNetworkHandler &owner);

    void _tickFlopping(ServerNetworkHandler &owner);

    void _updateMaxAutoStep(Level &level);

    void _tickHopAnimation();

    void _tickTransformation(ServerNetworkHandler &owner);

    // the first trigger of minecraft:damage_sensor that takes the hit
    const json::Value *_damageTrigger(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source);

    void _fireDamageTrigger(ServerNetworkHandler &owner, const json::Value &trigger, float amount,
                            const ActorDamageSource &source);

    bool _traceSight(ServerNetworkHandler &owner, const Actor &other) const;

    bool _tickInstantDespawn(ServerNetworkHandler &owner);

    void _tickHome(ServerNetworkHandler &owner);

    void _tickDryingOut(ServerNetworkHandler &owner);

    void _tickInsideBlockNotifier(ServerNetworkHandler &owner);

    std::shared_ptr<MobEntitySpawner> _findEntitySpawner() const;
    void _storeEntitySpawner(const std::shared_ptr<MobEntitySpawner> &state);

    int32_t _transformationAssist(ServerNetworkHandler &owner, const json::Value &delay);

    void _transform(ServerNetworkHandler &owner, const json::Value &transformation);

    void _passTradesTo(ServerNetworkHandler &owner, MobActor &into, bool keepLevel);

    void _fireComponentEvent(ServerNetworkHandler &owner, const char *component);

    void _setFlag(ServerNetworkHandler &owner, ActorFlag flag, bool value);

    bool _tryBucket(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held);

    bool _tryTame(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held);

    // the held item used up and eaten, with the result_item of its entry in items given back
    void _eatFromHand(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held,
                      const json::Value *items);

    bool _tryFeedBaby(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held);

    void _setGrowthPaused(ServerNetworkHandler &owner, bool paused, const json::Value &ageable);

    bool _trySpawnEggBaby(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held);

    bool _tryStartLove(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held);

    bool _tryBribe(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held);

    bool _tryTrust(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held);

    bool _tryGive(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held);

    bool _trySit(ServerNetworkHandler &owner, ServerPlayer &player);

    bool _tryDye(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held);

    bool _tryHeal(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held, bool &used);

    int32_t _mixColors(int32_t first, int32_t second);

    bool _tryInteract(ServerNetworkHandler &owner, ServerPlayer &player);

    bool _tryNameTag(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held);

    bool _tryLeash(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held);

    bool _tryBalloon(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &held);

    bool _tryTieLeads(ServerNetworkHandler &owner, ServerPlayer &player);

    bool _tryFeedMount(ServerNetworkHandler &owner, const ItemStack &held, bool &used);

    bool _tryMount(ServerNetworkHandler &owner, ServerPlayer &player);

    bool _tryTrade(ServerNetworkHandler &owner, ServerPlayer &player);

    const EntityDefinitions::Rideable *_rideable() const;

    void _tickMountTaming(ServerNetworkHandler &owner);

    int32_t &_temper(const json::Value &tamemount);

    // the riders its definition no longer has a seat for get off
    void _dropSeatlessRiders(ServerNetworkHandler &owner);

    float _rolledValue(const EntityDefinitions::NumericValue *component, float &rolled, float fallback) const;

    // by place in the definition's list: the game keeps the equippable items at the head of the inventory in
    // that order, whatever "slot" says (the llama's only slot is numbered 1 and sits first)
    const EntityDefinitions::Equippable::Slot *_equippableSlot(int32_t index) const;

    // "slot" 1 is the body armor, the one worn and shown
    bool _isBodySlot(int32_t index) const;

    // the body slot when the equippable slot is the body one, else the minecraft:inventory slot
    const ItemStack &_equippableItem(int32_t index) const;

    void _setEquippableItem(int32_t index, ItemStack item);

    bool _acceptsInEquippableSlot(int32_t index, const ItemStack &item) const;

    bool _equipFromHand(ServerNetworkHandler &owner, ServerPlayer &player, const std::string &slotName);

    void _dropEquipmentSlot(ServerNetworkHandler &owner, const std::string &slotName, float yOffset);

    void _spawnLoot(ServerNetworkHandler &owner, Level &level, const std::string &path, float yOffset);

    void _givePlayerItem(ServerNetworkHandler &owner, ServerPlayer &player, ItemStack item);

    // for the viewers and the player: its client does not know that the click did something
    static void _swingArm(ServerNetworkHandler &owner, const ServerPlayer &player);

    // held: what the player clicked with, before the interaction used it up
    void _emitInteractParticle(ServerNetworkHandler &owner, const ServerPlayer &player, const json::Value &particle,
                               const ItemStack &held);

    bool _syncMovementSpeed();

    bool _syncJumpStrength();

    bool _syncHealthComponent();

    void _appendDefinitionData(EntityDataMap &metadata) const;

    void _syncOwner(ServerNetworkHandler &owner);

    GoalSelector *mGoalSelector = nullptr;
    bool mTargetAcquired = false;
    bool mTargetEscaped = false;
    BreedableComponent *mBreedableComponent = nullptr;
    AgeableComponent *mAgeableComponent = nullptr;
    InteractComponent *mInteract = nullptr;
    // only while minecraft:grows_crop is active
    GrowsCropComponent *mGrowsCrop = nullptr;
    SitComponent *mSitComponent = nullptr;
    MountTamingComponent *mMountTamingComponent = nullptr;
    // the game sends the owner as synched actor data, with no component
    int64_t mOwnerId = NO_OWNER;
    std::string mLegacyOwnerName;
    bool mOwnerless = false;
    int64_t mSyncedOwnerId = NO_OWNER;
    std::optional<int32_t> mColor;
    // the variant of its parents, for a baby whose groups give it none
    std::optional<int32_t> mInheritedVariant;
    bool mHeardBell = false;
    bool mGoalsRegistered = false;
    bool mGoalsDirty = false;
    bool mTickSystemsDirty = true;
    uint32_t mTickSystemsMask = 0;
    bool mBehaviorsRemoved = false;
    bool mBodyDirty = true;
    ActorDataBoundingBoxComponent *mBoxData;
    OffsetsComponent *mOffsets;
    bool mDefinitionStarted = false;
    bool mBorn = false;
    int32_t mActorVersion = 0;
    // the mob a transformation replaces, until the new one's first event ran
    MobActor *mTransformedFrom = nullptr;
    bool mEquipmentInherited = false;
    bool mTransformed = false;
    bool mConvertsOnDeath = false;
    // the transformation the last hit's damage sensor added, until the end of the tick
    // the target, not a pointer: the component table is rebuilt when groups change
    std::string mHitTransformation;
    DealsDamage mSensedDamage = DealsDamage::Yes;
    bool mWaterSplashPending = false;
    struct SightCache {
        int64_t mTick = -1;
        uint64_t mTargetId = 0;
        bool mVisible = false;
    };
    mutable SightCache mSightCache;
    mutable const json::Value *mSlowdownImmunityComponent = nullptr;
    mutable std::vector<std::string> mSlowdownImmuneBlocks;
    uint64_t mParentRuntimeId = 0;
    Vector3i mEventBlock;
    bool mHasEventBlock = false;
    BlockState mCarriedBlock;
    bool mHasCarriedBlock = false;
    bool mDespawned = false;
    // the shared states below belong to the entity's components: references survive a world change
    MobDefinitionState *const mDefinitionState;
    std::vector<std::string> mGoalGroups;
    std::vector<std::string> mBodyGroups;
    std::vector<const EntityDefinitions::OwnComponent *> mGoalOwnComponents;
    std::vector<const EntityDefinitions::OwnComponent *> mBodyOwnComponents;
    bool mBodySynced = false;
    mutable std::optional<ActorSize> mDefinitionSizeFallback;
    int64_t mLastHurtTick = INT64_MIN / 2;
    // the last hit of a player or of a tamed mob, which claims a death soon after it
    int64_t mClaimTick = INT64_MIN / 2;
    bool mClaimedByPet = false;
    // who the experience of its death goes to, decided as it dies
    enum class DeathClaim : uint8_t { None, Player, Pet };
    DeathClaim mDeathClaim = DeathClaim::None;
    bool mKilledByPet = false;
    uint64_t mLastHurtBy = 0;
    uint64_t mLastHurtMob = 0;
    int64_t mLastHurtMobTick = INT64_MIN / 2;
    int64_t mTargetCaptainId = 0;
    ActorDamageSource mLastHurtSource;
    uint32_t mHurtCount = 0;
    uint64_t mTargetRuntimeId = 0;
    uint64_t mSyncedTargetRuntimeId = 0;
    NavigationComponent *mNavigation;
    MoveControlComponent *mMoveControl;
    LookControlComponent *mLookControl;
    JumpControlComponent *mJumpControl;
    BodyControlComponent *mBodyControl;
    LocalMoveVelocityComponent *mLocalMoveVelocity;
    MovementSpeedComponent *mTravelSpeed;
    MobJumpComponent *mJump;
    // the game has no component for it: it stays with the ride code
    RideControlState mRideControl;
    size_t mSeatCount = 0;
    ActorEquipmentComponent *mEquipment;
    MobEconomy mEconomy;
    bool _isMountInventory() const;
    int _equippableSlotCount() const;
    InventoryView mInventoryView{*this};
    mutable float mRolledMovementSpeed = -1.0f;
    float mMovementModifier = 0.0f;
    float mSoulSpeedBonus = 0.0f;
    mutable float mRolledJumpStrength = -1.0f;
    MobTrail mTrail;
    MobAddRider mAddRider;
    ActorLeash mLeash;
    BreathableComponent *mBreathing = nullptr;
    bool mAvoidingMobs = false;
    NoActionTimeComponent *mNoActionTime = nullptr;
    mutable DefinitionPhysics mDefinitionPhysics;
    mutable bool mDefinitionPhysicsStale = true;
    bool mDeathExperienceTaken = false;
};
