#pragma once

#include "World/Actor/Component/ActorDataDirtyFlagsComponent.h"
#include "World/Actor/Component/ActorDefinitionIdentifierComponent.h"
#include "World/Actor/Component/DynamicPropertiesComponent.h"
#include "World/Actor/Component/PropertyComponent.h"
#include "World/Actor/Actor.h"
#include "World/Actor/ActorPropertySchema.h"
#include "World/Actor/ActorSize.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Movement/PhysicsComponent.h"
#include "World/Actor/Projectile/ProjectileComponent.h"
#include "Core/Math/Vector3f.h"
#include "Core/NBT/Tag.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Types/EntityDataMap.h"
#include "Protocol/Types/ItemStack.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct CustomActorDefinition;
class ActorLeash;
class GameEventListener;
class Container;
class ServerNetworkHandler;
namespace json {
    struct Value;
}
class ServerPlayer;

class ServerActor : public Actor {
public:
    static constexpr float DEFAULT_WIDTH = 0.6f;

    static constexpr float DEFAULT_HEIGHT = 1.8f;

    ServerActor(uint64_t runtimeId, const std::string &identifier);

    ~ServerActor() override = default;

    virtual void tick(ServerNetworkHandler &owner);

    virtual ActorAttributes createDefaultAttributes() const {
        return ActorAttributes::createActorDefaults();
    }

    // its own values over the defaults every actor starts with
    virtual void initializeAttributes() {}

    // an actor steering its own flight overrides this
    virtual void tickMovement(ServerNetworkHandler &owner);

    // every tick between death and removal
    virtual void tickDeath(ServerNetworkHandler &owner) {
        (void) owner;
    }

    virtual ActorSize getSize() const {
        return nominalSizeOr({DEFAULT_WIDTH, DEFAULT_HEIGHT});
    }

    // the light the actor stands in, 0 to 1, read two thirds up its box: its feet may be inside the ground
    float getBrightness(Level &level) const;

    // a fishing hook flies past an armor stand and the ender dragon
    virtual bool isFishable() const {
        return true;
    }

    // how far the box goes past the size on one side, along each axis: the open shell of a shulker
    virtual Vector3f getBoxStretch() const {
        return Vector3f();
    }

    // the listener an entity carries for game events, as a block actor can
    virtual GameEventListener *getGameEventListener() {
        return nullptr;
    }

    // another entity's box overlapped this one's and pushed it
    virtual void onPushedBy(ServerNetworkHandler &owner, int64_t pusherId) {
        (void) owner;
        (void) pusherId;
    }

    // the collision box against blocks, on the feet; the jump of behavior.jump_around_target shrinks it
    float getCollisionScale() const {
        return mCollisionScale;
    }

    void setCollisionScale(float scale) {
        mCollisionScale = scale;
    }

    // since its last move was sent
    bool hasAutoStepped() const;

    void markAutoStepped();

    // the ground's friction is left out, as in the air: a long jump keeps its speed
    bool discardsFriction() const;

    void setDiscardsFriction(bool discards);

    virtual bool isExpired() const {
        return false;
    }

    virtual bool onHurt(ServerNetworkHandler &owner, float amount, ServerPlayer *source) {
        (void) owner;
        (void) amount;
        (void) source;
        return false;
    }

    // true when the actor got out of the way: the projectile keeps flying, nothing is hit
    virtual bool dodgeProjectile(ServerNetworkHandler &owner, const ServerActor &projectile) {
        (void) owner;
        (void) projectile;
        return false;
    }

    virtual void onDamaged(ServerNetworkHandler &owner, Actor *attacker) {
        (void) owner;
        (void) attacker;
    }

    virtual float getBaseOffset() const {
        return 0.0f;
    }

    // where the game itself puts the actor: seats, floating and the clients go by it
    Vector3f getNetworkPosition() const {
        const Vector3f &position = getPosition();
        return Vector3f(position.x, position.y + getBaseOffset(), position.z);
    }

    virtual Vector3f getSeatOffset() const {
        return Vector3f(0.0f, 0.0f, 0.0f);
    }

    virtual Vector3f getSeatOffset(size_t index, size_t passengerCount) const {
        (void) index;
        (void) passengerCount;
        return getSeatOffset();
    }

    // how many it carries at once
    virtual size_t getSeatCount() const {
        return 1;
    }

    // what the definition says of that seat, null when it has none
    virtual const EntityDefinitions::Rideable::Seat *getSeat(size_t index, size_t passengerCount) const {
        (void) index;
        (void) passengerCount;
        return nullptr;
    }

    virtual Vector3f getDismountPosition(size_t index, size_t passengerCount) const {
        const Vector3f seat = getSeatOffset(index, passengerCount);
        const Vector3f position = getNetworkPosition();
        const float yaw = getRotation().y * 0.017453292f;
        return Vector3f(position.x + seat.x * std::cos(yaw) - seat.z * std::sin(yaw), position.y + seat.y,
                        position.z + seat.x * std::sin(yaw) + seat.z * std::cos(yaw));
    }

    virtual void onPassengerAdded(ServerNetworkHandler &owner, Actor &passenger) {
        (void) owner;
        (void) passenger;
    }

    virtual void onPassengerRemoved(ServerNetworkHandler &owner, Actor &passenger) {
        (void) owner;
        (void) passenger;
    }

    virtual bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player) {
        (void) owner;
        (void) player;
        return false;
    }

    // clickPosition comes from the client: any float
    virtual bool onInteractAt(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3f &clickPosition) {
        (void) clickPosition;
        return onInteract(owner, player);
    }

    virtual void onStruckByLightning(ServerNetworkHandler &owner) {
        (void) owner;
    }

    // shown to clients by a plugin's own packets: none of Falcon's go out for it
    virtual bool isDrawnByPlugin() const {
        return false;
    }

    virtual bool isInvulnerable() const {
        return false;
    }

    // its explosion breaks blocks under water too, as Education Edition's underwater TNT does
    virtual bool explodesUnderwater() const {
        return false;
    }

    virtual void fillSpawnMetadata(EntityDataMap &metadata) const;

    virtual void sendEquipmentTo(ServerNetworkHandler &owner, const ServerPlayer &player) const {
        (void) owner;
        (void) player;
    }

    virtual void loadEquipment(const Tag &data, const PacketCodecContext &context) {
        (void) data;
        (void) context;
    }

    // the item a pick block on this actor gives; by default its spawn egg, which may not exist
    virtual std::string getPickItem() const;

    // the minecraft:inventory a player can open: chest vehicles, chested and tamed mounts
    virtual Container *getEntityContainer() {
        return nullptr;
    }

    // the inventory key of a player riding it: false when it has nothing to show, the player's own opens then
    virtual bool openToRider(ServerNetworkHandler &owner, ServerPlayer &player);

    // minecraft:leashable of the active definition; nullptr: no lead holds this actor
    virtual const json::Value *getLeashableComponent() const {
        return nullptr;
    }

    // the lead of a leashable actor
    virtual ActorLeash *getActorLeash() {
        return nullptr;
    }

    // minecraft:leashable_to: the leads a player holds can be tied to this actor
    virtual const json::Value *getLeashableToComponent() const {
        return nullptr;
    }

    virtual int32_t getDeathDuration() const {
        return 25;
    }

    virtual EntityEventType getDeathEvent() const {
        return EntityEventType::DeathAnimation;
    }

    // a negative lootingLevel reads the source's held item: right for melee, not for a projectile (captured at launch)
    bool hurt(ServerNetworkHandler &owner, float amount, Actor *attacker, int32_t lootingLevel = -1);

    bool hurt(ServerNetworkHandler &owner, float amount, const ActorDamageSource &damageSource,
              int32_t lootingLevel = -1);

    // only mobs take fall damage
    virtual void causeFallDamage(ServerNetworkHandler &owner, float distance) {
        (void) owner;
        (void) distance;
    }

    // asked of every hit, before the window after the last one is looked at; false refuses it
    virtual bool senseDamage(ServerNetworkHandler &owner, float &amount, const ActorDamageSource &source) {
        (void) owner;
        (void) amount;
        (void) source;
        return true;
    }

    // a hit senseDamage refused, true when it counts as one all the same: whoever dealt it goes on as if it had hurt
    virtual bool onDamageRefused(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) {
        (void) owner;
        (void) amount;
        (void) source;
        return false;
    }

    // the last word of the senses on a damage armor and effects have softened
    virtual float adjustDamage(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) {
        (void) owner;
        (void) source;
        return amount;
    }

    // the damage is about to be taken from the health
    virtual void onDamageLanding(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) {
        (void) owner;
        (void) amount;
        (void) source;
    }

    virtual float absorbDamage(float amount, const ActorDamageSource &source) const {
        (void) source;
        return amount;
    }

    // amount before armor reduces it
    virtual void hurtArmor(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) {
        (void) owner;
        (void) amount;
        (void) source;
    }

    // true when a worn minecraft:damage_absorption item took the whole hit
    virtual bool absorbWithArmorSlot(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source) {
        (void) owner;
        (void) amount;
        (void) source;
        return false;
    }

    virtual void kill(ServerNetworkHandler &owner, ServerPlayer *source = nullptr, int32_t lootingLevel = 0);

    void tickFire(ServerNetworkHandler &owner);

    virtual PhysicsComponent getPhysics() const;

    virtual bool hasGravity() const {
        return true;
    }

    bool collidesAtSnowLayerLook() const override {
        return isProjectile();
    }

    // an arrow hitting this actor is used up, whatever its piercing level
    virtual bool stopsProjectiles() const {
        return false;
    }

    virtual bool isPushable() const {
        return true;
    }

    virtual bool burnsInDaylight() const {
        return false;
    }

    virtual bool shieldFromSunlight() const {
        return false;
    }

    // far enough from the last move sent, turned enough, or teleported
    bool needsMovementSync() const;

    void markMovementSynced();

    // since the last move sent
    bool hasTeleported() const;

    // at the end of the tick: MOVING says whether the actor moved in it
    void updateMovingFlag();

    // sent at the end of the tick with the other items that changed
    void markDataDirty(int32_t id) {
        mDirtyData->mDirty.set((size_t) id);
    }

    // the actor data that changed since the last send, taken: nothing when it did not change
    void takeChangedData(EntityDataMap &metadata);

    // the viewers have the flags as they are
    void markFlagsSynced();

    // the last move packet each viewer got, by its runtime id
    struct MoveSent {
        int64_t mTick = 0;
        bool mOnGround = false;
    };

    std::unordered_map<uint64_t, MoveSent> &getMovesSent() {
        return mMovesSent;
    }

    // players holding this actor spawned: kept in phase with their getVisibleActors()
    const std::vector<ServerPlayer *> &getViewers() const {
        return mViewers;
    }

    void addViewer(ServerPlayer *viewer) {
        if (viewer == nullptr || std::find(mViewers.begin(), mViewers.end(), viewer) != mViewers.end())
            return;
        mViewers.push_back(viewer);
    }

    void removeViewer(const ServerPlayer *viewer) {
        for (size_t i = 0; i < mViewers.size(); ++i) {
            if (mViewers[i] == viewer) {
                mViewers[i] = mViewers.back();
                mViewers.pop_back();
                return;
            }
        }
    }

    const char *getIdentifier() const override {
        return mDefinitionIdentifier->mIdentifier.c_str();
    }

    const std::string &getTypeId() const {
        return mDefinitionIdentifier->mIdentifier;
    }

    void setDefinition(const CustomActorDefinition *definition) {
        mDefinition = definition;
    }

    const CustomActorDefinition *getDefinition() const {
        return mDefinition;
    }

    void setIntProperty(const std::string &name, int32_t value) {
        mPropertyComponent->mValues.setInt(name, value);
    }

    void setFloatProperty(const std::string &name, float value) {
        mPropertyComponent->mValues.setFloat(name, value);
    }

    bool hasIntProperty(const std::string &name) const {
        return mPropertyComponent->mValues.hasInt(name);
    }

    bool hasFloatProperty(const std::string &name) const {
        return mPropertyComponent->mValues.hasFloat(name);
    }

    int32_t getIntProperty(const std::string &name, int32_t fallback = 0) const {
        return mPropertyComponent->mValues.getInt(name, fallback);
    }

    float getFloatProperty(const std::string &name, float fallback = 0.0f) const {
        return mPropertyComponent->mValues.getFloat(name, fallback);
    }

    const std::vector<ActorPropertyDescription> *getPropertySchema() const;

    const ActorPropertyDescription *findPropertyDescription(const std::string &name) const;

    void initializeProperties();

    ActorPropertyValues &getPropertyValues() {
        return mPropertyComponent->mValues;
    }

    std::unordered_map<std::string, DynamicPropertyValue> &getDynamicProperties() {
        return mDynamicPropertiesComponent->mValues;
    }

    void setOwnerUniqueId(int64_t owner) {
        mOwnerUniqueId = owner;
    }

    int64_t getOwnerUniqueId() const {
        return mOwnerUniqueId;
    }

    void setOwnerPlayerHandle(uint32_t handle) {
        mOwnerPlayerHandle = handle;
    }

    uint32_t getOwnerPlayerHandle() const {
        return mOwnerPlayerHandle;
    }

    bool hasOwnerPlayer() const {
        return mOwnerPlayerHandle != 0xFFFFFFFF;
    }

    bool isProjectile() const;

    void setProjectile(bool value);

    ProjectileData &getProjectileData();

    const ProjectileData &getProjectileData() const;

    // each level lets the projectile through one more actor it hurts
    void setPiercing(int32_t level);

    // read from the definition on first use; scripts may change it afterwards
    ProjectileComponent &getProjectileComponent();

    const ProjectileComponent &getProjectileComponent() const;

    int32_t getLifetimeTicks() const {
        return mLifetimeTicks;
    }

    void addLifetimeTick() {
        mLifetimeTicks++;
    }

    // a summoned actor's entity_lifespan in ticks, negative for none; the client counts it down from actor data 78
    void setLimitedLife(int32_t ticks);

    // -1 without a limited life
    int32_t getLimitedLifeTicks() const;

    // true on the tick the limited life runs out
    bool tickLimitedLife();

    void setExperienceValue(int32_t value) {
        mExperienceValue = value;
    }

    int32_t getExperienceValue() const {
        return mExperienceValue;
    }

    void setPickupDelay(int32_t delay) {
        mPickupDelay = delay;
    }

    int32_t getPickupDelay() const {
        return mPickupDelay;
    }

    void decrementPickupDelay() {
        if (mPickupDelay > 0)
            mPickupDelay--;
    }

    int32_t getDeathTicks() const;

    void addDeathTick();

    const std::string &getNameTag() const {
        return mNameTag;
    }

    std::string getName() const override {
        return mNameTag.empty() ? Actor::getName() : mNameTag;
    }

    void setNameTag(const std::string &nameTag) {
        mNameTag = nameTag;
    }

    virtual bool isPersistent() const;

    void setPersistent(bool persistent);

    // removed by a script: gone for every script now, out of the world at the start of the next tick
    bool isRemoved() const {
        return mRemoved;
    }

    void setRemoved(bool removed) {
        mRemoved = removed;
    }

    std::vector<int64_t> &getPendingPassengers() {
        return mPendingPassengers;
    }

    // the minecraft:buoyant wave phase
    double getBuoyancyTimer() const;

    void setBuoyancyTimer(double timer);

    // the last minecraft:pushable_by_entity kick sound
    int64_t getPushSoundTick() const {
        return mPushSoundTick;
    }

    void setPushSoundTick(int64_t tick) {
        mPushSoundTick = tick;
    }

    virtual bool shouldSave() const {
        return isAlive() && !isProjectile() && !hasOwnerPlayer();
    }

    virtual Tag saveNbt() const;

    virtual void loadNbt(const Tag &data);

protected:
    void _copyComponentsTo(entt::handle destination) const override;
    void _bindComponents() noexcept override;

    bool _isDataDirty(int32_t id) const {
        return mDirtyData->mDirty.test((size_t) id);
    }

    virtual void _appendDirtyData(EntityDataMap &metadata) const;

    ActorDefinitionIdentifierComponent &_definitionIdentifier() {
        return *mDefinitionIdentifier;
    }

    const ActorDefinitionIdentifierComponent &_definitionIdentifier() const {
        return *mDefinitionIdentifier;
    }

    // null until the projectile data or settings were first asked for
    const ProjectileComponent *_findProjectileComponent() const {
        return mProjectile;
    }

    // the component of an entity whose definition has no minecraft:projectile
    virtual ProjectileComponent _undefinedProjectileComponent() const {
        return ProjectileComponent();
    }

    // null outside the kill() a hurt() runs
    const ActorDamageSource *getFatalSource() const {
        return mFatalSource;
    }

    // the loot and experience a death gathered for the death event, which drops them once plugins saw them
    void holdDeathDrops(std::vector<ItemStack> items, int32_t experience) {
        mDeathDrops = std::move(items);
        mDeathExperience = experience;
        mDeathDropsHeld = true;
    }

private:
    ProjectileComponent &_projectileComponent() const;

    ProjectileComponent &_projectileConfig() const;

    ActorDefinitionIdentifierComponent *mDefinitionIdentifier;
    ActorDataDirtyFlagsComponent *mDirtyData;
    std::array<int64_t, 3> mSyncedFlags{};
    // the actor's age in ticks; no game component holds it
    int32_t mLifetimeTicks = 0;
    float mCollisionScale = 1.0f;
    int64_t mPushSoundTick = INT64_MIN / 2;
    Vector3f mSyncedPosition;
    Vector3f mSyncedRotation;
    bool mMovementSynced = false;
    std::unordered_map<uint64_t, MoveSent> mMovesSent;
    std::vector<ServerPlayer *> mViewers;
    const CustomActorDefinition *mDefinition = nullptr;
    // the shooter or owner: the game sends it as synched actor data, it has no component
    int64_t mOwnerUniqueId = -1;
    uint32_t mOwnerPlayerHandle = 0xFFFFFFFF;
    int32_t mExperienceValue = 0;
    int32_t mPickupDelay = 0;
    mutable ProjectileComponent *mProjectile = nullptr;
    std::string mNameTag;
    bool mRemoved = false;
    std::vector<int64_t> mPendingPassengers;
    // the hit being dealt while kill() runs from hurt(): the death event reports its cause
    const ActorDamageSource *mFatalSource = nullptr;
    std::vector<ItemStack> mDeathDrops;
    int32_t mDeathExperience = 0;
    bool mDeathDropsHeld = false;

    PropertyComponent *mPropertyComponent;
    DynamicPropertiesComponent *mDynamicPropertiesComponent;

    friend class ServerNetworkHandler;
    bool mActorIndexTracked = false;
    int64_t mActorIndexKey = 0;
    size_t mActorIndexSlot = 0;
};
